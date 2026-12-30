#include <filesystem>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "core/app/MatchConfig.hpp"
#include "core/app/SessionContext.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/MapData.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/replay/ReplayLog.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/sim/SimVersion.hpp"
#include "core/type/TypeId.hpp"
#include "core/tech/TechTreeValidator.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/AttackAlerts.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/lobby/LobbyUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    int g_failures = 0;

    void expect(const bool condition, const char* message) {
        if (!condition) {
            std::cerr << "[rts_headless_smoke] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::string dataPath(const char* relative) {
        return (std::filesystem::path(rts::core::data::DataRoot) / relative).string();
    }

    void testDataRegistry() {
        auto& registry = rts::core::data::DataRegistry::global();
        expect(registry.loadFromDirectory(rts::core::data::DataRoot),
               "DataRegistry loads all runtime JSON files");

        const auto* worker = registry.unitById("worker");
        const auto* barracks = registry.buildingById("barracks");
        const auto* gold = registry.resourceById("gold");
        expect(worker != nullptr, "worker unit id resolves");
        expect(barracks != nullptr, "barracks building id resolves");
        expect(gold != nullptr, "gold resource id resolves");
        expect(registry.sprite("command.default") != nullptr, "command.default sprite resolves");

        if (worker) {
            expect(worker->maxHp > 0.0f, "worker maxHp is positive");
            expect(worker->sightRange > 0.0f, "worker sightRange is positive");
        }
        if (barracks) {
            expect(!barracks->produces.empty(), "barracks has trainable units");
            expect(!barracks->requirements.empty(), "barracks keeps Town Hall prerequisite");
        }
        if (gold) {
            expect(gold->initialAmount > 0, "gold initial amount is positive");
        }
    }

    void testMapLoading() {
        const auto jsonMap = rts::core::map::loadMap(dataPath("maps/skirmish.json"));
        expect(jsonMap.width == 256, "skirmish.json width matches authored map");
        expect(jsonMap.height == 256, "skirmish.json height matches authored map");
        expect(jsonMap.tileSize == 16.0f, "skirmish.json tile size matches authored map");
        expect(jsonMap.buildings.size() >= 4, "skirmish.json loads starting buildings");
        expect(jsonMap.units.size() >= 2, "skirmish.json loads starting units");
        expect(jsonMap.resources.size() >= 2, "skirmish.json loads resources");

        const auto tmxMap = rts::core::map::loadMap(dataPath("maps/tiled_skirmish.tmx"));
        expect(tmxMap.width > 0, "tiled_skirmish.tmx has positive width");
        expect(tmxMap.height > 0, "tiled_skirmish.tmx has positive height");
        expect(tmxMap.tileSize > 0.0f, "tiled_skirmish.tmx has positive tile size");
        expect(tmxMap.buildings.size() >= 2, "tiled_skirmish.tmx loads buildings");
        expect(tmxMap.units.size() >= 2, "tiled_skirmish.tmx loads units");
        expect(tmxMap.resources.size() >= 2, "tiled_skirmish.tmx loads resources");

        // Portfolio showcase map (TMX): the CSV "collision" tile layer must load as
        // blocked tiles, and the object group must yield the full entity roster.
        const auto portfolio = rts::core::map::loadMap(dataPath("maps/portfolio.tmx"));
        expect(portfolio.width == 256 && portfolio.height == 256, "portfolio.tmx is 256x256");
        expect(portfolio.tileSize == 16.0f, "portfolio.tmx tile size is 16");
        expect(portfolio.buildings.size() == 8, "portfolio.tmx loads 8 buildings");
        expect(portfolio.units.size() == 28, "portfolio.tmx loads 28 units");
        expect(portfolio.resources.size() == 20, "portfolio.tmx loads 20 resources");
        expect(portfolio.blockedTiles.size() > 1000, "portfolio.tmx loads collision tiles");

        const float portfolioWorldW = static_cast<float>(portfolio.width) * portfolio.tileSize;
        const float portfolioWorldH = static_cast<float>(portfolio.height) * portfolio.tileSize;
        const auto inPortfolioBounds = [&](const rts::core::model::Vector2D& p) {
            return p.x >= 0.0f && p.y >= 0.0f &&
                   p.x <= portfolioWorldW && p.y <= portfolioWorldH;
        };
        const bool portfolioObjectsInBounds =
            std::all_of(portfolio.buildings.begin(), portfolio.buildings.end(),
                [&](const auto& b) { return inPortfolioBounds(b.position); }) &&
            std::all_of(portfolio.units.begin(), portfolio.units.end(),
                [&](const auto& u) { return inPortfolioBounds(u.position); }) &&
            std::all_of(portfolio.resources.begin(), portfolio.resources.end(),
                [&](const auto& r) { return inPortfolioBounds(r.position); });
        expect(portfolioObjectsInBounds, "portfolio.tmx entities stay inside map bounds");
    }

    void testTechTree() {
        using rts::core::tech::LockReason;
        using rts::core::tech::TechState;
        using rts::core::tech::TechTreeValidator;
        const auto townHall = rts::core::type::TypeId::intern("town_hall");
        const auto barracks = rts::core::type::TypeId::intern("barracks");

        const TechState empty {};
        expect(TechTreeValidator::canBuild(empty, townHall).ok,
               "Town Hall can be built without prerequisites");

        const auto barracksWithoutTownHall =
            TechTreeValidator::canBuild(empty, barracks);
        expect(!barracksWithoutTownHall.ok, "Barracks is locked without Town Hall");
        expect(barracksWithoutTownHall.reason == LockReason::MissingBuilding,
               "Barracks lock reason is MissingBuilding");

        TechState withTownHall {};
        withTownHall.completedBuildings.insert(townHall);
        expect(TechTreeValidator::canBuild(withTownHall, barracks).ok,
               "Barracks unlocks after Town Hall");
        expect(TechTreeValidator::canBuild(withTownHall, rts::core::type::TypeId::intern("no_such_building")).reason
               == LockReason::UnknownBuilding, "A building nobody defined cannot be built");
        expect(TechTreeValidator::canProduce(withTownHall, rts::core::type::TypeId::intern("worker")).ok,
               "Worker production has no extra tech prerequisite");
        expect(TechTreeValidator::canResearch(withTownHall, rts::core::data::UpgradeType::None).reason
               == LockReason::UnknownUpgrade,
               "Upgrade research reports UnknownUpgrade until upgrade content exists");
    }

    void testReplayLog() {
        namespace replay = rts::core::replay;
        namespace command = rts::core::command;

        replay::ReplayLog log;
        log.setMapPath(dataPath("maps/skirmish.json"));

        const command::MoveCommand move({ 128.0f, 256.0f }, true);
        auto serialized = replay::serializeLogicCommand(move);
        expect(serialized.has_value(), "MoveCommand serializes for replay");
        if (serialized) {
            log.record(3, *serialized);
        }
        log.checkpoint(30, 0xC0FFEEull);
        log.setMetadata("victory", 30);

        const auto path = std::filesystem::temp_directory_path() / "rts_headless_replay.json";
        expect(log.save(path.string()), "ReplayLog saves to temp file");

        replay::ReplayLog loaded;
        expect(loaded.load(path.string()), "ReplayLog loads from temp file");
        expect(loaded.mapPath() == dataPath("maps/skirmish.json"), "ReplayLog preserves map path");
        expect(loaded.lastTick() == 30, "ReplayLog preserves last tick from checkpoint");
        expect(loaded.result() == "victory", "ReplayLog preserves result metadata");
        expect(loaded.durationTicks() == 30, "ReplayLog preserves duration metadata");
        expect(loaded.hashForTick(30).value_or(0) == 0xC0FFEEull,
               "ReplayLog preserves hash checkpoint");
        expect(loaded.simVersion() == rts::core::sim::kSimVersion,
               "ReplayLog stamps and reads back the simulation rule version");
        expect(loaded.recordedWithCurrentRules(),
               "A replay written by this build reports current rules");

        const auto commands = loaded.commandsForTick(3);
        expect(commands.size() == 1, "ReplayLog returns command for recorded tick");
        if (!commands.empty()) {
            auto deserialized = replay::deserializeLogicCommand(commands.front()->cmd);
            const auto* deserializedMove =
                dynamic_cast<const command::MoveCommand*>(deserialized.get());
            expect(deserializedMove != nullptr, "ReplayLog deserializes MoveCommand");
            if (deserializedMove) {
                expect(deserializedMove->append(), "ReplayLog preserves append flag");
                expect(deserializedMove->target().x == 128.0f &&
                       deserializedMove->target().y == 256.0f,
                       "ReplayLog preserves move target");
            }
        }

        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    void testTypeId() {
        using rts::core::type::TypeId;

        // 같은 id 는 같은 핸들. 이것이 깨지면 == 비교가 전부 거짓말이 된다.
        const auto worker = TypeId::intern("worker");
        expect(worker.valid(), "TypeId::intern returns a valid handle");
        expect(TypeId::intern("worker") == worker, "Interning the same id twice yields one handle");
        expect(worker.str() == "worker", "TypeId remembers its string id");

        // 기본 생성자는 유효하지 않다 — "아직 정해지지 않음" 을 표현해야 한다.
        expect(!TypeId {}.valid(), "A default-constructed TypeId is invalid");
        expect(TypeId {}.str().empty(), "An invalid TypeId has no string");
        expect(TypeId {}.stableHash() == 0, "An invalid TypeId hashes to 0");
        expect(!TypeId::intern("").valid(), "Interning an empty id yields an invalid handle");

        // find 는 만들지 않는다. 데이터 검증이 모르는 id 를 조용히 등록하면
        // 오타가 새 타입이 되어 버린다.
        const auto before = TypeId::count();
        expect(!TypeId::find("no_such_type_id").has_value(), "find() misses an unknown id");
        expect(TypeId::count() == before, "find() does not intern");
        expect(TypeId::find("worker").has_value(), "find() hits an interned id");

        const auto warrior = TypeId::intern("warrior");
        expect(warrior != worker, "Different ids are different handles");

        // ★ stableHash 는 문자열의 FNV-1a 64 이며 **절대 바뀌면 안 된다.**
        //   worldHash 가 이 값을 먹으므로, 바뀌면 커밋된 골든 해시가 전부 무효가
        //   되고 옛 리플레이·세이브가 divergence 를 낸다.
        //   그래서 값을 손으로 박아 둔다 — 구현을 고치면 이 단언이 먼저 깨진다.
        //   docs/03-DETERMINISM.md H2
        expect(worker.stableHash()  == 0xa51a677d5b590177ull, "stableHash(\"worker\") is frozen");
        expect(warrior.stableHash() == 0xbc03e17025c5b689ull, "stableHash(\"warrior\") is frozen");
        expect(TypeId::intern("town_hall").stableHash() == 0xc31fe8940cab90e9ull,
               "stableHash(\"town_hall\") is frozen");
        expect(rts::core::type::fnv1a64("") == 0xcbf29ce484222325ull,
               "fnv1a64 of an empty string is the FNV offset basis");

        // index 와 stableHash 는 다른 값이다. 이것이 같아지는 구현이 나오면
        // 해시에 index 를 넣는 실수를 잡을 수 없게 된다.
        expect(static_cast<std::uint64_t>(worker.index()) != worker.stableHash(),
               "index() and stableHash() are not interchangeable");

        // 인터닝된 핸들의 문자열은 표가 커져도 무효화되지 않아야 한다
        // (내부 저장소가 deque 인 이유).
        const auto first = TypeId::intern("typeid_growth_probe");
        const auto keptView = first.str();
        for (int i = 0; i < 256; ++i) {
            TypeId::intern("typeid_filler_" + std::to_string(i));
        }
        expect(keptView == "typeid_growth_probe",
               "A TypeId string view survives later interning");
    }

    void testRegistryTypeIds() {
        using rts::core::type::TypeId;
        const auto& registry = rts::core::data::DataRegistry::global();

        // enum <-> TypeId 왕복. 이게 깨지면 1.6c 에서 모델을 옮길 수 없다.
        const auto workerId = registry.typeIdFor(::rts::UnitType::Worker);
        expect(workerId.valid(), "Registry binds a TypeId to every seeded unit enum");
        expect(workerId.str() == "worker", "The unit TypeId carries its canonical id");
        expect(registry.unitEnumFor(workerId) == ::rts::UnitType::Worker,
               "TypeId maps back to its unit enum");

        // 같은 데이터를 두 경로로 찾아도 같은 객체여야 한다.
        const auto* viaTypeId = registry.unit(workerId);
        expect(viaTypeId != nullptr, "unit(TypeId) finds a seeded unit");
        expect(viaTypeId == &registry.unit(::rts::UnitType::Worker),
               "unit(TypeId) and unit(enum) resolve to the same record");
        expect(viaTypeId->canGather, "The worker record reached by TypeId still gathers");
        expect(viaTypeId->typeId == workerId, "Static data carries its own TypeId");

        // ★ 모르는 id 는 nullptr 이어야 한다. 여기서 폴백을 돌려주면 맵의 오타가
        //   조용히 워리어로 둔갑하고, 맵 검증기가 아무것도 잡지 못한다.
        const auto bogus = TypeId::intern("definitely_not_a_unit");
        expect(registry.unit(bogus) == nullptr, "unit(TypeId) returns nullptr for an unknown id");
        expect(!registry.unitEnumFor(bogus).has_value(), "An unknown TypeId has no enum");

        // 건물과 자원도 같은 계약.
        const auto hallId = registry.typeIdFor(rts::core::model::BuildingType::TownHall);
        expect(hallId.str() == "town_hall", "The building TypeId carries its canonical id");
        expect(registry.building(hallId) != nullptr, "building(TypeId) finds a seeded building");
        expect(registry.building(hallId)->isMainBuilding,
               "The town hall record reached by TypeId is still the main building");
        expect(registry.building(bogus) == nullptr, "building(TypeId) rejects an unknown id");

        const auto goldId = registry.typeIdFor(
            rts::core::model::ResourceNode::ResourceType::Gold);
        expect(goldId.str() == "gold", "The resource TypeId carries its canonical id");
        expect(registry.resource(goldId) != nullptr, "resource(TypeId) finds a seeded resource");
        expect(registry.resource(bogus) == nullptr, "resource(TypeId) rejects an unknown id");

        // 정규 id 는 하나다. 별칭("lancer")을 인터닝해도 정규 TypeId 와 달라야
        // 하며, 레지스트리는 그것을 유닛으로 인정하지 않는다.
        expect(registry.unitById("lancer") != nullptr, "The legacy 'lancer' alias still resolves by string");
        expect(registry.unit(TypeId::intern("lancer")) == nullptr,
               "An alias is not a second TypeId for the same unit");
    }

    void testReplayCommandTypeIds() {
        namespace replay = rts::core::replay;
        namespace command = rts::core::command;
        using rts::core::type::TypeId;
        using json = nlohmann::json;

        // 생산 명령의 유닛 타입은 파일에 **문자열 id** 로 나가야 한다.
        // 숫자로 나가면 enum 선언 순서를 바꿨을 때 옛 리플레이가 조용히
        // 다른 유닛을 생산한다.
        const command::TrainUnitCommand train(7, TypeId::intern("archer"));
        const auto encoded = replay::serializeLogicCommand(train);
        expect(encoded.has_value(), "TrainUnitCommand serializes");
        if (encoded) {
            expect((*encoded)["ut"].is_string(), "The trained unit type is written as a string id");
            expect((*encoded)["ut"].get<std::string>() == "archer",
                   "The trained unit type uses its canonical id");
            auto back = replay::deserializeLogicCommand(*encoded);
            const auto* t = dynamic_cast<const command::TrainUnitCommand*>(back.get());
            expect(t != nullptr, "TrainUnitCommand deserializes");
            if (t) {
                expect(t->unit() == TypeId::intern("archer"),
                       "The trained unit type survives the round trip");
                expect(t->buildingId() == 7, "The building id survives the round trip");
            }
        }

        // 음수는 타입이 아니라 센티널("기본 유닛")이다. 변환하면 안 된다.
        const command::TrainUnitCommand fallback(-1);
        const auto encodedFallback = replay::serializeLogicCommand(fallback);
        expect(encodedFallback.has_value(), "The default-unit train command serializes");
        if (encodedFallback) {
            expect((*encodedFallback)["ut"].is_number_integer(),
                   "A sentinel unit type stays a number");
            auto back = replay::deserializeLogicCommand(*encodedFallback);
            const auto* t = dynamic_cast<const command::TrainUnitCommand*>(back.get());
            expect(t && !t->unit().valid(), "The sentinel survives the round trip");
        }

        // 옛 리플레이(숫자 타입)도 계속 읽혀야 한다.
        const json legacy { { "t", "train" }, { "bid", 3 },
                            { "ut", static_cast<int>(::rts::UnitType::Worker) } };
        auto legacyBack = replay::deserializeLogicCommand(legacy);
        const auto* lt = dynamic_cast<const command::TrainUnitCommand*>(legacyBack.get());
        expect(lt && lt->unit() == TypeId::intern("worker"),
               "A pre-1.6 replay with a numeric unit type still replays");

        // 모르는 유닛의 생산은 통째로 버린다. 센티널로 떨어뜨리면 그 건물의 기본 유닛이
        // 나와서, 기록에 없는 유닛을 생산하게 된다.
        const json unknown { { "t", "train" }, { "bid", 3 }, { "ut", "no_such_unit" } };
        expect(!replay::deserializeLogicCommand(unknown), "An order for an unknown unit id trains nothing");
        const json unknownNumber { { "t", "train" }, { "bid", 3 }, { "ut", 99 } };
        expect(!replay::deserializeLogicCommand(unknownNumber), "Nor does one for an unknown unit number");

        // 건설 명령도 같은 계약.
        const command::BuildCommand build(
            rts::core::type::TypeId::intern("town_hall"), { 10.f, 20.f });
        const auto encodedBuild = replay::serializeLogicCommand(build);
        expect(encodedBuild.has_value(), "BuildCommand serializes");
        if (encodedBuild) {
            expect((*encodedBuild)["bt"].get<std::string>() == "town_hall",
                   "The built building type uses its canonical id");
            const auto back = replay::deserializeLogicCommand(*encodedBuild);
            const auto* b = dynamic_cast<const command::BuildCommand*>(back.get());
            expect(b && b->building() == TypeId::intern("town_hall"), "and comes back as the same building");
        }
        const json legacyBuild { { "t", "build" }, { "bt", 1 }, { "x", 5.f }, { "y", 6.f } };
        const auto legacyBuildBack = replay::deserializeLogicCommand(legacyBuild);
        const auto* lb = dynamic_cast<const command::BuildCommand*>(legacyBuildBack.get());
        expect(lb && lb->building() == TypeId::intern("barracks"),
               "A pre-1.6 replay with a numeric building type still builds it");
        const json unknownBuild { { "t", "build" }, { "bt", "no_such_building" }, { "x", 5.f }, { "y", 6.f } };
        expect(!replay::deserializeLogicCommand(unknownBuild), "An order for an unknown building builds nothing");
    }

    void testModelTypeIds() {
        using rts::core::type::TypeId;
        const auto& registry = rts::core::data::DataRegistry::global();

        // 문자열 id 로 유닛을 만들 수 있다. 요구사항 1 이 필요로 하는 능력이다 —
        // 맵이 "worker" 라고 쓰면 코드가 enum 을 몰라도 유닛이 나와야 한다.
        const auto workerId = TypeId::intern("worker");
        rts::core::model::Unit fromId(workerId);
        expect(fromId.typeId() == workerId, "A unit built from a TypeId keeps that id");
        expect(fromId.canGather(), "A unit built from \"worker\" can gather");

        // enum 으로 만든 유닛도 같은 id 를 말한다. 두 경로가 갈리면 해시가
        // 무엇을 가리키는지 알 수 없게 된다.
        rts::core::model::Unit fromEnum(::rts::UnitType::Worker);
        expect(fromEnum.typeId() == fromId.typeId(),
               "Both constructors produce the same type id");

        // 건물과 자원도 자기 id 를 말한다 — worldHash 가 이 값을 먹는다.
        rts::core::model::Building hall(
            rts::core::model::BuildingType::TownHall, { 0.f, 0.f }, 0);
        expect(hall.typeId() == registry.typeIdFor(rts::core::model::BuildingType::TownHall),
               "A building reports its own type id");
        expect(hall.typeId().str() == "town_hall", "The building type id is the canonical id");

        rts::core::model::ResourceNode mine(
            { 0.f, 0.f }, rts::core::model::ResourceNode::ResourceType::Gold, 100, 10, 1.0f, 3);
        expect(mine.typeId().str() == "gold", "A resource node reports its own type id");

        // 모르는 id 로 만들면 기본 스탯으로 떨어진다. 생성자는 실패를 돌려줄 수
        // 없으므로, 호출 전에 registry.unit(TypeId) 로 확인하는 것이 계약이다.
        const auto unknown = TypeId::intern("no_such_unit_id");
        expect(registry.unit(unknown) == nullptr, "The registry rejects an unknown unit id");
        rts::core::model::Unit fallback(unknown);
        expect(!fallback.canGather(), "A unit from an unknown id falls back to default stats");
    }

    // ★ 이 테스트는 전역 레지스트리를 건드린다. 임시 디렉터리의 units.json 을
    //   읽힌 뒤 반드시 실제 data 디렉터리를 다시 읽혀 원상복구한다.
    //   그래서 호출 순서상 마지막 근처에 둔다.
    void testUnitFromJsonWithoutEnum() {
        using rts::core::type::TypeId;
        auto& registry = rts::core::data::DataRegistry::global();

        // enum 에 없는 유닛. 요구사항 1 의 핵심 — 맵/룰셋이 유닛을 정의한다.
        const auto dir = std::filesystem::temp_directory_path() / "rts_smoke_newunit";
        std::filesystem::create_directories(dir);
        {
            std::ofstream out(dir / "buildings.json");
            out << R"({
  "buildings": [
    {
      "id": "watchtower_smoke_test",
      "displayName": "Watchtower",
      "maxHp": 400.0,
      "footprintWidth": 2,
      "footprintHeight": 2,
      "sightRange": 18.0,
      "goldCost": 80,
      "isMainBuilding": false
    }
  ]
})";
        }
        {
            std::ofstream out(dir / "resources.json");
            out << R"({
  "resources": [
    {
      "id": "crystal_smoke_test",
      "displayName": "Crystal",
      "initialAmount": 800,
      "gatherAmountPerTrip": 5,
      "footprintWidth": 1,
      "footprintHeight": 1
    }
  ]
})";
        }
        {
            std::ofstream out(dir / "units.json");
            out << R"({
  "units": [
    {
      "id": "scout_smoke_test",
      "displayName": "Scout",
      "maxHp": 55.0,
      "moveSpeed": 210.0,
      "sightRange": 14.0,
      "collisionRadius": 20.0,
      "canGather": true,
      "countsAsArmy": false,
      "goldCost": 25
    }
  ]
})";
        }

        // buildings.json / resources.json 이 없으므로 false 를 돌려주지만,
        // units.json 은 읽힌다. 시드된 나머지 데이터는 그대로 남는다.
        registry.loadFromDirectory(dir.string());

        const auto* scout = registry.unitById("scout_smoke_test");
        expect(scout != nullptr, "A unit id with no enum is registered from units.json");
        if (scout) {
            expect(scout->maxHp == 55.0f, "The new unit keeps its authored maxHp");
            expect(scout->moveSpeed == 210.0f, "The new unit keeps its authored moveSpeed");
            expect(scout->canGather, "The new unit keeps its authored capabilities");
            expect(!scout->countsAsArmy, "The new unit keeps countsAsArmy = false");
            expect(scout->typeId.valid(), "The new unit carries a TypeId");
            expect(scout->typeId.str() == "scout_smoke_test", "The TypeId is the authored id");
        }

        // TypeId 로도 같은 레코드가 나와야 한다.
        const auto scoutId = TypeId::intern("scout_smoke_test");
        expect(registry.unit(scoutId) == scout, "unit(TypeId) and unitById agree for a new unit");
        // enum 이 없는 유닛이므로 역방향 매핑은 없어야 한다.
        expect(!registry.unitEnumFor(scoutId).has_value(), "A new unit has no legacy enum");

        // 모델도 만들어져야 한다. 여기까지 되면 "데이터가 유닛을 정의한다" 가
        // 성립한 것이다 (스폰·스프라이트 연결은 1.6d 이후).
        rts::core::model::Unit built(scoutId);
        expect(built.typeId() == scoutId, "A unit built from the new id keeps it");
        expect(built.getMaxHp() == 55.0f, "The built unit uses the authored stats");
        expect(built.canGather(), "The built unit has the authored gather capability");

        // 건물과 자원도 같은 계약이어야 한다 — 세 로더가 같은 패턴을 쓴다.
        const auto* tower = registry.buildingById("watchtower_smoke_test");
        expect(tower != nullptr, "A building id with no enum is registered from buildings.json");
        if (tower) {
            expect(tower->maxHp == 400.0f, "The new building keeps its authored maxHp");
            expect(tower->footprintWidth == 2, "The new building keeps its authored footprint");
            expect(!tower->isMainBuilding, "The new building is not a main building");
            // It used to start as a copy of the barracks.
            expect(tower->produces.empty() && tower->requirements.empty(),
                   "What the new building leaves out is not that of the barracks");
            expect(tower->typeId.str() == "watchtower_smoke_test", "The new building carries its id");
        }

        const auto* crystal = registry.resourceById("crystal_smoke_test");
        expect(crystal != nullptr, "A resource id with no enum is registered from resources.json");
        if (crystal) {
            expect(crystal->initialAmount == 800, "The new resource keeps its authored amount");
            expect(crystal->gatherAmountPerTrip == 5, "The new resource keeps its gather amount");
            expect(crystal->typeId.str() == "crystal_smoke_test", "The new resource carries its id");
        }

        // 내장 타입은 그대로 남아 있어야 한다 — 로드는 덮어쓰기지 교체가 아니다.
        expect(registry.buildingById("town_hall") != nullptr, "Built-in buildings survive a partial load");
        expect(registry.resourceById("gold") != nullptr, "Built-in resources survive a partial load");

        // 원상복구. 이후 테스트가 실제 데이터를 보게 한다.
        expect(registry.loadFromDirectory(rts::core::data::DataRoot),
               "The real data directory reloads cleanly afterwards");
        const auto* worker = registry.unitById("worker");
        expect(worker != nullptr && worker->typeId.str() == "worker",
               "Reloading restores the built-in units");

        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    void testFixedMath() {
        using rts::core::sim::Fixed;
        using rts::core::sim::FixedVec2;
        const FixedVec2 next = rts::core::sim::stepToward(
            { Fixed::fromInt(0), Fixed::fromInt(0) },
            { Fixed::fromInt(0), Fixed::fromInt(8) },
            Fixed::fromInt(2));
        expect(next == FixedVec2 { Fixed::fromInt(0), Fixed::fromInt(2) },
               "Fixed stepToward advances deterministically");
    }

    // Runs the default portfolio.tmx match for 90 ticks and returns the slowest
    // tick in milliseconds.
    double runPortfolioTicks(const bool enemyAiPassive, const char* label) {
        using clock = std::chrono::steady_clock;

        rts::core::command::LogicCommandBus bus;
        rts::core::command::LogicCommandRouter router;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.enemyAiPassive = enemyAiPassive;
        config.recordReplay = false;  // tests never write replay files
        rts::core::manager::GameLogicManager logic(bus, router, world, config);

        {
            const auto lock = world.acquireReadLock();
            expect(world.gridWidth() == 256 && world.gridHeight() == 256,
                   "portfolio.tmx default match initializes 256x256 terrain");
            expect(world.getElements().size() == 56,
                   "portfolio.tmx default match spawns the full entity roster");
        }

        constexpr int ticks = 90;
        double maxTickMs = 0.0;
        double totalTickMs = 0.0;
        for (int i = 0; i < ticks; ++i) {
            const auto start = clock::now();
            logic.tick(rts::core::sim::kFixedDeltaSeconds);
            const auto elapsed = std::chrono::duration<double, std::milli>(
                clock::now() - start).count();
            maxTickMs = std::max(maxTickMs, elapsed);
            totalTickMs += elapsed;
        }

        {
            const auto lock = world.acquireReadLock();
            expect(world.currentTick() == ticks,
                   "portfolio.tmx default match advances simulation ticks");
        }

        std::cout << "[rts_headless_smoke] portfolio.tmx (" << label << ") " << ticks
                  << " ticks max=" << maxTickMs
                  << "ms total=" << totalTickMs << "ms\n";
        return maxTickMs;
    }

    void testPortfolioGameTicks() {
        // The old portfolio freeze held the write lock for multiple seconds inside
        // one logic tick, which made GameScene's read lock look deadlocked. This
        // budget was set with the passive enemy AI, so it is checked in that mode.
        const double passiveMax = runPortfolioTicks(true, "passive AI");
        expect(passiveMax < 100.0, "portfolio.tmx passive-AI tick stays under 100ms");

        // Aggressive AI sends units on long cross-map A* paths; a single tick can
        // spike while those resolve (known issue, roadmap M7-E2-02). Guard only
        // against freezes here, not the 30Hz budget.
        const double aggressiveMax = runPortfolioTicks(false, "aggressive AI");
        expect(aggressiveMax < 500.0, "portfolio.tmx aggressive-AI tick never freezes (<500ms)");
    }

    void testCameraBoundsFollowPortfolioMap() {
        rts::core::command::LogicCommandBus logicBus;
        rts::core::command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        rts::core::command::UICommandRouter uiRouter;
        rts::core::render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
        }

        const auto& worldSize = camera.worldSize();
        expect(std::abs(worldSize.x - 4096.0f) < 0.01f &&
               std::abs(worldSize.y - 4096.0f) < 0.01f,
               "game UI camera bounds follow portfolio.tmx world size");

        camera.setViewportSize({ 1920.0f, 1080.0f });
        camera.setPosition({ 4096.0f, 4096.0f });
        const auto& cameraPos = camera.position();
        expect(std::abs(cameraPos.x - 2176.0f) < 0.01f &&
               std::abs(cameraPos.y - 3016.0f) < 0.01f,
               "portfolio.tmx camera can pan to the lower map edge");

        const auto& grid = world.gridQuery();
        expect(grid.isBlockedStatic({ 35, 205 }),
               "portfolio.tmx building pathing keeps wider clearance around town hall");

        rts::core::manager::CollisionSystem collision;
        rts::core::model::Unit probe(rts::UnitType::Worker);
        expect(collision.canMoveUnitTo(world, probe, { 3000.0f, 3000.0f }),
               "collision bounds follow the loaded portfolio.tmx map size");
    }

    // Blocked tiles must reach the renderer, but as one shared copy instead of one per frame.
    void testBlockedTilesReachTheRenderer() {
        namespace render = rts::core::render;
        rts::core::command::LogicCommandBus logicBus;
        rts::core::command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.mapPath = dataPath("maps/portfolio.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        rts::core::command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        // Runs one UI frame and returns the terrain it hands to the renderer.
        const auto renderFrame = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            std::shared_ptr<const render::TerrainGrid> drawn, minimap;
            bool terrainFirst = false, sawWorldCommand = false;
            for (const auto& command : renderQueue.commands()) {
                if (const auto* terrain = std::get_if<render::DrawTerrain>(&command.data)) {
                    drawn = terrain->grid;
                    terrainFirst = !sawWorldCommand;
                } else if (const auto* map = std::get_if<render::UpdateMinimap>(&command.data)) {
                    minimap = map->terrain;
                }
                sawWorldCommand = sawWorldCommand || command.layer == render::RenderLayer::World;
            }
            expect(drawn != nullptr, "the game UI sends the blocked terrain to the renderer");
            expect(terrainFirst, "terrain is emitted before anything that stands on it");
            expect(drawn == minimap, "the minimap shares the terrain of the world view");
            return drawn;
        };

        const auto first = renderFrame();
        if (!first) {
            return;
        }
        expect(std::count(first->blocked.begin(), first->blocked.end(), 1) == 1720,
               "every blocked tile of portfolio.json reaches the renderer");
        expect(first->isBlocked(34, 188) && !first->isBlocked(33, 188) && first->tileSize == 16.0f,
               "terrain cells keep their map coordinates");
        expect(!first->isBlocked(-1, 0) && !first->isBlocked(0, first->height),
               "cells outside the map are not drawn as blocked");

        for (int tick = 0; tick < 30; ++tick) {
            logic.tick(rts::core::sim::kFixedDeltaSeconds);
        }
        expect(renderFrame() == first, "terrain is not copied again while the match runs");

        {
            const auto lock = world.acquireWriteLock();
            world.setTileBlocked(10, 10, true);
        }
        const auto changed = renderFrame();
        expect(changed && changed != first && changed->isBlocked(10, 10),
               "changed blocked tiles reach the renderer");

        // Maps are loaded through blockTiles, a separate path from setTileBlocked.
        const auto revision = world.terrainRevision();
        {
            const auto lock = world.acquireWriteLock();
            world.blockTiles({ { 12, 10 }, { 13, 10 } });
        }
        expect(world.terrainRevision() != revision, "blockTiles moves the terrain revision");
        const auto bulk = renderFrame();
        expect(bulk && bulk != changed && bulk->isBlocked(12, 10) && bulk->isBlocked(13, 10),
               "tiles blocked in bulk reach the renderer");
    }

    // A refused order shows its reason and sounds once, whether the UI or the simulation refused it.
    void testRefusalsReachTheScreen() {
        namespace render = rts::core::render;
        rts::core::command::LogicCommandBus logicBus;
        rts::core::command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.mapPath = dataPath("maps/portfolio.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        rts::core::command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        const auto setGold = [&](const int gold) {
            const auto lock = world.acquireWriteLock();
            auto resources = world.playerResources(world.localPlayerId());
            resources.gold = gold;
            world.setPlayerResources(world.localPlayerId(), resources);
        };
        // Runs one UI frame: the notice on it, and how often the refusal sound starts.
        struct Frame { std::string notice; int sounds; bool barracksLocked; };
        const auto renderFrame = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            Frame frame { {}, 0, false };
            for (const auto& command : renderQueue.commands()) {
                if (const auto* notice = std::get_if<render::UpdateHudNotice>(&command.data)) {
                    frame.notice = notice->text;
                } else if (const auto* sound = std::get_if<render::PlaySound>(&command.data)) {
                    frame.sounds += sound->cue == "shortage" ? 1 : 0;
                } else if (const auto* selection = std::get_if<render::UpdateHudSelection>(&command.data)) {
                    for (const auto& option : selection->buildOptions) {
                        if (option.building == rts::core::type::TypeId::intern("barracks")) {
                            frame.barracksLocked = option.locked;
                        }
                    }
                }
            }
            return frame;
        };
        // What a right-click on the ground sends to the simulation.
        const auto rightClickBuilds = [&] {
            logicBus.clear();
            uiRouter.dispatch(rts::core::command::MouseRightPressedCommand({ 400.0f, 400.0f }));
            rts::core::command::LogicCommandPtr sent;
            return logicBus.tryPop(sent) &&
                   dynamic_cast<const rts::core::command::BuildCommand*>(sent.get()) != nullptr;
        };

        rts::core::ecs::EntityId workerId {};
        {
            const auto lock = world.acquireReadLock();
            for (const auto& element : world.getElements()) {
                const auto unit = std::dynamic_pointer_cast<rts::core::model::Unit>(element);
                if (unit && unit->canBuild() && unit->getTeamId() == world.localPlayerId()) {
                    workerId = unit->entityId();
                }
            }
        }
        const rts::core::command::BuildMenuSelectCommand pickBarracks(rts::core::type::TypeId::intern("barracks"));
        const rts::core::command::GameplayInputCommand buildKey(rts::core::command::GameplayInputAction::Build);

        setGold(rts::core::data::buildingStaticDataFor(rts::core::model::BuildingType::Barracks).goldCost - 50);
        uiRouter.dispatch(buildKey);
        expect(renderFrame().notice.empty(), "the build key without a worker says nothing");

        logicRouter.dispatch(rts::core::command::SelectEntityCommand(workerId.index, workerId.generation));
        expect(renderFrame().barracksLocked, "a barracks that is too expensive is locked in the build menu");
        uiRouter.dispatch(pickBarracks);
        const auto refused = renderFrame();
        expect(refused.notice == "금이 50 부족합니다" && refused.sounds == 1,
               "picking a building that is too expensive says how much is missing");
        const auto later = renderFrame();
        expect(later.notice == refused.notice && later.sounds == 0, "the notice stays, its sound does not repeat");
        expect(!rightClickBuilds(), "a refused building is not armed");

        logicRouter.dispatch(rts::core::command::BuildCommand(
            rts::core::type::TypeId::intern("town_hall"), { 3000.0f, 3000.0f }));
        const auto fromSimulation = renderFrame();
        const int missing = rts::core::data::buildingStaticDataFor(rts::core::model::BuildingType::TownHall).goldCost -
                            rts::core::data::buildingStaticDataFor(rts::core::model::BuildingType::Barracks).goldCost + 50;
        expect(fromSimulation.notice == "금이 " + std::to_string(missing) + " 부족합니다" && fromSimulation.sounds == 1,
               "an order refused by the simulation is shown too");
        expect(renderFrame().sounds == 0, "a refusal of the simulation sounds once");

        setGold(500);
        expect(!renderFrame().barracksLocked, "a barracks that can be paid is not locked");
        uiRouter.dispatch(buildKey);
        expect(renderFrame().sounds == 0 && rightClickBuilds(), "a building that can be paid is armed");
    }

    // The menu (Esc) and the Pause key, from the key to the simulation and back to the screen.
    void testMenuAndPause() {
        namespace command = rts::core::command;
        namespace render = rts::core::render;
        using rts::core::model::Key;
        using rts::core::world::GameResult;
        using Labels = std::vector<std::string>;

        const auto folder = std::filesystem::temp_directory_path() / "rts_headless_smoke_menu";
        std::error_code ec;
        std::filesystem::remove_all(folder, ec);
        const auto settingsFile = (folder / "settings.json").string();
        rts::core::app::SessionContext::instance().useSettingsFile(settingsFile);

        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.mapPath = dataPath("maps/portfolio.json");
        config.saveDirectory = folder.string();
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1920.0f, 1080.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        struct Frame {
            bool paused { false };  // something says that the match stands still
            render::UpdateGameMenu menu;
            std::string notice;
            bool buildMenuOpen { false };
            float volume { -1.0f };  // only when it changed

            Labels labels() const {
                Labels result;
                for (const auto& button : menu.buttons) result.push_back(button.label);
                return result;
            }
        };
        const auto renderFrame = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            Frame frame;
            for (const auto& item : renderQueue.commands()) {
                if (const auto* menu = std::get_if<render::UpdateGameMenu>(&item.data)) {
                    frame.paused = true;
                    frame.menu = *menu;
                } else if (const auto* notice = std::get_if<render::UpdateHudNotice>(&item.data)) {
                    frame.notice = notice->text;
                } else if (const auto* selection = std::get_if<render::UpdateHudSelection>(&item.data)) {
                    frame.buildMenuOpen = selection->buildMenuOpen;
                } else if (const auto* volume = std::get_if<render::SetVolume>(&item.data)) {
                    frame.volume = volume->volume;
                }
            }
            return frame;
        };
        const auto press = [&](const Key key, const bool repeated = false) {
            uiRouter.dispatch(command::KeyPressedCommand(
                key, rts::core::model::Scan::Unknown, rts::core::model::KeyModifier::None, repeated));
        };
        const auto click = [&](const std::string& label) {
            for (const auto& button : renderFrame().menu.buttons) {
                if (button.label != label) continue;
                const rts::core::model::Vector2D middle {
                    (button.rect.left() + button.rect.right()) * 0.5f,
                    (button.rect.top() + button.rect.bottom()) * 0.5f
                };
                uiRouter.dispatch(command::MouseMoveCommand(middle));
                uiRouter.dispatch(command::MouseLeftPressedCommand(middle));
                uiRouter.dispatch(command::MouseLeftReleasedCommand(middle));
                return true;
            }
            return false;
        };
        // Runs the simulation for one turn of its thread. Returns how many ticks it moved on.
        const auto turn = [&] {
            const auto before = world.currentTick();
            command::LogicCommandPtr sent;
            while (logicBus.tryPop(sent)) logicRouter.dispatch(*sent);
            logic.tick(rts::core::sim::kFixedDeltaSeconds);
            return static_cast<int>(world.currentTick() - before);
        };
        const Labels playing { "계속", "저장", "불러오기", "설정", "항복" };

        expect(!renderFrame().paused && turn() == 1, "a match starts without a menu");

        // ── Esc ──
        press(Key::Escape);
        auto frame = renderFrame();
        expect(frame.menu.title == "메뉴" && frame.labels() == playing, "Esc opens the menu of a running match");
        expect(turn() == 0, "the match stands still under the menu");
        press(Key::Escape, true);
        expect(renderFrame().menu.buttons.size() == playing.size(), "holding Esc does not close the menu again");
        press(Key::Escape);
        expect(!renderFrame().paused && turn() == 1, "Esc closes the menu and the match goes on");
        for (const rts::core::model::Vector2D size : { rts::core::model::Vector2D { 1280.0f, 720.0f },
                                                       { 1920.0f, 1080.0f }, { 3840.0f, 2160.0f } }) {
            rts::core::manager::GameMenu menu;
            menu.open();
            const auto panel = menu.view(rts::core::manager::GameMenu::Match::Playing, size, {}, 0, 100).panel;
            // The console's height (HudOverlay::layout) and the notice above it.
            const float free = size.y - std::clamp(size.y * 0.24f, 220.0f, 270.0f) - 52.0f;
            expect(panel.top() > 0.0f && panel.bottom() < free, "the menu leaves the console and the notice free");
        }

        // ── One thing at a time ──
        uiRouter.dispatch(command::GameplayInputCommand(command::GameplayInputAction::AttackMove));
        press(Key::Escape);
        expect(!renderFrame().paused, "Esc only takes back an armed order");
        rts::core::ecs::EntityId workerId {};
        {
            const auto lock = world.acquireReadLock();
            for (const auto& element : world.getElements()) {
                const auto unit = std::dynamic_pointer_cast<rts::core::model::Unit>(element);
                if (unit && unit->canBuild() && unit->getTeamId() == world.localPlayerId()) {
                    workerId = unit->entityId();
                }
            }
        }
        uiRouter.dispatch(command::ShowBuildMenuCommand(true));
        expect(!renderFrame().buildMenuOpen, "there is no build menu without a worker");
        logicRouter.dispatch(command::SelectEntityCommand(workerId.index, workerId.generation));
        uiRouter.dispatch(command::ShowBuildMenuCommand(true));
        expect(renderFrame().buildMenuOpen, "the build menu of a worker opens");
        press(Key::Escape);
        frame = renderFrame();
        expect(!frame.buildMenuOpen && !frame.paused, "Esc closes the build menu before it opens the other");

        // ── Pause key ──
        press(Key::Pause);
        frame = renderFrame();
        expect(frame.paused && frame.menu.title == "일시정지" && frame.menu.buttons.empty() && turn() == 0,
               "the Pause key stops the match without a menu");
        press(Key::Pause, true);
        expect(renderFrame().paused, "holding Pause does not go on again");
        const auto cameraAt = camera.position();
        press(Key::Right);
        expect(camera.position().x > cameraAt.x, "the camera moves in a pause");
        logicBus.clear();
        uiRouter.dispatch(command::MouseRightPressedCommand({ 400.0f, 400.0f }));
        uiRouter.dispatch(command::MouseLeftPressedCommand({ 400.0f, 400.0f }));
        uiRouter.dispatch(command::MouseLeftReleasedCommand({ 500.0f, 500.0f }));
        press(Key::S);
        press(Key::Num1);
        command::LogicCommandPtr sent;
        expect(!logicBus.tryPop(sent), "no order leaves the screen in a pause");
        press(Key::Escape);
        press(Key::Escape);
        turn();
        expect(renderFrame().paused && turn() == 0, "closing the menu keeps the pause of the key");
        press(Key::Pause);
        expect(!renderFrame().paused && turn() == 1, "the Pause key goes on");

        // ── Save and load ──
        press(Key::Escape);
        expect(click("불러오기") && turn() == 0, "the load button is there");
        frame = renderFrame();
        expect(frame.notice == "저장한 게임이 없습니다" && frame.labels() == playing,
               "a load without a save says so and keeps the menu");
        expect(click("저장") && turn() == 0 && renderFrame().notice == "게임을 저장했습니다",
               "a save from the menu is confirmed");
        const auto savedTick = world.currentTick();
        click("계속");
        for (int i = 0; i < 5; ++i) turn();
        press(Key::Escape);
        turn();
        click("불러오기");
        turn();
        expect(world.currentTick() == savedTick, "a load from the menu goes back to the save");
        frame = renderFrame();
        expect(frame.notice == "저장한 게임을 불러왔습니다" && !frame.paused && turn() == 1,
               "a loaded match goes on at once");

        // ── Settings ──
        press(Key::Escape);
        click("설정");
        frame = renderFrame();
        expect(frame.menu.hint == "소리 크기 100%      게임 속도 1배" && frame.volume < 0.0f, "the settings show the volume");
        click("작게");
        frame = renderFrame();
        expect(frame.menu.hint == "소리 크기 90%      게임 속도 1배" && frame.volume == 90.0f, "the volume goes down");
        expect(rts::core::app::UserSettings::load(settingsFile).volume == 90, "the volume is kept in the file");
        for (int i = 0; i < 12; ++i) click("작게");
        expect(renderFrame().menu.hint == "소리 크기 0%      게임 속도 1배", "the volume ends at 0");
        click("크게");
        press(Key::Escape);
        expect(renderFrame().labels() == playing, "Esc goes back from the settings to the menu");

        // ── Surrender ──
        click("항복");
        frame = renderFrame();
        expect(frame.menu.hint == "정말 항복할까요?" && world.gameResult() == GameResult::InProgress,
               "a surrender has to be confirmed");
        click("뒤로");
        expect(renderFrame().labels() == playing, "a surrender can be taken back");
        click("항복");
        click("항복");
        expect(turn() == 1 && world.gameResult() == GameResult::Defeat, "a confirmed surrender is a defeat");
        expect(!renderFrame().paused, "nothing covers the result");
        press(Key::Escape);
        expect((renderFrame().labels() == Labels { "다시 하기", "불러오기", "설정", "로비로 나가기" }),
               "the menu after a match leads on");
        click("다시 하기");
        turn();
        expect(world.gameResult() == GameResult::InProgress && world.currentTick() == 1,
               "the match can be played again from the menu");

        // ── Replay ──
        world.setReplayActive(true);
        logicBus.clear();
        press(Key::Escape);
        expect((renderFrame().labels() == Labels { "계속", "설정", "로비로 나가기" }), "a replay has a menu too");
        logicBus.clear();
        click("로비로 나가기");
        expect(logicBus.tryPop(sent) && dynamic_cast<const command::QuitToLobbyCommand*>(sent.get()),
               "the lobby is reached through the menu");

        std::ofstream(settingsFile) << "{ \"volume\": 900 }";
        expect(rts::core::app::UserSettings::load(settingsFile).volume == 100, "a volume out of range is limited");
        std::ofstream(settingsFile) << "[ 1,";
        expect(rts::core::app::UserSettings::load(settingsFile).volume == 100, "broken settings are the defaults");
        std::filesystem::remove_all(folder, ec);
    }

    // Which hits sound the alarm: out of view, and one place every ten seconds.
    void testAttackAlertsCountPlacesAndTime() {
        using rts::core::manager::AttackAlerts;
        using Position = rts::core::model::Vector2D;
        const Position base { 1000.0f, 1000.0f };
        const Position besideBase { 1500.0f, 1500.0f };
        const Position outpost { 3000.0f, 1000.0f };
        constexpr auto kQuiet = AttackAlerts::kQuietTicks;
        expect(kQuiet == 300, "a place is quiet for ten seconds");

        AttackAlerts alerts;
        expect(!alerts.lastPlace() && alerts.pings(0).empty(), "nothing is under attack at first");
        expect(alerts.hit(base, 100, false), "the first hit sounds the alarm");
        expect(!alerts.hit(base, 101, false) && !alerts.hit(besideBase, 200, false),
               "more hits in the same place do not");
        expect(alerts.hit(outpost, 200, false), "another place has an alarm of its own");
        expect(alerts.lastPlace() == outpost && alerts.pings(200).size() == 2, "both places are shown");
        expect(!alerts.hit(base, 100 + kQuiet - 1, false) && alerts.hit(besideBase, 100 + kQuiet, false),
               "a fight that goes on sounds again after ten seconds");
        expect(alerts.lastPlace() == besideBase, "the last alarm is the place to look at");

        const auto pings = alerts.pings(100 + kQuiet + AttackAlerts::kPingTicks / 2);
        expect(pings.size() == 1 && pings.front().age == 0.5f, "a ping ages");
        expect(alerts.pings(100 + kQuiet + AttackAlerts::kPingTicks).empty(), "a ping ends");

        alerts.clear();
        expect(!alerts.lastPlace() && alerts.pings(100 + kQuiet).empty(), "a new match knows nothing");
        expect(!alerts.hit(base, 0, true) && !alerts.hit(base, 250, true) && !alerts.lastPlace() &&
               alerts.pings(250).empty(), "what the player watches makes no alarm");
        expect(!alerts.hit(base, 250 + kQuiet - 1, false), "looking away from a fight does not set it off");
        expect(alerts.hit(base, 250 + kQuiet, false), "but ten seconds later it does");
        expect(!alerts.hit(base, 260 + kQuiet, true) && alerts.pings(260 + kQuiet).empty(),
               "a ping ends when the player looks");
    }

    // From a hit in the simulation to the sound, the words, the minimap and the Space key.
    // Arrows fly at the height of the bow, so the flashes at both ends must be up there too.
    void testFlashesAreAsHighAsTheShots() {
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        rts::core::command::LogicCommandBus logicBus;
        rts::core::command::LogicCommandRouter logicRouter;
        world_ns::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.mapPath = dataPath("maps/portfolio.json");
        config.races[config.localPlayerId] = rts::core::type::TypeId::intern("monster");  // the game draws their shadows
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        rts::core::command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        logic.tick(rts::core::sim::kFixedDeltaSeconds);  // the player's units look around

        const auto lock = world.acquireWriteLock();
        rts::core::model::Vector2D place {};
        for (const auto& element : world.getElements()) {
            const auto unit = std::dynamic_pointer_cast<rts::core::model::Unit>(element);
            if (unit && unit->getTeamId() == world.localPlayerId()) place = unit->getPosition();
        }
        world_ns::emitEffect(world, world_ns::EffectType::AttackFlash, place, 28.0f, 0.2f);
        world_ns::emitEffect(world, world_ns::EffectType::HitSpark, place, 40.0f, 0.3f);
        world_ns::emitEffect(world, world_ns::EffectType::DeathBurst, place, 52.0f, 0.6f);
        ui.syncWithWorld();
        ui.render();
        // How far above its place each effect is drawn, or a number no effect has.
        const auto heightOf = [&](const std::string& texture) {
            for (const auto& item : renderQueue.commands()) {
                const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
                if (sprite && sprite->texturePath == texture) return place.y - (sprite->y + sprite->h * 0.5f);
            }
            return -1000.0f;
        };
        constexpr float kShots = rts::core::viewmodel::ProjectileViewModel::kFlightHeight;
        expect(std::abs(heightOf("../../art/effects/flash.png") - kShots) < 0.01f, "a shot flashes at the bow");
        expect(std::abs(heightOf("../../art/effects/hit.png") - kShots) < 0.01f, "a hit flashes on the body");
        expect(std::abs(heightOf("../../art/effects/dust.png")) < 0.01f, "dust stays on the ground");

        // The renderer draws from first to last, so the queue has to leave in that order.
        const auto& commands = renderQueue.commands();
        const auto positions = [&](const auto& matches) {
            std::vector<std::size_t> result;
            for (std::size_t i = 0; i < commands.size(); ++i) {
                if (matches(commands[i])) result.push_back(i);
            }
            return result;
        };
        const auto shadows = positions([](const auto& item) {
            return std::holds_alternative<render::DrawShadow>(item.data);
        });
        const auto units = positions([](const auto& item) {
            const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
            return sprite && (sprite->texturePath.find("Units/") != std::string::npos ||
                              sprite->texturePath.find("orc_warrior") != std::string::npos ||
                              (sprite->texturePath.find("art/monster_") != std::string::npos &&
                               // Buildings lie under the shadows of the units on purpose.
                               sprite->texturePath.find("art/monster_buildings/") == std::string::npos));
        });
        const auto flashes = positions([](const auto& item) {
            const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
            return sprite && sprite->texturePath.starts_with("../../art/effects/");
        });
        const auto fog = positions([](const auto& item) {
            return std::holds_alternative<render::DrawFog>(item.data);
        });
        // Every unit of our own has a shadow. Borrowed pictures bring theirs with them.
        expect(shadows.size() >= 2 && units.size() >= shadows.size() && flashes.size() == 3 && fog.size() == 1,
               "the frame has shadows, units, flashes and the fog");
        expect(!shadows.empty() && !units.empty() && shadows.back() < units.front(),
               "no shadow falls on another unit");
        expect(!units.empty() && !flashes.empty() && !fog.empty() &&
               units.back() < flashes.front() && flashes.back() < fog.front(),
               "flashes are in front of the units, and the fog covers all of it");
    }

    void testAttackAlarmReachesTheScreen() {
        namespace command = rts::core::command;
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = dataPath("maps/portfolio.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        struct Frame { int alarms { 0 }; std::string notice; std::vector<render::MinimapPing> pings; };
        const auto renderFrame = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            Frame frame;
            for (const auto& item : renderQueue.commands()) {
                if (const auto* sound = std::get_if<render::PlaySound>(&item.data)) {
                    frame.alarms += sound->cue == "alarm" ? 1 : 0;
                } else if (const auto* notice = std::get_if<render::UpdateHudNotice>(&item.data)) {
                    frame.notice = notice->text;
                } else if (const auto* minimap = std::get_if<render::UpdateMinimap>(&item.data)) {
                    frame.pings = minimap->pings;
                }
            }
            return frame;
        };
        // The main building or a warrior of one side.
        const auto find = [&](const bool building, const bool own) {
            const auto lock = world.acquireReadLock();
            for (const auto& element : world.getElements()) {
                const auto candidate = std::dynamic_pointer_cast<model::IGameElement>(element);
                const auto hall = std::dynamic_pointer_cast<model::Building>(element);
                const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (candidate && (candidate->getTeamId() == world.localPlayerId()) == own &&
                    (building ? hall && hall->isMainBuilding()
                              : unit && unit->typeId() == rts::core::type::TypeId::intern("warrior"))) {
                    return candidate;
                }
            }
            return std::shared_ptr<model::IGameElement> {};
        };
        const auto hitAndTick = [&](const std::shared_ptr<model::IGameElement>& target) {
            {
                const auto lock = world.acquireWriteLock();
                target->takeDamage(5.0f, nullptr);
            }
            logic.tick(rts::core::sim::kFixedDeltaSeconds);
        };
        const auto pressSpace = [&] {
            uiRouter.dispatch(command::KeyPressedCommand(
                model::Key::Space, model::Scan::Unknown, model::KeyModifier::None, false));
        };

        const auto hall = find(true, true);
        const auto warrior = find(false, true);
        const auto enemyHall = find(true, false);
        expect(hall && warrior && enemyHall, "the map has what the test needs");
        if (!hall || !warrior || !enemyHall) return;
        const auto hallAt = hall->getPosition();
        const auto onScreen = [&](const model::Vector2D& p) {
            const auto s = camera.worldToScreen(p);
            return s.x > 0.0f && s.x < 1280.0f && s.y > 0.0f && s.y < 720.0f - 220.0f;
        };

        logic.tick(rts::core::sim::kFixedDeltaSeconds);
        renderFrame();
        hitAndTick(hall);
        auto frame = renderFrame();
        expect(onScreen(hallAt) && frame.alarms == 0 && frame.notice.empty() && frame.pings.empty(),
               "a hit that the player sees sounds no alarm");
        pressSpace();
        const model::Vector2D far { 4096.0f - 1280.0f, 0.0f };
        camera.setPosition(far);
        pressSpace();
        expect(camera.position().x == far.x && camera.position().y == far.y && !onScreen(hallAt),
               "Space does nothing without an alarm");

        for (int i = 0; i < 300; ++i) logic.tick(rts::core::sim::kFixedDeltaSeconds);
        hitAndTick(enemyHall);
        expect(renderFrame().alarms == 0, "hits on the enemy sound no alarm");
        hitAndTick(hall);
        frame = renderFrame();
        expect(frame.alarms == 1 && frame.notice == "건물이 공격받고 있습니다 (Space: 보기)",
               "a building hit out of view sounds the alarm");
        expect(frame.pings.size() == 1 && std::abs(frame.pings.front().u * 4096.0f - hallAt.x) < 1.0f &&
               std::abs(frame.pings.front().v * 4096.0f - hallAt.y) < 1.0f, "the minimap points at the building");
        expect(renderFrame().alarms == 0, "an alarm sounds once");
        hitAndTick(hall);
        expect(renderFrame().alarms == 0, "the next hit there does not sound again");

        uiRouter.dispatch(command::KeyPressedCommand(
            model::Key::Pause, model::Scan::Unknown, model::KeyModifier::None, false));
        pressSpace();
        expect(onScreen(hallAt), "Space shows the place, in a pause too");
        uiRouter.dispatch(command::KeyPressedCommand(
            model::Key::Pause, model::Scan::Unknown, model::KeyModifier::None, false));

        camera.setPosition(far);
        for (int i = 0; i < 300; ++i) logic.tick(rts::core::sim::kFixedDeltaSeconds);
        hitAndTick(warrior);
        frame = renderFrame();
        expect(frame.alarms == 1 && frame.notice == "유닛이 공격받고 있습니다 (Space: 보기)",
               "a unit hit out of view sounds the alarm");

        logicRouter.dispatch(command::SurrenderCommand());
        for (int i = 0; i < 300; ++i) logic.tick(rts::core::sim::kFixedDeltaSeconds);
        hitAndTick(hall);
        expect(renderFrame().alarms == 0, "there is no alarm after the match");
        logicRouter.dispatch(command::RestartCommand());
        renderFrame();
        pressSpace();
        expect(world.currentTick() == 0 && camera.position().x == far.x, "a new match has no place to look at");
    }

    // F1 and the button take turns among the idle workers, F2 asks for the army.
    // Selected buildings show where they send what they train, on the map and on the minimap.
    void testRallyFlags() {
        namespace command = rts::core::command;
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = dataPath("maps/portfolio.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        logic.tick(rts::core::sim::kFixedDeltaSeconds);

        std::shared_ptr<model::Building> hall, enemyHall;
        model::Vector2D worldSize {};
        {
            const auto lock = world.acquireReadLock();
            for (const auto& element : world.getElements()) {
                const auto building = std::dynamic_pointer_cast<model::Building>(element);
                if (building && building->isMainBuilding()) {
                    (building->getTeamId() == world.localPlayerId() ? hall : enemyHall) = building;
                }
            }
            const float tile = world.gridTransform().tileSize;
            worldSize = { tile * static_cast<float>(world.gridWidth()), tile * static_cast<float>(world.gridHeight()) };
        }
        struct Shown {
            std::vector<render::DrawDashedLine> lines;
            std::vector<render::DrawFlag> flags;
            std::vector<render::MinimapFlag> onMinimap;
            bool isEmpty() const { return lines.empty() && flags.empty() && onMinimap.empty(); }
        };
        const auto shown = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            Shown result;
            for (const auto& item : renderQueue.commands()) {
                if (const auto* line = std::get_if<render::DrawDashedLine>(&item.data)) result.lines.push_back(*line);
                if (const auto* flag = std::get_if<render::DrawFlag>(&item.data)) result.flags.push_back(*flag);
                if (const auto* map = std::get_if<render::UpdateMinimap>(&item.data)) result.onMinimap = map->flags;
            }
            return result;
        };
        const auto select = [&](const model::Building& building) {
            const auto id = building.entityId();
            logicRouter.dispatch(command::SelectEntityCommand(id.index, id.generation));
        };

        select(*hall);
        expect(shown().isEmpty(), "a town hall without a rally point shows no flag");
        const model::Vector2D rally { hall->getPosition().x + 300.0f, hall->getPosition().y + 200.0f };
        logicRouter.dispatch(command::AttackCommand(rally));
        const auto now = shown();
        expect(now.lines.size() == 1 && now.lines[0].from.distanceTo(hall->getPosition()) < 1.0f &&
               now.lines[0].to.distanceTo(rally) < 1.0f, "a line runs from the town hall to its rally point");
        expect(now.flags.size() == 1 && now.flags[0].foot.distanceTo(rally) < 1.0f, "a flag stands on the rally point");
        expect(now.onMinimap.size() == 1 && std::abs(now.onMinimap[0].u - rally.x / worldSize.x) < 0.001f &&
               std::abs(now.onMinimap[0].v - rally.y / worldSize.y) < 0.001f, "and on the minimap");

        {
            const auto lock = world.acquireWriteLock();
            enemyHall->setRally({ .point = rally });
        }
        select(*enemyHall);
        expect(enemyHall->state().selected && shown().isEmpty(), "the rally points of others stay secret");
        select(*hall);
        expect(shown().flags.size() == 1, "the flag is back with the selection");
        {
            const auto lock = world.acquireWriteLock();
            hall->takeDamage(99999.0f, nullptr);
        }
        expect(shown().isEmpty(), "a destroyed building has no flag");
    }

    void testQuickSelection() {
        namespace command = rts::core::command;
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        using model::Key;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = dataPath("maps/portfolio.json");  // four workers and an army of nine
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);

        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        // How many idle workers the button shows. 0: there is no button.
        const auto shownIdle = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            int count = 0;
            for (const auto& item : renderQueue.commands()) {
                if (const auto* idle = std::get_if<render::UpdateIdleWorkers>(&item.data)) count = idle->count;
            }
            return count;
        };
        const auto press = [&](const Key key, const bool repeated = false) {
            uiRouter.dispatch(command::KeyPressedCommand(key, model::Scan::Unknown, model::KeyModifier::None, repeated));
        };
        const auto deliver = [&] {
            int count = 0;
            command::LogicCommandPtr sent;
            while (logicBus.tryPop(sent)) {
                logicRouter.dispatch(*sent);
                ++count;
            }
            return count;
        };
        const auto units = [&](const auto& filter) {
            const auto lock = world.acquireReadLock();
            std::vector<std::shared_ptr<model::Unit>> result;
            for (const auto& element : world.getElements()) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (unit && unit->getTeamId() == world.localPlayerId() && filter(*unit)) result.push_back(std::move(unit));
            }
            return result;
        };
        const auto selected = [&] { return units([](const auto& unit) { return unit.state().selected; }); };
        const auto onScreen = [&](const model::Vector2D& p) {
            const auto s = camera.worldToScreen(p);
            return s.x > 0.0f && s.x < 1280.0f && s.y > 0.0f && s.y < 720.0f - 220.0f;
        };
        // The one unit that is selected after the key or the button, or null.
        const auto pick = [&](const bool button) {
            if (button) uiRouter.dispatch(command::SelectIdleWorkerCommand());
            else press(Key::F1);
            const int sent = deliver();
            const auto now = selected();
            return sent == 1 && now.size() == 1 ? now.front() : nullptr;
        };

        logic.tick(rts::core::sim::kFixedDeltaSeconds);
        expect(shownIdle() == 4, "the button shows the four workers without work");

        const model::Vector2D far { 4096.0f - 1280.0f, 0.0f };
        camera.setPosition(far);
        const auto first = pick(false);
        expect(first && first->canGather() && onScreen(first->getPosition()), "F1 selects an idle worker and shows it");
        const auto cameraAt = camera.position();
        const auto second = pick(true);
        const auto third = pick(false);
        const auto fourth = pick(true);
        if (!first || !second || !third || !fourth) {
            expect(false, "F1 and the button select one worker each time");
            return;
        }
        expect(first != second && first != third && first != fourth && second != third && second != fourth &&
               third != fourth, "F1 and the button take turns among all of them");
        expect(camera.position().x == cameraAt.x && camera.position().y == cameraAt.y,
               "the camera stays while the workers are in view");
        expect(pick(false) == first, "after the last one it is the first one's turn again");
        press(Key::F1, true);
        press(Key::F2, true);
        expect(deliver() == 0, "holding the keys does nothing more");

        // The first and the second get work: the first is the last choice, so the turn goes on after it.
        logicRouter.dispatch(command::MoveCommand({ 900.0f, 3000.0f }));
        logicRouter.dispatch(command::SelectEntityCommand(second->entityId().index, second->entityId().generation));
        logicRouter.dispatch(command::MoveCommand({ 960.0f, 3000.0f }));
        logic.tick(rts::core::sim::kFixedDeltaSeconds);
        expect(shownIdle() == 2 && pick(false) == third && pick(false) == fourth && pick(false) == third,
               "workers with an order are left out");

        press(Key::F2);
        expect(deliver() == 1, "F2 asks for the army");
        const auto army = selected();
        expect(army.size() == 9 && std::ranges::none_of(army, [](const auto& unit) { return unit->canGather(); }),
               "F2 selects the army without the workers");

        press(Key::Pause);
        press(Key::F1);
        press(Key::F2);
        uiRouter.dispatch(command::SelectIdleWorkerCommand());
        command::LogicCommandPtr sent;
        int selections = 0;  // the pause itself tells the simulation something too
        while (logicBus.tryPop(sent)) {
            selections += dynamic_cast<const command::SelectEntityCommand*>(sent.get()) ||
                          dynamic_cast<const command::SelectArmyCommand*>(sent.get()) ? 1 : 0;
        }
        expect(selections == 0, "nothing is selected in a pause");
        press(Key::Pause);
        logicBus.clear();

        for (const auto& worker : { third, fourth }) {
            logicRouter.dispatch(command::SelectEntityCommand(worker->entityId().index, worker->entityId().generation));
            logicRouter.dispatch(command::MoveCommand({ 900.0f, 3100.0f }));
        }
        logic.tick(rts::core::sim::kFixedDeltaSeconds);
        press(Key::F1);
        expect(shownIdle() == 0 && deliver() == 0, "there is no button while everybody works");

        logicRouter.dispatch(command::SurrenderCommand());
        logicRouter.dispatch(command::RestartCommand());
        expect(shownIdle() == 4, "a new match shows its idle workers");
        logicRouter.dispatch(command::SurrenderCommand());
        press(Key::F1);
        uiRouter.dispatch(command::SelectIdleWorkerCommand());
        expect(shownIdle() == 0 && deliver() == 0, "there is no button after the match");
    }

    // The camera scrolls by where the cursor is now. Once on the console the game did not hear of
    // it any more: a cursor that came from the left border went on scrolling, and the lower
    // border, all of it under the console, never did.
    void testBorderScrollsUnderTheHudToo() {
        namespace command = rts::core::command;
        using rts::core::model::Vector2D;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = dataPath("maps/portfolio.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        command::UICommandRouter uiRouter;
        rts::core::render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
        }
        // How far the camera moves in some frames with the cursor there.
        const auto scrolled = [&](const Vector2D& cursor, const bool overHud) {
            uiRouter.dispatch(command::MouseMoveCommand(cursor, overHud));
            ui.update();
            camera.setPosition({ 1000.0f, 1000.0f });
            for (int i = 0; i < 3; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                ui.update();
            }
            return Vector2D { camera.position().x - 1000.0f, camera.position().y - 1000.0f };
        };
        const auto left = scrolled({ 5.0f, 300.0f }, false);
        expect(left.x < 0.0f && left.y == 0.0f, "the left border scrolls the camera");
        const auto still = scrolled({ 200.0f, 600.0f }, true);
        expect(still.x == 0.0f && still.y == 0.0f, "it stops when the cursor goes on to the console");
        const auto down = scrolled({ 640.0f, 719.0f }, true);
        expect(down.x == 0.0f && down.y > 0.0f, "the lower border scrolls the camera");
    }

    // All scenes draw through one queue, so the lobby has to take away what the match left there:
    // its menu stayed on the screen after "leave to the lobby".
    void testLobbyShowsNothingOfTheMatch() {
        namespace render = rts::core::render;
        rts::core::command::LogicCommandBus logicBus;
        rts::core::command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1920.0f, 1080.0f });
        rts::core::manager::LobbyUIManager lobby(uiRouter, logicBus, renderQueue, camera);
        renderQueue.emplace(render::RenderLayer::UI, 0, render::UpdateGameMenu {});

        lobby.render();
        const auto count = renderQueue.commands().size();
        const bool menuLeft = std::ranges::any_of(renderQueue.commands(), [](const auto& item) {
            return std::holds_alternative<render::UpdateGameMenu>(item.data);
        });
        lobby.render();
        expect(count > 0 && !menuLeft && renderQueue.commands().size() == count,
               "the lobby draws itself and nothing that was there before");
    }
}

int main() {
    testDataRegistry();
    testMapLoading();
    testTechTree();
    testReplayLog();
    testTypeId();
    testRegistryTypeIds();
    testReplayCommandTypeIds();
    testModelTypeIds();
    testUnitFromJsonWithoutEnum();
    testFixedMath();
    testPortfolioGameTicks();
    testCameraBoundsFollowPortfolioMap();
    testBlockedTilesReachTheRenderer();
    rts::test::loadOldRaces();
    testRefusalsReachTheScreen();
    testMenuAndPause();
    testAttackAlertsCountPlacesAndTime();
    testFlashesAreAsHighAsTheShots();
    testAttackAlarmReachesTheScreen();
    testQuickSelection();
    testRallyFlags();
    testBorderScrollsUnderTheHudToo();
    testLobbyShowsNothingOfTheMatch();

    if (g_failures != 0) {
        std::cerr << "[rts_headless_smoke] " << g_failures << " check(s) failed\n";
        return 1;
    }

    std::cout << "[rts_headless_smoke] all checks passed\n";
    return 0;
}
