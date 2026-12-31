// tests/rts_sim_check.cpp
//
// 결정론 회귀 하네스. docs/10-TESTING.md 4장의 안전망이며,
// 나중에 워크샵 맵 검증 도구로 그대로 재사용된다.
//
// rts_headless_smoke 가 "계약이 지켜지는가"를 보는 반면 이 도구는
// "같은 입력이 같은 결과를 내는가"만 본다. 둘의 역할을 섞지 않는다.
//
// 사용법:
//   rts_sim_check [--map <path>] [--ticks N] [--hash-at 0,30,90]
//                 [--print-hash] [--golden <file>]
//                 [--repeat] [--save-at K] [--replay <file>]
//
// 종료 코드: 0 성공, 1 검증 실패, 2 사용법/입출력 오류

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/app/MatchConfig.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/app/MatchMode.hpp"
#include "core/map/MapList.hpp"
#include "core/model/Building.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/SimClock.hpp"
#include "core/sim/SimVersion.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameMenu.hpp"
#include "game/game/OrderNotice.hpp"

namespace {

using json = nlohmann::json;
using Tick = std::uint64_t;

// ─────────────────────────────────────────────────────────────────────────────
// 엔티티 스냅샷 — 해시가 갈라졌을 때 "어느 엔티티의 어느 필드"까지 좁히기 위한 것.
// worldHash 가 먹는 값과 같은 수준으로 정수화한다.
// ─────────────────────────────────────────────────────────────────────────────
struct EntitySnapshot {
    std::uint64_t handle { 0 };   // index<<32 | generation
    std::string   kind;           // unit / building / resource / element
    std::string   name;
    long long     x { 0 };        // 위치 * 100, 반올림
    long long     y { 0 };
    long long     hp { 0 };       // HP * 100, 반올림 (자원은 잔량 * 100)
    int           action { 0 };
    int           team { 0 };
};

long long q100(const float v) {
    return std::llround(static_cast<double>(v) * 100.0);
}

std::vector<EntitySnapshot> captureEntities(const rts::core::world::GameWorld& world) {
    namespace model = rts::core::model;

    std::vector<EntitySnapshot> out;
    const auto& elements = world.getElements();
    out.reserve(elements.size());

    for (const auto& element : elements) {
        const auto game = std::dynamic_pointer_cast<model::IGameElement>(element);
        if (!game) {
            continue;
        }

        EntitySnapshot s {};
        const auto id = game->entityId();
        s.handle = (static_cast<std::uint64_t>(id.index) << 32) |
                   static_cast<std::uint64_t>(id.generation);
        s.name   = game->displayName();
        s.action = static_cast<int>(game->getAction());
        s.team   = game->getTeamId();

        const auto pos = game->getPosition();
        s.x = q100(pos.x);
        s.y = q100(pos.y);

        if (const auto* unit = dynamic_cast<const model::Unit*>(game.get())) {
            s.kind = "unit";
            s.hp   = q100(unit->getHp());
        } else if (const auto* building = dynamic_cast<const model::Building*>(game.get())) {
            s.kind = "building";
            s.hp   = q100(building->getHp());
        } else if (const auto* node = dynamic_cast<const model::ResourceNode*>(game.get())) {
            s.kind = "resource";
            s.hp   = static_cast<long long>(node->remaining()) * 100;
        } else {
            s.kind = "element";
        }

        out.push_back(s);
    }

    // worldHash 와 같은 기준으로 정렬해 비교가 의미를 갖게 한다.
    std::sort(out.begin(), out.end(),
              [](const EntitySnapshot& a, const EntitySnapshot& b) {
                  return a.handle < b.handle;
              });
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// 한 번의 시뮬레이션 실행 결과
// ─────────────────────────────────────────────────────────────────────────────
struct RunResult {
    std::map<Tick, std::uint64_t>                hashes;    // 매 틱
    std::map<Tick, std::vector<EntitySnapshot>>  entities;  // 매 틱
    double maxTickMs { 0.0 };
    double totalTickMs { 0.0 };
    bool   ok { true };
};

struct RunOptions {
    std::string mapPath;
    Tick        ticks { 90 };
    // K 틱에서 저장 -> 새 월드에 로드 -> 이어서 실행. 0이면 하지 않는다.
    Tick        saveAtTick { 0 };
    std::string savePath;
    std::string replayPath;
    bool        record { false };       // tick 0부터 명령 스트림을 기록한다
    std::string recordSavePath;         // 기록을 저장할 경로 (record일 때)
    bool        captureEntities { true };
    bool        passiveAi { false };    // 적 AI 가 공격하지 않는 규칙으로 돌린다
    std::vector<std::string> races;     // 있으면 그 종족의 컴퓨터끼리 겨룬다
};

void recordSample(RunResult& result,
                  const rts::core::world::GameWorld& world,
                  const bool withEntities) {
    const auto lock = world.acquireReadLock();
    const Tick tick = static_cast<Tick>(world.currentTick());
    result.hashes[tick] = world.worldHash();
    if (withEntities) {
        result.entities[tick] = captureEntities(world);
    }
}

// 한 판을 처음부터 opts.ticks 까지 돌린다.
// saveAtTick 이 설정되면 그 시점에 저장하고, 새 월드/새 매니저로 로드해 이어서 돌린다.
RunResult runOnce(const RunOptions& opts) {
    using clock = std::chrono::steady_clock;

    RunResult result;

    // 도구는 AppData 에 리플레이를 자동 저장하지 않는다. 기록은 --replay-roundtrip 이
    // startRecording() 으로 직접 켠다.
    rts::core::app::MatchConfig config;
    config.recordReplay = false;
    config.enemyAiPassive = opts.passiveAi;
    for (std::size_t i = 0; i < opts.races.size(); ++i) {
        rts::core::model::PlayerSlot slot;
        slot.id = slot.alliance = static_cast<int>(i) + 1;
        slot.controller = rts::core::model::PlayerController::Ai;
        slot.color = rts::core::model::defaultPlayerColor(slot.id);
        slot.race = rts::core::type::TypeId::intern(opts.races[i]);
        config.players.push_back(slot);
    }

    rts::core::command::LogicCommandBus   bus;
    rts::core::command::LogicCommandRouter router;
    auto world = std::make_unique<rts::core::world::GameWorld>();
    auto logic = std::make_unique<rts::core::manager::GameLogicManager>(bus, router, *world, config);

    if (!opts.replayPath.empty()) {
        logic->playReplay(opts.replayPath);
    } else {
        logic->loadMatch(opts.mapPath);
        if (opts.record) {
            logic->startRecording();
        }
    }

    recordSample(result, *world, opts.captureEntities);

    for (Tick i = 0; i < opts.ticks; ++i) {
        const auto start = clock::now();
        logic->tick(rts::core::sim::kFixedDeltaSeconds);
        const double elapsed =
            std::chrono::duration<double, std::milli>(clock::now() - start).count();
        result.maxTickMs   = std::max(result.maxTickMs, elapsed);
        result.totalTickMs += elapsed;

        recordSample(result, *world, opts.captureEntities);

        const Tick done = i + 1;
        if (opts.saveAtTick != 0 && done == opts.saveAtTick) {
            if (!logic->saveMatch(opts.savePath)) {
                std::cerr << "[rts_sim_check] save failed: " << opts.savePath << '\n';
                result.ok = false;
                return result;
            }
            // 새 월드 / 새 매니저로 복원한다. 같은 객체에 다시 로드하면
            // "스냅샷이 완전한가"가 아니라 "남아 있던 상태가 도왔는가"를 재는 셈이 된다.
            logic.reset();
            world = std::make_unique<rts::core::world::GameWorld>();
            logic = std::make_unique<rts::core::manager::GameLogicManager>(bus, router, *world, config);
            if (!logic->loadMatchFrom(opts.savePath)) {
                std::cerr << "[rts_sim_check] load failed: " << opts.savePath << '\n';
                result.ok = false;
                return result;
            }
            // 로드 직후 해시를 덮어써 기록한다(저장 시점과 같아야 한다).
            recordSample(result, *world, opts.captureEntities);
        }
    }

    if (opts.record && !opts.recordSavePath.empty()) {
        if (!logic->saveReplayTo(opts.recordSavePath)) {
            std::cerr << "[rts_sim_check] replay save failed: "
                      << opts.recordSavePath << '\n';
            result.ok = false;
        }
    }

    return result;
}

// ─────────────────────────────────────────────────────────────────────────────
// 진단 출력
// ─────────────────────────────────────────────────────────────────────────────
std::string hex(const std::uint64_t v) {
    std::ostringstream os;
    os << "0x" << std::hex << v;
    return os.str();
}

void reportEntityDiff(const std::vector<EntitySnapshot>& a,
                      const std::vector<EntitySnapshot>& b,
                      const char* labelA,
                      const char* labelB) {
    std::size_t ia = 0, ib = 0;
    int reported = 0;
    constexpr int kMaxReported = 12;

    const auto line = [&](const EntitySnapshot& s, const char* label) {
        std::cerr << "        " << label << ": " << s.kind << " '" << s.name
                  << "' pos=(" << s.x << "," << s.y << ")"
                  << " hp=" << s.hp
                  << " action=" << s.action
                  << " team=" << s.team << '\n';
    };

    while ((ia < a.size() || ib < b.size()) && reported < kMaxReported) {
        if (ib >= b.size() || (ia < a.size() && a[ia].handle < b[ib].handle)) {
            std::cerr << "      entity " << a[ia].handle << " — " << labelB << " 에만 없음\n";
            line(a[ia], labelA);
            ++ia; ++reported; continue;
        }
        if (ia >= a.size() || b[ib].handle < a[ia].handle) {
            std::cerr << "      entity " << b[ib].handle << " — " << labelA << " 에만 없음\n";
            line(b[ib], labelB);
            ++ib; ++reported; continue;
        }

        const auto& x = a[ia];
        const auto& y = b[ib];
        if (x.x != y.x || x.y != y.y || x.hp != y.hp ||
            x.action != y.action || x.team != y.team) {
            std::cerr << "      entity " << x.handle << " (" << x.kind
                      << " '" << x.name << "') 필드 불일치:\n";
            if (x.x != y.x || x.y != y.y) {
                std::cerr << "        position  " << labelA << "=(" << x.x << "," << x.y << ")  "
                          << labelB << "=(" << y.x << "," << y.y << ")\n";
            }
            if (x.hp != y.hp) {
                std::cerr << "        hp        " << labelA << "=" << x.hp
                          << "  " << labelB << "=" << y.hp << '\n';
            }
            if (x.action != y.action) {
                std::cerr << "        action    " << labelA << "=" << x.action
                          << "  " << labelB << "=" << y.action << '\n';
            }
            if (x.team != y.team) {
                std::cerr << "        team      " << labelA << "=" << x.team
                          << "  " << labelB << "=" << y.team << '\n';
            }
            ++reported;
        }
        ++ia; ++ib;
    }

    if (reported >= kMaxReported) {
        std::cerr << "      ... (이후 생략)\n";
    }
}

// 의심 범주 — docs/03-DETERMINISM.md 10장의 디버깅 절차를 돕는다.
void reportSuspects(const std::vector<EntitySnapshot>& a,
                    const std::vector<EntitySnapshot>& b) {
    bool posDiff = false, hpDiff = false, actionDiff = false, countDiff = a.size() != b.size();
    std::size_t ia = 0, ib = 0;
    while (ia < a.size() && ib < b.size()) {
        if (a[ia].handle < b[ib].handle) { ++ia; continue; }
        if (b[ib].handle < a[ia].handle) { ++ib; continue; }
        if (a[ia].x != b[ib].x || a[ia].y != b[ib].y) posDiff = true;
        if (a[ia].hp != b[ib].hp)                     hpDiff = true;
        if (a[ia].action != b[ib].action)             actionDiff = true;
        ++ia; ++ib;
    }

    std::cerr << "      의심 범주:";
    if (countDiff)  std::cerr << " spawn/death";
    if (posDiff)    std::cerr << " movement/collision/pathfinding";
    if (hpDiff)     std::cerr << " combat/projectile";
    if (actionDiff) std::cerr << " orders/ai";
    if (!countDiff && !posDiff && !hpDiff && !actionDiff) {
        std::cerr << " economy/production (엔티티 필드는 같다 — 경제·생산 큐를 보라)";
    }
    std::cerr << '\n';
}

// 두 실행 결과를 비교하고 첫 divergence를 좁혀서 출력한다.
bool compareRuns(const RunResult& a, const RunResult& b,
                 const char* labelA, const char* labelB) {
    for (const auto& [tick, hashA] : a.hashes) {
        const auto it = b.hashes.find(tick);
        if (it == b.hashes.end()) {
            continue;
        }
        if (it->second == hashA) {
            continue;
        }

        std::cerr << "[rts_sim_check] FAIL: 틱 " << tick << " 에서 해시가 갈라짐\n";
        std::cerr << "      " << labelA << " = " << hex(hashA) << '\n';
        std::cerr << "      " << labelB << " = " << hex(it->second) << '\n';

        const auto ea = a.entities.find(tick);
        const auto eb = b.entities.find(tick);
        if (ea != a.entities.end() && eb != b.entities.end()) {
            reportSuspects(ea->second, eb->second);
            reportEntityDiff(ea->second, eb->second, labelA, labelB);
        }
        return false;
    }
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// 인자 파싱
// ─────────────────────────────────────────────────────────────────────────────
struct Args {
    std::string mapPath;
    Tick        ticks { 90 };
    std::vector<Tick> hashAt;
    bool        printHash { false };
    std::string goldenPath;
    bool        repeat { false };
    Tick        saveAt { 0 };
    std::string replayPath;
    bool        replayRoundtrip { false };
    bool        passiveAi { false };
    std::vector<std::string> races;
    bool        verbose { false };
    bool        validateData { false };
    std::string dataDir;
};

void usage() {
    std::cerr <<
        "usage: rts_sim_check [options]\n"
        "  --map <path>         맵 경로 (기본: 엔진 기본 맵)\n"
        "  --ticks N            실행 틱 수 (기본 90)\n"
        "  --hash-at a,b,c      출력/검증할 틱 목록 (기본 0,30,ticks)\n"
        "  --print-hash         골든 파일 형식으로 해시를 출력한다\n"
        "  --golden <file>      골든 JSON과 비교한다\n"
        "  --repeat             같은 실행을 2회 하고 결과를 비교한다\n"
        "  --save-at K          K틱에서 저장 -> 새 월드에 로드 -> 이어서 실행\n"
        "  --replay <file>      리플레이를 재생하고 divergence를 검사한다\n"
        "  --replay-roundtrip   기록 -> 저장 -> 재생 -> 해시 비교를 한 번에 수행한다\n"
        "  --passive-ai         적 AI 가 공격하지 않는 규칙으로 돌린다 (기본: 공격함)\n"
        "  --races A,B          사람 없이 이 종족의 컴퓨터끼리 겨룬다 (예: human,monster)\n"
        "  --verbose            매 틱 해시를 출력한다\n"
        "  --validate-data [dir]  데이터 디렉터리의 타입 정의를 검사한다 (시뮬레이션 미실행)\n";
}

std::vector<Tick> parseTickList(const std::string& csv) {
    std::vector<Tick> out;
    std::stringstream ss(csv);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (!item.empty()) {
            out.push_back(static_cast<Tick>(std::stoull(item)));
        }
    }
    return out;
}

std::optional<Args> parseArgs(const int argc, char** argv) {
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto next = [&](const char* name) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "[rts_sim_check] " << name << " 에 값이 없습니다\n";
                return {};
            }
            return argv[++i];
        };

