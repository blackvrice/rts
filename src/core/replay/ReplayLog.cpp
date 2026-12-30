#include "core/replay/ReplayLog.hpp"

#include "core/data/DataRegistry.hpp"
#include "core/data/TypeIdJson.hpp"
#include "core/type/TypeId.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <utility>

#include <axiontela/io/FileIo.hpp>

namespace rts::core::replay {
    namespace cmd = ::rts::core::command;
    using json = nlohmann::json;

    // 명령의 유닛과 건물은 파일에 **문자열 id** 로 쓴다. enum 의 숫자를 쓰던 옛 리플레이도 읽는다.
    // 모르는 id 의 명령은 버린다 (core/data/TypeIdJson.hpp).

    void ReplayLog::clear() {
        m_entries.clear();
        m_checkpoints.clear();
        m_lastTick = 0;
        m_mapPath.clear();
        m_simVersion = sim::kSimVersion;
        m_enemyAiPassive = false;
        m_races.clear();
        m_alliances.clear();
        m_result = "in_progress";
        m_durationTicks = 0;
    }

    void ReplayLog::setMetadata(std::string result, const std::uint64_t durationTicks) {
        m_result = std::move(result);
        m_durationTicks = durationTicks;
        if (durationTicks > m_lastTick) {
            m_lastTick = durationTicks;
        }
    }

    void ReplayLog::record(const std::uint64_t tick, json command) {
        m_entries.push_back({ tick, std::move(command) });
        if (tick > m_lastTick) m_lastTick = tick;
    }

    void ReplayLog::checkpoint(const std::uint64_t tick, const std::uint64_t hash) {
        m_checkpoints.emplace_back(tick, hash);
        if (tick > m_lastTick) m_lastTick = tick;
    }

    std::vector<const ReplayEntry*> ReplayLog::commandsForTick(const std::uint64_t tick) const {
        std::vector<const ReplayEntry*> out;
        for (const auto& e : m_entries) {
            if (e.tick == tick) out.push_back(&e);
        }
        return out;
    }

    std::optional<std::uint64_t> ReplayLog::hashForTick(const std::uint64_t tick) const {
        for (const auto& [t, h] : m_checkpoints) {
            if (t == tick) return h;
        }
        return std::nullopt;
    }

    bool ReplayLog::save(const std::string& path) const {
        json doc;
        doc["map"] = m_mapPath;
        // 재생 측이 "규칙이 달라서 어긋난 것"과 "코드가 틀려서 어긋난 것"을
        // 구분할 수 있게 규칙 버전을 함께 남긴다. docs/03-DETERMINISM.md 6장
        doc["simVersion"] = sim::kSimVersion;
        doc["lastTick"] = m_lastTick;
        doc["metadata"] = {
            { "map", m_mapPath },
            { "result", m_result },
            { "enemyAiPassive", m_enemyAiPassive },
            { "durationTicks", m_durationTicks > 0 ? m_durationTicks : m_lastTick }
        };
        json races = json::array();
        for (const auto& [player, race] : m_races) {
            races.push_back({ { "player", player }, { "race", data::typeIdJson(race) } });
        }
        doc["metadata"]["races"] = races;
        json alliances = json::array();
        for (const auto& [player, alliance] : m_alliances) {
            alliances.push_back({ { "player", player }, { "alliance", alliance } });
        }
        doc["metadata"]["alliances"] = alliances;
        json cmds = json::array();
        for (const auto& e : m_entries) {
            cmds.push_back({ { "tick", e.tick }, { "cmd", e.cmd } });
        }
        doc["commands"] = cmds;
        json cps = json::array();
        for (const auto& [t, h] : m_checkpoints) {
            cps.push_back({ { "tick", t }, { "hash", h } });
        }
        doc["checkpoints"] = cps;

        // Written beside the target and renamed, so a crash never leaves a torn file.
        if (const auto written = axiontela::io::writeFileAtomic(path, doc.dump(1)); !written) {
            std::cerr << "[Replay] cannot write " << path << ": "
                      << written.error().describe() << "\n";
            return false;
        }
        std::cout << "[Replay] saved " << m_entries.size() << " commands to " << path << "\n";
        return true;
    }

