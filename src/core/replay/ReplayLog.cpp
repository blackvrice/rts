#include "core/replay/ReplayLog.hpp"

#include "core/data/DataRegistry.hpp"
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

    namespace {
        // ── 명령 안의 타입 식별자 (Phase 1.6c-2) ──────────────────────────
        //
        // 명령은 타입을 int 로 나릅니다 (UI 가 enum 을 캐스팅해 넣습니다).
        // 그 int 를 리플레이 파일에 그대로 쓰면, enum 선언 순서를 바꿨을 때
        // 옛 리플레이가 **조용히 다른 유닛을 생산합니다.**
        //
        // 그래서 파일에는 문자열 id 를 씁니다. 명령 클래스의 API 는 그대로
        // 두었습니다 — 그건 1.6c-3 에서 모델과 함께 바꿉니다.
        //
        // 음수는 센티널입니다 ("기본 유닛", "지정 안 됨"). 타입이 아니므로
        // 변환하지 않고 그대로 보냅니다.
        template <typename EnumT>
        json typeIdJson(const int raw) {
            if (raw < 0) {
                return raw;
            }
            const auto tid = data::DataRegistry::global().typeIdFor(static_cast<EnumT>(raw));
            return tid.valid() ? json(std::string { tid.str() }) : json(raw);
        }

        // 문자열이면 새 포맷, 숫자면 옛 포맷. 모르는 id 는 -1 로 떨어뜨려
        // 핸들러가 "지정 안 됨" 으로 처리하게 한다 — 엉뚱한 유닛을 만드는 것보다
        // 아무것도 안 만드는 쪽이 낫다.
        template <typename ResolveFn>
        int typeIdFromJson(const json& node, ResolveFn resolve) {
            if (node.is_string()) {
                if (const auto tid = type::TypeId::find(node.get<std::string>())) {
                    if (const auto e = resolve(*tid)) {
                        return static_cast<int>(*e);
                    }
                }
                return -1;
            }
            return node.is_number_integer() ? node.get<int>() : -1;
        }

        int unitTypeIdFromJson(const json& node) {
            return typeIdFromJson(node, [](const type::TypeId t) {
                return data::DataRegistry::global().unitEnumFor(t);
            });
        }

        int buildingTypeIdFromJson(const json& node) {
            return typeIdFromJson(node, [](const type::TypeId t) {
                return data::DataRegistry::global().buildingEnumFor(t);
            });
        }
    }

    void ReplayLog::clear() {
        m_entries.clear();
        m_checkpoints.clear();
        m_lastTick = 0;
        m_mapPath.clear();
        m_simVersion = sim::kSimVersion;
        m_enemyAiPassive = false;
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
                         { "bt", typeIdJson<model::BuildingType>(b->buildingTypeId()) },
                         { "x", b->position().x }, { "y", b->position().y } };
        }
        if (const auto* t = dynamic_cast<const cmd::TrainUnitCommand*>(&c)) {
            return json{ { "t", "train" }, { "bid", t->buildingId() },
                         { "ut", typeIdJson<::rts::UnitType>(t->unitTypeId()) } };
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
            return std::make_unique<cmd::BuildCommand>(
                buildingTypeIdFromJson(j.value("bt", json(-1))), vec("x", "y"));
        }
        if (t == "train") {
            return std::make_unique<cmd::TrainUnitCommand>(
                j.value("bid", -1), unitTypeIdFromJson(j.value("ut", json(-1))));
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