        if (a == "--map")            args.mapPath    = next("--map");
        else if (a == "--ticks")     args.ticks      = static_cast<Tick>(std::stoull(next("--ticks")));
        else if (a == "--hash-at")   args.hashAt     = parseTickList(next("--hash-at"));
        else if (a == "--print-hash") args.printHash = true;
        else if (a == "--golden")    args.goldenPath = next("--golden");
        else if (a == "--repeat")    args.repeat     = true;
        else if (a == "--save-at")   args.saveAt     = static_cast<Tick>(std::stoull(next("--save-at")));
        else if (a == "--replay")    args.replayPath = next("--replay");
        else if (a == "--replay-roundtrip") args.replayRoundtrip = true;
        else if (a == "--passive-ai") args.passiveAi = true;
        else if (a == "--races") {
            std::stringstream names(next("--races"));
            for (std::string name; std::getline(names, name, ',');) args.races.push_back(name);
        }
        else if (a == "--verbose")   args.verbose    = true;
        else if (a == "--validate-data") {
            args.validateData = true;
            // 다음 인자가 옵션이 아니면 디렉터리로 받는다.
            if (i + 1 < argc && argv[i + 1][0] != '-') args.dataDir = argv[++i];
        }
        else if (a == "-h" || a == "--help") { usage(); return std::nullopt; }
        else {
            std::cerr << "[rts_sim_check] 알 수 없는 인자: " << a << '\n';
            usage();
            return std::nullopt;
        }
    }

    if (args.hashAt.empty()) {
        args.hashAt = { 0 };
        if (args.ticks >= 30) args.hashAt.push_back(30);
        args.hashAt.push_back(args.ticks);
    }
    std::sort(args.hashAt.begin(), args.hashAt.end());
    args.hashAt.erase(std::unique(args.hashAt.begin(), args.hashAt.end()), args.hashAt.end());
    return args;
}