    bool ReplayLog::load(const std::string& path) {
        std::ifstream in { std::filesystem::path(path) };
        if (!in) {
            std::cerr << "[Replay] cannot open " << path << "\n";
            return false;
        }
        json doc;
        try {
            in >> doc;
        } catch (const std::exception& e) {
            std::cerr << "[Replay] parse error: " << e.what() << "\n";
            return false;
        }
        clear();
        m_mapPath = doc.value("map", std::string{});
        // 버전 기록 이전 파일은 필드가 없다 -> kUnversionedSim.
        m_simVersion = doc.value("simVersion", sim::kUnversionedSim);
        if (const auto meta = doc.value("metadata", json::object()); !meta.empty()) {
            m_mapPath = meta.value("map", m_mapPath);
            m_result = meta.value("result", m_result);
            m_enemyAiPassive = meta.value("enemyAiPassive", false);
            m_durationTicks = meta.value("durationTicks", 0ull);
            for (const auto& r : meta.value("races", json::array())) {
                m_races[r.value("player", 0)] = data::raceIdFromJson(r.value("race", json {}));
            }
            for (const auto& a : meta.value("alliances", json::array())) {
                const int player = a.value("player", 0);
                m_alliances[player] = a.value("alliance", player);
            }
        }
        for (const auto& e : doc.value("commands", json::array())) {
            record(e.value("tick", 0ull), e.value("cmd", json::object()));
        }
        for (const auto& c : doc.value("checkpoints", json::array())) {
            checkpoint(c.value("tick", 0ull), c.value("hash", 0ull));
        }
        m_lastTick = std::max(m_lastTick, doc.value<std::uint64_t>("lastTick", 0));
        m_lastTick = std::max(m_lastTick, m_durationTicks);
        std::cout << "[Replay] loaded " << path << " (" << m_entries.size() << " commands)\n";
        if (!recordedWithCurrentRules()) {
            std::cout << "[Replay] 주의: 이 리플레이는 시뮬레이션 규칙 ";
            if (m_simVersion == sim::kUnversionedSim) {
                std::cout << "버전 기록 이전";
            } else {
                std::cout << "v" << m_simVersion;
            }
            std::cout << " 에서 기록되었습니다 (현재 v" << sim::kSimVersion << ").\n"
                         "          재생 결과가 달라질 수 있으며, divergence 가 나와도"
                         " 버그가 아닙니다.\n";
        }
        return true;
    }

    // ---- command (de)serialization ---------------------------------------