std::string tempPath(const char* name) {
    return (std::filesystem::temp_directory_path() / name).string();
}

} // namespace

// ── 데이터 검증 ─────────────────────────────────────────────────────────
//
// 왜 필요한가: 레지스트리가 enum 에 없는 id 도 **등록**하게 되면서
// (Phase 1.6c-4/5), units.json 의 오타는 더 이상 오류가 아니라 새 유닛이 된다.
// 그리고 스프라이트셋 매핑 누락 같은 문제는 컴파일도 테스트도 통과하면서
// 화면에서만 드러난다 (실제로 marine 이 그랬다 — Phase 1.6d-1).
//
// 이 검사는 시뮬레이션을 돌리지 않는다. 데이터가 스스로 모순이 없는지만 본다.
// 나중에 워크샵 맵 검증기가 같은 코드를 쓴다 (docs/04-MAP-FORMAT.md 6장).
int validateData(const std::string& dir) {
    auto& registry = rts::core::data::DataRegistry::global();
    const std::string target = dir.empty() ? std::string(rts::core::data::DataRoot) : dir;

    std::cout << "[rts_sim_check] 데이터 검증: " << target << '\n';
    const bool loadedCleanly = registry.loadFromDirectory(target);

    int problems = 0;
    const auto problem = [&problems](const std::string& what) {
        std::cerr << "[rts_sim_check] FAIL: " << what << '\n';
        ++problems;
    };

    // ── 유닛 ────────────────────────────────────────────────────────────
    const auto unitIds = registry.unitTypeIds();
    std::cout << "  유닛 " << unitIds.size() << "종\n";
    for (const auto id : unitIds) {
        const std::string sid { id.str() };
        const auto* d = registry.unit(id);
        if (!d) { problem("유닛 '" + sid + "' 가 열거되었지만 조회되지 않습니다"); continue; }

        // 훈련 버튼의 설명 창에 나오는 이름.
        if (registry.text("unit." + sid) == "unit." + sid) {
            problem("유닛 '" + sid + "' 의 이름 unit." + sid + " 이 strings/ko.json 에 없습니다");
        }

        if (registry.text("unit." + sid + ".about") == "unit." + sid + ".about") {
            problem("유닛 '" + sid + "' 의 설명 unit." + sid + ".about 이 strings/ko.json 에 없습니다");
        }

        // 아이콘이 없으면 버튼에 음표(command.default)가 나온다. marine 이 그랬다.
        if (!registry.sprite("command.train." + sid)) {
            problem("유닛 '" + sid + "' 의 버튼 그림 command.train." + sid + " 이 animations.json 에 없습니다");
        }

        // 스프라이트셋이 실제 클립을 가리키는가. 이 검사가 marine 버그를 잡는다.
        const std::string set = registry.unitSpriteSet(sid);
        if (!registry.sprite("unit." + set + ".blue.idle")) {
            problem("유닛 '" + sid + "' 의 스프라이트셋 '" + set +
                    "' 에 unit." + set + ".blue.idle 클립이 없습니다"
                    " (data/animations.json 의 unitSpriteSets 확인)");
        }
        // 그림은 유닛의 기술 단추에 나온다.
        if (d->ability.valid()) {
            const std::string ability { d->ability.str() };
            for (const auto& key : { "ability." + ability, "ability." + ability + ".about" }) {
                if (registry.text(key) == key) problem("기술 '" + ability + "' 의 문구 " + key + " 이 strings/ko.json 에 없습니다");
            }
            if (!registry.sprite("command.ability." + ability)) {
                problem("기술 '" + ability + "' 의 버튼 그림 command.ability." + ability + " 이 animations.json 에 없습니다");
            }
        }
        if (d->maxHp <= 0.0f)  problem("유닛 '" + sid + "' 의 maxHp 가 0 이하입니다");
        if (d->foodCost < 0)   problem("유닛 '" + sid + "' 의 foodCost 가 음수입니다");
        if (!d->typeId.valid()) problem("유닛 '" + sid + "' 가 TypeId 를 들고 있지 않습니다");
        if (d->canBuild && !d->canGather && d->countsAsArmy) {
            std::cout << "  참고: 유닛 '" << sid
                      << "' 는 건설은 하는데 병력으로도 집계됩니다 (의도한 것인지 확인)\n";
        }
    }

    // ── 기술 ────────────────────────────────────────────────────────────
    std::cout << "  기술 " << registry.abilityIds().size() << "개\n";
    for (const auto id : registry.abilityIds()) {
        if (std::ranges::none_of(unitIds, [&](const auto unit) { return registry.unitOrDefault(unit).ability == id; })) {
            problem("기술 '" + std::string(id.str()) + "' 을 가진 유닛이 없습니다");
        }
    }

    // ── 연구 ────────────────────────────────────────────────────────────
    const auto researchIds = registry.researchLineIds();
    std::cout << "  연구 " << researchIds.size() << "가지\n";
    for (const auto id : researchIds) {
        const std::string sid { id.str() };
        for (const auto& key : { "research." + sid, "research." + sid + ".about" }) {
            if (registry.text(key) == key) problem("연구 '" + sid + "' 의 문구 " + key + " 이 strings/ko.json 에 없습니다");
        }
        if (!registry.sprite("command.research." + sid)) {
            problem("연구 '" + sid + "' 의 버튼 그림 command.research." + sid + " 이 animations.json 에 없습니다");
        }
        if (std::ranges::none_of(registry.buildingTypeIds(), [&](const auto building) {
                return std::ranges::contains(registry.buildingOrDefault(building).research, id);
            })) {
            problem("연구 '" + sid + "' 를 하는 건물이 없습니다");
        }
    }

    // ── 건물 ────────────────────────────────────────────────────────────
    const auto buildingIds = registry.buildingTypeIds();
    std::cout << "  건물 " << buildingIds.size() << "종\n";
    int mainBuildings = 0;
    for (const auto id : buildingIds) {
        const std::string sid { id.str() };
        const auto* d = registry.building(id);
        if (!d) { problem("건물 '" + sid + "' 가 열거되었지만 조회되지 않습니다"); continue; }

        if (!registry.sprite("building." + sid + ".blue")) {
            problem("건물 '" + sid + "' 의 building." + sid + ".blue 클립이 없습니다");
        }
        if (!registry.sprite("command.build." + sid)) {
            problem("건물 '" + sid + "' 의 버튼 그림 command.build." + sid + " 이 animations.json 에 없습니다");
        }
        if (d->portrait.empty()) problem("건물 '" + sid + "' 의 portrait 가 비어 있습니다");
        if (d->maxHp <= 0.0f)         problem("건물 '" + sid + "' 의 maxHp 가 0 이하입니다");
        if (d->footprintWidth <= 0 || d->footprintHeight <= 0) {
            problem("건물 '" + sid + "' 의 footprint 가 0 이하입니다");
        }
        if (d->isMainBuilding) ++mainBuildings;
        // 거절 이유("병영부터 지어야 합니다")에 쓰는 이름.
        if (registry.text("building." + sid) == "building." + sid) {
            problem("건물 '" + sid + "' 의 이름 building." + sid + " 이 strings/ko.json 에 없습니다");
        }
        if (registry.text("building." + sid + ".about") == "building." + sid + ".about") {
            problem("건물 '" + sid + "' 의 설명 building." + sid + ".about 이 strings/ko.json 에 없습니다");
        }
    }
    for (const char* fire : { "effect.fire.1", "effect.fire.2", "effect.fire.3" }) {
        const auto* clip = registry.sprite(fire);
        if (!clip || clip->fps <= 0.0f) {
            problem(std::string("손상된 건물의 불 ") + fire + " 이 animations.json 에 없거나 움직이지 않습니다");
        }
    }
    // Without its picture an effect is not drawn at all.
    for (const char* key : { "effect.flash", "effect.hit", "effect.hit.big", "effect.blast", "effect.blast.big",
                             "effect.dust", "effect.dust.big", "effect.gather", "effect.heal", "effect.magic.cyan",
                             "effect.magic.violet", "effect.magic.gold", "effect.descend" }) {
        const auto* clip = registry.sprite(key);
        if (!clip || clip->frameCount < 2 || clip->sourceW <= 0) {
            problem(std::string("효과 ") + key + " 의 그림이 animations.json 에 없거나 한 장뿐입니다");
        }
    }
    if (mainBuildings == 0) {
        problem("isMainBuilding 인 건물이 하나도 없습니다 — 패배 판정이 성립하지 않습니다");
    }

    // ── 종족 ────────────────────────────────────────────────────────────
    std::cout << "  종족 " << registry.races().size() << "종\n";
    for (const auto& race : registry.races()) {
        const std::string sid { race.typeId.str() };
        bool gathers = false, builds = false, fights = false;
        const auto trains = [&registry, &race](const rts::core::type::TypeId unit) {
            return std::ranges::any_of(race.buildings, [&](const auto building) {
                return std::ranges::contains(registry.buildingOrDefault(building).produces, unit);
            });
        };
        for (const auto building : race.buildings) {
            const auto& d = registry.buildingOrDefault(building);
            fights = fights || registry.producesArmy(d);
            for (const auto unit : d.produces) {
                // 일꾼은 본진에서 나와야 한다. 병영에서만 나오면 병영을 지을 사람이 없다.
                gathers = gathers || (d.isMainBuilding && registry.unitOrDefault(unit).canGather);
                builds = builds || (d.isMainBuilding && registry.unitOrDefault(unit).canBuild);
                const auto base = registry.unitOrDefault(unit).convertsFrom;
                if (base.valid() && !trains(base)) {
                    problem("종족 '" + sid + "' 는 '" + std::string(unit.str()) + "' 의 바탕 '" +
                            std::string(base.str()) + "' 를 뽑지 못합니다");
                }
                if (base.valid() && registry.text("unit." + std::string(base.str())) == "unit." + std::string(base.str())) {
                    problem("유닛 '" + std::string(base.str()) + "' 의 이름이 strings/ko.json 에 없습니다");
                }
            }
        }
        if (!gathers || !builds) problem("종족 '" + sid + "' 의 본진이 일꾼을 뽑지 못합니다");
        if (!fights) problem("종족 '" + sid + "' 에 병력을 뽑는 건물이 없습니다");

        // 맵은 한 벌의 옛 id 로 적고 종족마다 대역을 둔다. 한 종족에서 빠지면 그 진영에 남의 건물이 선다.
        std::vector<rts::core::type::TypeId> onMaps = registry.buildingTypeIds();
        std::ranges::copy(registry.unitTypeIds(), std::back_inserter(onMaps));
        for (const auto onMap : onMaps) {
            const bool named = std::ranges::any_of(registry.races(), [onMap](const auto& other) {
                return other.standIns.contains(onMap.index());
            });
            if (named) {
                const auto mine = race.standInFor(onMap);
                if (!std::ranges::contains(race.buildings, mine) && !trains(mine)) {
                    problem("종족 '" + sid + "' 의 standIns 에 '" + std::string(onMap.str()) + "' 의 대역이 없습니다");
                }
            }
        }
    }

    // ── 자원 ────────────────────────────────────────────────────────────
    const auto resourceIds = registry.resourceTypeIds();
    std::cout << "  자원 " << resourceIds.size() << "종\n";
    for (const auto id : resourceIds) {
        const std::string sid { id.str() };
        const auto* d = registry.resource(id);
        if (!d) { problem("자원 '" + sid + "' 가 열거되었지만 조회되지 않습니다"); continue; }
        if (d->initialAmount <= 0)       problem("자원 '" + sid + "' 의 initialAmount 가 0 이하입니다");
        if (d->gatherAmountPerTrip <= 0) problem("자원 '" + sid + "' 의 gatherAmountPerTrip 이 0 이하입니다");
    }

    // ── 문구 ────────────────────────────────────────────────────────────
    // 빠진 문구는 키가 그대로 화면에 나온다. 채우지 못한 자리표시자도 마찬가지다.
    using rts::core::world::RefusalReason;
    std::vector<rts::core::world::OrderRefusal> refusals {
        { .reason = RefusalReason::NotEnoughResources, .missingGold = 1 },
        { .reason = RefusalReason::NotEnoughResources, .missingMana = 1 },
        { .reason = RefusalReason::NotEnoughResources, .missingGold = 1, .missingMana = 1 },
    };
    for (int r = static_cast<int>(RefusalReason::SupplyFull);
         r <= static_cast<int>(RefusalReason::TooFarToCast); ++r) {
        refusals.push_back({ .reason = static_cast<RefusalReason>(r),
                             .missingBuilding = registry.races().front().buildings.front(),
                             .missingUnit = registry.workerOf(registry.races().front()) });
    }
    for (const auto& refusal : refusals) {
        const auto text = rts::core::manager::refusalText(refusal);
        if (text.empty() || text.starts_with("refusal.") || text.find('{') != std::string::npos) {
            problem("명령 거절 이유의 문구가 strings/ko.json 에 없거나 덜 채워졌습니다: '" + text + "'");
        }
    }

    std::vector<std::string> keys {
        "menu.title", "menu.volume", "menu.surrender_question",
        "pause.title", "pause.hint", "speed.title", "speed.times", "result.hint", "result.replay_hint",
        "result.time", "result.you", "result.ally", "result.enemy",
        "result.gold", "result.mana", "result.trained", "result.lost", "result.army",
        "alert.unit", "alert.building",
        "tooltip.hotkey", "tooltip.time", "tooltip.needs"
    };
    // 비용이 없는 명령 버튼의 설명 창 (HudOverlay::tooltipOf).
    for (const std::string command : { "move", "stop", "hold", "attack_move", "patrol", "gather", "build",
                                       "repair", "cancel", "close_build_menu" }) {
        keys.push_back("command." + command);
        keys.push_back("command." + command + ".about");
    }
    // 로비가 고르게 하는 맵 (maps.json). 파일이 없거나 id 가 겹치면 목록에서 빠진다.
    {
        std::ifstream in { std::filesystem::path(target) / "maps.json" };
        const auto doc = nlohmann::json::parse(in, nullptr, false);
        const auto listed = doc.is_object() && doc.contains("maps") ? doc["maps"].size() : 0;
        const auto maps = rts::core::map::loadMapList(target);
        if (maps.empty() || maps.size() != listed) {
            problem("maps.json 의 맵 가운데 열 수 없는 것이 있습니다 (위의 [MapList] 메시지 참조)");
        }
        for (const auto& map : maps) {
            keys.push_back("map." + map.id);
            keys.push_back("map." + map.id + ".about");
        }
        for (const auto& [mode, id] : rts::core::app::kMatchModes) keys.push_back("lobby.mode." + std::string(id));
    }
    using rts::core::manager::GameMenu;
    for (int c = 0; c <= static_cast<int>(GameMenu::Choice::Back); ++c) {
        keys.emplace_back(GameMenu::textKey(static_cast<GameMenu::Choice>(c)));
    }
    for (const auto& key : keys) {
        if (const auto text = registry.text(key); text.empty() || text == key) {
            problem("문구가 strings/ko.json 에 없습니다: '" + key + "'");
        }
    }
    using rts::core::world::SaveNotice;
    for (int n = 0; n <= static_cast<int>(SaveNotice::NothingToLoad); ++n) {
        if (const auto text = rts::core::manager::saveText(static_cast<SaveNotice>(n));
            text.empty() || text.starts_with("save.")) {
            problem("저장 결과의 문구가 strings/ko.json 에 없습니다: '" + text + "'");
        }
    }

    // A picture that is not there shows only as a gap on the screen.
    for (const char* file : { "animations.json", "units.json", "buildings.json", "terrain.json" }) {
        std::ifstream in { std::filesystem::path(target) / file };
        const auto doc = nlohmann::json::parse(in, nullptr, false);
        if (doc.is_discarded()) continue;  // the registry has told so
        for (const auto& [where, value] : doc.flatten().items()) {
            const auto picture = value.is_string() ? value.get<std::string>() : std::string {};
            if (picture.ends_with(".png") && !std::filesystem::exists(std::filesystem::path(target) / ".." / picture)) {
                problem(std::string(file) + " 의 그림 " + picture + " 파일이 없습니다 (" + where + ")");
            }
        }
    }

    if (!loadedCleanly) {
        std::cerr << "[rts_sim_check] FAIL: 데이터 로드가 경고 없이 끝나지 않았습니다"
                     " (위의 [DataRegistry] 메시지 참조)\n";
        ++problems;
    }

    if (problems != 0) {
        std::cerr << "[rts_sim_check] 데이터 검증 " << problems << " 건 실패\n";
        return 1;
    }
    std::cout << "[rts_sim_check] 데이터 검증 통과\n";
    return 0;
}