    std::optional<json> serializeLogicCommand(const cmd::LogicCommand& c) {
        if (const auto* m = dynamic_cast<const cmd::MoveCommand*>(&c)) {
            return json{ { "t", "move" }, { "x", m->target().x }, { "y", m->target().y },
                         { "append", m->append() } };
        }
        if (const auto* a = dynamic_cast<const cmd::AttackCommand*>(&c)) {
            return json{ { "t", "attack" }, { "x", a->target().x }, { "y", a->target().y },
                         { "append", a->append() },
                         { "eidx", a->targetEntityId().index },
                         { "egen", a->targetEntityId().generation } };
        }
        if (const auto* am = dynamic_cast<const cmd::AttackMoveCommand*>(&c)) {
            return json{ { "t", "amove" }, { "uid", am->unitId() },
                         { "x", am->target().x }, { "y", am->target().y } };
        }
        if (const auto* p = dynamic_cast<const cmd::PatrolCommand*>(&c)) {
            return json{ { "t", "patrol" }, { "uid", p->unitId() },
                         { "fx", p->from().x }, { "fy", p->from().y },
                         { "tx", p->to().x }, { "ty", p->to().y } };
        }
        if (const auto* s = dynamic_cast<const cmd::StopCommand*>(&c)) {
            return json{ { "t", "stop" }, { "uid", s->unitId() } };
        }
        if (const auto* h = dynamic_cast<const cmd::HoldPositionCommand*>(&c)) {
            return json{ { "t", "hold" }, { "uid", h->unitId() } };
        }
        if (const auto* g = dynamic_cast<const cmd::GatherCommand*>(&c)) {
            return json{ { "t", "gather" }, { "x", g->target().x }, { "y", g->target().y } };
        }
        if (const auto* r = dynamic_cast<const cmd::RepairCommand*>(&c)) {
            return json{ { "t", "repair" }, { "x", r->target().x }, { "y", r->target().y },
                         { "append", r->append() } };
        }
        if (const auto* b = dynamic_cast<const cmd::BuildCommand*>(&c)) {
            return json{ { "t", "build" },
                         { "bt", data::typeIdJson(b->building()) },
                         { "x", b->position().x }, { "y", b->position().y } };
        }
        if (const auto* t = dynamic_cast<const cmd::TrainUnitCommand*>(&c)) {
            return json{ { "t", "train" }, { "bid", t->buildingId() },
                         { "ut", t->unit().valid() ? data::typeIdJson(t->unit()) : json(-1) } };
        }
        if (const auto* f = dynamic_cast<const cmd::FuseCommand*>(&c)) {
            return json{ { "t", "fuse" }, { "ut", data::typeIdJson(f->kind()) } };
        }
        if (dynamic_cast<const cmd::SplitCommand*>(&c)) {
            return json{ { "t", "split" } };
        }
        if (const auto* a = dynamic_cast<const cmd::AutoRepairCommand*>(&c)) {
            return json{ { "t", "autorepair" }, { "on", a->on() } };
        }
        if (dynamic_cast<const cmd::MendBuildingCommand*>(&c)) {
            return json{ { "t", "mend" } };
        }
        if (dynamic_cast<const cmd::CallLaborerCommand*>(&c)) {
            return json{ { "t", "laborer" } };
        }
        if (const auto* d = dynamic_cast<const cmd::DescendCommand*>(&c)) {
            return json{ { "t", "descend" }, { "x", d->target().x }, { "y", d->target().y } };
        }
        if (const auto* a = dynamic_cast<const cmd::UseAbilityCommand*>(&c)) {
            return json{ { "t", "ability" }, { "ability", std::string { a->ability().str() } },
                         { "x", a->target().x }, { "y", a->target().y } };
        }
        if (const auto* a = dynamic_cast<const cmd::LeaveAbilityCommand*>(&c)) {
            return json{ { "t", "leaveability" }, { "ability", std::string { a->ability().str() } }, { "on", a->on() } };
        }
        if (const auto* h = dynamic_cast<const cmd::HoldPactsCommand*>(&c)) {
            return json{ { "t", "holdpacts" }, { "on", h->on() } };
        }
        if (dynamic_cast<const cmd::CancelProductionCommand*>(&c)) {
            return json{ { "t", "cancel" } };
        }
        if (const auto* sel = dynamic_cast<const cmd::SelectCommand*>(&c)) {
            const auto r = sel->area();
            return json{ { "t", "select" },
                         { "l", r.left() }, { "tp", r.top() }, { "r", r.right() }, { "b", r.bottom() },
                         { "add", sel->additive() }, { "same", sel->sameType() } };
        }
        if (const auto* one = dynamic_cast<const cmd::SelectEntityCommand*>(&c)) {
            return json{ { "t", "selone" }, { "i", one->index() }, { "gen", one->generation() } };
        }
        if (dynamic_cast<const cmd::SelectArmyCommand*>(&c)) {
            return json{ { "t", "selarmy" } };
        }
        if (const auto* cg = dynamic_cast<const cmd::ControlGroupSelectCommand*>(&c)) {
            return json{ { "t", "cgsel" }, { "g", cg->groupId() } };
        }
        if (const auto* cg = dynamic_cast<const cmd::ControlGroupAssignCommand*>(&c)) {
            return json{ { "t", "cgassign" }, { "g", cg->groupId() } };
        }
        if (const auto* cg = dynamic_cast<const cmd::ControlGroupAddCommand*>(&c)) {
            return json{ { "t", "cgadd" }, { "g", cg->groupId() } };
        }
        if (dynamic_cast<const cmd::SurrenderCommand*>(&c)) {
            return json{ { "t", "surrender" } };
        }
        return std::nullopt;  // not part of the replay stream
    }

    cmd::LogicCommandPtr deserializeLogicCommand(const json& j) {
        const std::string t = j.value("t", std::string{});
        const auto vec = [&](const char* kx, const char* ky) {
            return core::model::Vector2D{ j.value(kx, 0.0f), j.value(ky, 0.0f) };
        };
        if (t == "move") {
            return std::make_unique<cmd::MoveCommand>(vec("x", "y"), j.value("append", false));
        }
        if (t == "attack") {
            core::ecs::EntityId id{ j.value("eidx", 0xFFFFFFFFu), j.value("egen", 0u) };
            return std::make_unique<cmd::AttackCommand>(vec("x", "y"), j.value("append", false), id);
        }
        if (t == "amove") {
            return std::make_unique<cmd::AttackMoveCommand>(j.value("uid", -1), vec("x", "y"));
        }
        if (t == "patrol") {
            return std::make_unique<cmd::PatrolCommand>(j.value("uid", -1), vec("fx", "fy"), vec("tx", "ty"));
        }
        if (t == "stop") {
            return std::make_unique<cmd::StopCommand>(j.value("uid", -1));
        }
        if (t == "hold") {
            return std::make_unique<cmd::HoldPositionCommand>(j.value("uid", -1));
        }
        if (t == "gather") {
            return std::make_unique<cmd::GatherCommand>(vec("x", "y"));
        }
        if (t == "repair") {
            return std::make_unique<cmd::RepairCommand>(vec("x", "y"), j.value("append", false));
        }
        if (t == "build") {
            const auto building = data::buildingIdFromJson(j.value("bt", json(-1)));
            if (!building.valid()) return nullptr;
            return std::make_unique<cmd::BuildCommand>(building, vec("x", "y"));
        }
        if (t == "train") {
            const json ordered = j.value("ut", json(-1));
            type::TypeId unit {};
            // 음수는 "그 건물의 기본 유닛" 이다. 모르는 유닛까지 그리로 떨어뜨리면 기록에 없는
            // 유닛을 생산하므로, 그 명령은 버린다.
            if (!ordered.is_number_integer() || ordered.get<int>() >= 0) {
                // 연구도 같은 명령이다. 연구의 이름만 있고, 어느 단계인지는 받을 때 정해진다.
                if (ordered.is_string()) unit = type::TypeId::intern(ordered.get<std::string>());
                if (!data::DataRegistry::global().researchLine(unit)) unit = data::unitIdFromJson(ordered);
                if (!unit.valid()) return nullptr;
            }
            return std::make_unique<cmd::TrainUnitCommand>(j.value("bid", -1), unit);
        }
        if (t == "fuse") {
            const auto kind = data::unitIdFromJson(j.value("ut", json(-1)));
            if (!kind.valid()) return nullptr;
            return std::make_unique<cmd::FuseCommand>(kind);
        }
        if (t == "split") {
            return std::make_unique<cmd::SplitCommand>();
        }
        if (t == "autorepair") {
            return std::make_unique<cmd::AutoRepairCommand>(j.value("on", false));
        }
        if (t == "mend") {
            return std::make_unique<cmd::MendBuildingCommand>();
        }
        if (t == "laborer") {
            return std::make_unique<cmd::CallLaborerCommand>();
        }
        if (t == "descend") {
            return std::make_unique<cmd::DescendCommand>(vec("x", "y"));
        }
        if (t == "ability") {
            return std::make_unique<cmd::UseAbilityCommand>(
                type::TypeId::intern(j.value("ability", std::string {})), vec("x", "y"));
        }
        if (t == "leaveability") {
            return std::make_unique<cmd::LeaveAbilityCommand>(
                type::TypeId::intern(j.value("ability", std::string {})), j.value("on", false));
        }
        if (t == "holdpacts") {
            return std::make_unique<cmd::HoldPactsCommand>(j.value("on", false));
        }
        if (t == "cancel") {
            return std::make_unique<cmd::CancelProductionCommand>(-1);
        }
        if (t == "select") {
            const core::model::Vector2D a{ j.value("l", 0.0f), j.value("tp", 0.0f) };
            const core::model::Vector2D b{ j.value("r", 0.0f), j.value("b", 0.0f) };
            return std::make_unique<cmd::SelectCommand>(a, b, j.value("add", false), j.value("same", false));
        }
        if (t == "selone") {
            return std::make_unique<cmd::SelectEntityCommand>(
                j.value("i", std::uint32_t { 0 }), j.value("gen", std::uint32_t { 0 }));
        }
        if (t == "selarmy") {
            return std::make_unique<cmd::SelectArmyCommand>();
        }
        if (t == "cgsel") {
            return std::make_unique<cmd::ControlGroupSelectCommand>(j.value("g", 0));
        }
        if (t == "cgassign") {
            return std::make_unique<cmd::ControlGroupAssignCommand>(j.value("g", 0));
        }
        if (t == "cgadd") {
            return std::make_unique<cmd::ControlGroupAddCommand>(j.value("g", 0));
        }
        if (t == "surrender") {
            return std::make_unique<cmd::SurrenderCommand>();
        }
        return nullptr;
    }
}