int main(int argc, char** argv) {
    const auto parsed = parseArgs(argc, argv);
    if (!parsed) {
        return 2;
    }
    const Args args = *parsed;

    // 데이터 검증은 시뮬레이션을 돌리지 않는다. 다른 옵션과 섞지 않는다.
    if (args.validateData) {
        return validateData(args.dataDir);
    }

    // 룰셋은 한 번만 로드한다. (DataRegistry 는 프로세스 전역)
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_sim_check] FAIL: 런타임 데이터 로딩 실패\n";
        return 2;
    }

    RunOptions opts;
    opts.mapPath    = args.mapPath;
    opts.ticks      = args.ticks;
    opts.passiveAi  = args.passiveAi;
    opts.races      = args.races;
    opts.saveAtTick = args.saveAt;
    opts.savePath   = tempPath("rts_sim_check_save.json");
    opts.replayPath = args.replayPath;
    if (args.replayRoundtrip) {
        opts.record         = true;
        opts.recordSavePath = tempPath("rts_sim_check_replay.json");
    }

    std::cout << "[rts_sim_check] map=" << (args.mapPath.empty() ? "<default>" : args.mapPath)
              << " ticks=" << args.ticks;
    if (args.saveAt)              std::cout << " save-at=" << args.saveAt;
    if (!args.replayPath.empty()) std::cout << " replay=" << args.replayPath;
    if (args.repeat)              std::cout << " repeat=2";
    std::cout << '\n';

    const RunResult first = runOnce(opts);
    if (!first.ok) {
        return 2;
    }

    std::cout << "[rts_sim_check] ticks max=" << first.maxTickMs
              << "ms total=" << first.totalTickMs << "ms\n";

    if (args.verbose) {
        for (const auto& [tick, h] : first.hashes) {
            std::cout << "  tick " << tick << " = " << hex(h) << '\n';
        }
    }

    int failures = 0;

    // ── --print-hash : 골든 파일에 붙여 넣을 형식으로 출력 ───────────────────
    if (args.printHash) {
        json out;
        out["map"]        = args.mapPath.empty() ? "<default>" : args.mapPath;
        out["ticks"]      = args.ticks;
        out["simVersion"] = rts::core::sim::kSimVersion;
        json hashes = json::object();
        for (const Tick t : args.hashAt) {
            const auto it = first.hashes.find(t);
            if (it == first.hashes.end()) {
                std::cerr << "[rts_sim_check] 틱 " << t << " 의 해시가 없습니다 (--ticks 확인)\n";
                ++failures;
                continue;
            }
            hashes[std::to_string(t)] = hex(it->second);
        }
        out["hashes"] = hashes;
        std::cout << out.dump(2) << '\n';
    }

    // ── --golden : 기준값과 비교 ────────────────────────────────────────────
    if (!args.goldenPath.empty()) {
        std::ifstream in(args.goldenPath);
        if (!in) {
            std::cerr << "[rts_sim_check] 골든 파일을 열 수 없습니다: " << args.goldenPath << '\n';
            return 2;
        }
        json golden;
        try {
            in >> golden;
        } catch (const std::exception& e) {
            std::cerr << "[rts_sim_check] 골든 파일 파싱 실패: " << e.what() << '\n';
            return 2;
        }

        // 해시를 비교하기 전에 규칙 버전을 본다. 버전이 다르면 해시가 달라지는
        // 것이 정상이므로 "회귀"라고 보고하면 안 된다. docs/03-DETERMINISM.md 6장
        const auto goldenSim =
            golden.value("simVersion", static_cast<std::uint32_t>(0));
        const bool sameRules = (goldenSim == rts::core::sim::kSimVersion);
        if (!sameRules) {
            std::cerr << "[rts_sim_check] FAIL: 골든 파일의 시뮬레이션 규칙 버전이 다릅니다\n"
                      << "      골든   v" << goldenSim << '\n'
                      << "      현재   v" << rts::core::sim::kSimVersion << '\n'
                      << "      -> 규칙을 바꾼 커밋이라면 --print-hash 로 골든을 다시 뽑으십시오.\n"
                         "         규칙을 바꾸지 않았다면 kSimVersion 을 잘못 올린 것입니다.\n"
                         "         (해시 비교는 의미가 없으므로 건너뜁니다)\n";
            return 1;
        }

        const auto hashes = golden.value("hashes", json::object());
        if (hashes.empty()) {
            std::cerr << "[rts_sim_check] 골든 파일에 hashes 가 비어 있습니다.\n"
                         "  --print-hash 로 값을 뽑아 채운 뒤 다시 실행하십시오.\n";
            return 2;
        }

        for (const auto& [tickStr, expectedNode] : hashes.items()) {
            if (expectedNode.is_null()) {
                std::cerr << "[rts_sim_check] 골든 값이 null 입니다 (tick " << tickStr << ")\n";
                ++failures;
                continue;
            }
            const Tick tick = static_cast<Tick>(std::stoull(tickStr));
            const std::uint64_t expected =
                std::stoull(expectedNode.get<std::string>(), nullptr, 0);

            const auto it = first.hashes.find(tick);
            if (it == first.hashes.end()) {
                std::cerr << "[rts_sim_check] FAIL: 골든이 요구하는 틱 " << tick
                          << " 을 실행하지 않았습니다 (--ticks 를 늘리십시오)\n";
                ++failures;
                continue;
            }
            if (it->second != expected) {
                std::cerr << "[rts_sim_check] FAIL: 골든 해시 불일치\n"
                          << "      tick     " << tick << '\n'
                          << "      expected " << hex(expected) << '\n'
                          << "      actual   " << hex(it->second) << '\n'
                          << "      -> 리팩터링 커밋이라면 동작이 바뀐 것입니다.\n"
                             "         의도한 게임 변경이라면 골든 해시와 simVersion 을 갱신하십시오.\n"
                             "         원인을 좁히려면 --repeat 또는 --save-at 로 다시 돌려보십시오.\n";
                ++failures;
            }
        }
    }

    // ── --repeat : 실행 간 재현성 (D1) ──────────────────────────────────────
    if (args.repeat) {
        const RunResult second = runOnce(opts);
        if (!second.ok) {
            return 2;
        }
        if (!compareRuns(first, second, "run1", "run2")) {
            std::cerr << "      -> 같은 입력이 다른 결과를 냈습니다.\n"
                         "         docs/03-DETERMINISM.md 9장 체크리스트를 확인하십시오.\n";
            ++failures;
        } else {
            std::cout << "[rts_sim_check] OK: 2회 실행의 해시가 전 구간 동일\n";
        }
    }

    // ── --save-at : 스냅샷 완전성 (D2) ──────────────────────────────────────
    // saveAt 실행 결과를, 저장하지 않은 동일 실행과 비교한다.
    if (args.saveAt != 0) {
        RunOptions plain = opts;
        plain.saveAtTick = 0;
        plain.savePath.clear();
        const RunResult uninterrupted = runOnce(plain);
        if (!uninterrupted.ok) {
            return 2;
        }
        if (!compareRuns(uninterrupted, first, "no-save", "save+load")) {
            std::cerr << "      -> Save/Load 가 시뮬레이션 상태를 완전히 복원하지 못했습니다.\n"
                         "         위에 표시된 필드가 스냅샷에서 빠져 있을 가능성이 높습니다.\n";
            ++failures;
        } else {
            std::cout << "[rts_sim_check] OK: Save/Load 후에도 해시가 전 구간 동일\n";
        }

        std::error_code ec;
        std::filesystem::remove(opts.savePath, ec);
    }

    // ── --replay-roundtrip : 명령 스트림 재현성 (D3) ────────────────────────
    // 기록한 매치를 그대로 재생해 틱별 해시가 같은지 본다. 엔진도 30틱마다
    // divergence 를 로그로 보고하지만, 여기서는 전 구간을 다시 확인한다.
    if (args.replayRoundtrip) {
        RunOptions playback;
        playback.ticks      = args.ticks;
        playback.replayPath = opts.recordSavePath;
        playback.races      = args.races;  // a replay does not say who is a computer
        const RunResult replayed = runOnce(playback);
        if (!replayed.ok) {
            return 2;
        }
        if (!compareRuns(first, replayed, "recorded", "replayed")) {
            std::cerr << "      -> 리플레이 재생이 원본과 다릅니다.\n"
                         "         명령 스트림 또는 초기 월드 구성이 재현되지 않았습니다.\n";
            ++failures;
        } else {
            std::cout << "[rts_sim_check] OK: 리플레이 재생 해시가 전 구간 동일\n";
        }

        std::error_code ec;
        std::filesystem::remove(opts.recordSavePath, ec);
    }

    // ── --replay : 기존 리플레이 파일 재생 ──────────────────────────────────
    if (!args.replayPath.empty()) {
        std::cout << "[rts_sim_check] 리플레이 재생 완료 (틱 "
                  << (first.hashes.empty() ? 0 : first.hashes.rbegin()->first) << ")\n"
                  << "      divergence 메시지가 위에 없다면 통과입니다.\n";
    }

    if (failures != 0) {
        std::cerr << "[rts_sim_check] " << failures << " 건 실패\n";
        return 1;
    }

    std::cout << "[rts_sim_check] all checks passed\n";
    return 0;
}
