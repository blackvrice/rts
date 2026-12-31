// Headless gameplay scenario tests (roadmap M0-E4-02). Each test loads a small
// map from tests/data/maps, issues the same LogicCommands the UI would send, and
// checks the simulation outcome. No SFML/window is involved.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "core/command/LogicCommand.hpp"
#include "core/data/CombatTypes.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/path/GridLine.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/replay/ReplayLog.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::test::SimHarness;
    using rts::core::model::BuildingType;
    using rts::core::model::ResourceNode;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_sim_scenarios] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::string testMap(const char* name) {
        return (std::filesystem::path(RTS_TEST_DATA_DIR) / "maps" / name).string();
    }

    // Per-run temp folder for save/replay files, so tests never touch data/saves.
    std::string tempSaveDir(const char* name) {
        const auto dir = std::filesystem::temp_directory_path() /
            ("rts_sim_scenarios_" + std::string(name));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        return dir.string();
    }

    // Game data with one file changed on top, for as long as this lives. Entries may be partial.
    class ChangedData {
    public:
        ChangedData(const char* file, const char* content) : m_dir(tempSaveDir("data")), m_before(registry()) {
            std::ofstream(std::filesystem::path(m_dir) / file) << content;
            registry().loadFromDirectory(m_dir);
        }
        ~ChangedData() {
            registry() = m_before;
            std::error_code ec;
            std::filesystem::remove_all(m_dir, ec);
        }
        ChangedData(const ChangedData&) = delete;
        ChangedData& operator=(const ChangedData&) = delete;

    private:
        static rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
        std::string m_dir;
        rts::core::data::DataRegistry m_before;
    };

    // Design doc 14, bug E: buildings ignored the hit points and the name in buildings.json.
    void testBuildingsUseTheirData() {
        const ChangedData changed(
            "buildings.json",
            R"({ "buildings": [ { "id": "barracks", "displayName": "War Camp", "maxHp": 950 } ] })");
        SimHarness sim(testMap("sim_rally.json"));
        const auto lock = sim.world().acquireReadLock();
        const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks).front();
        expect(barracks->getMaxHp() == 950.0f && barracks->getHp() == 950.0f,
               "a building has the hit points its data says (" +
               std::to_string(barracks->getMaxHp()) + ")");
        expect(barracks->displayName() == "War Camp", "a building has the name its data says");
    }

    // A worker ordered onto gold completes trips and the gold lands in the
    // player's bank while the mine depletes by the same amount.
    void testGatherDeliversGold() {
        SimHarness sim(testMap("sim_economy.json"));
        int startGold = 0;
        int startMine = 0;
        rts::core::ecs::EntityId workerId {};
        rts::core::model::Vector2D goldPos {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            const auto gold = sim.resources(ResourceNode::ResourceType::Gold);
            expect(workers.size() == 1 && gold.size() == 1, "economy map has 1 worker and 1 gold mine");
            if (workers.empty() || gold.empty()) return;
            startGold = sim.economy(TeamId::Player).gold;
            startMine = gold.front()->remaining();
            workerId = workers.front()->entityId();
            goldPos = gold.front()->getPosition();
        }
        // Commands are sent outside the lock: handlers take the write lock.
        sim.select(workerId);
        sim.send(command::GatherCommand(goldPos));

        // Generous window: travel + 1.5s gather per 10-gold trip.
        const bool delivered = sim.tickUntil([&] {
            return sim.economy(TeamId::Player).gold >= startGold + 30;
        }, SimHarness::secondsToTicks(45.0f));

        const auto lock = sim.world().acquireReadLock();
        const int gained = sim.economy(TeamId::Player).gold - startGold;
        const auto gold = sim.resources(ResourceNode::ResourceType::Gold);
        expect(delivered, "worker delivers at least 30 gold within 45s (gained " + std::to_string(gained) + ")");
        if (!gold.empty()) {
            const int mined = startMine - gold.front()->remaining();
            // The worker may be carrying one undelivered trip when we stop.
            expect(mined >= gained && mined <= gained + 10,
                   "gold mine depletes by the delivered amount (mined " + std::to_string(mined) +
                   ", delivered " + std::to_string(gained) + ")");
        }
    }

    // Training a worker charges its cost up front and spawns it after the
    // build time; supply usage follows.
    void testTrainWorker() {
        SimHarness sim(testMap("sim_economy.json"));
        int startGold = 0;
        rts::core::ecs::EntityId hallId {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto halls = sim.buildings(TeamId::Player, BuildingType::TownHall);
            expect(halls.size() == 1, "economy map has the player town hall");
            if (halls.empty()) return;
            startGold = sim.economy(TeamId::Player).gold;
            hallId = halls.front()->entityId();
        }
        sim.select(hallId);
        sim.send(command::TrainUnitCommand(-1, rts::test::unitId("worker")));

        {
            const auto lock = sim.world().acquireReadLock();
            const auto cost = rts::core::data::unitStaticDataFor(rts::UnitType::Worker).cost();
            expect(sim.economy(TeamId::Player).gold == startGold - cost.gold,
                   "training a worker charges its gold cost immediately");
        }

        const float buildSeconds =
            rts::core::data::unitStaticDataFor(rts::UnitType::Worker).buildTimeSeconds;
        const bool spawned = sim.tickUntil([&] {
            return sim.units(TeamId::Player, rts::UnitType::Worker).size() == 2;
        }, SimHarness::secondsToTicks(buildSeconds + 3.0f));
        expect(spawned, "trained worker spawns within build time + 3s");

        const auto lock = sim.world().acquireReadLock();
        expect(sim.economy(TeamId::Player).foodUsed == 2,
               "supply usage counts both workers (foodUsed " +
               std::to_string(sim.economy(TeamId::Player).foodUsed) + ")");
    }

    // A worker places a barracks: cost is paid, the site appears incomplete,
    // and the worker finishes it.
    void testBuildBarracks() {
        SimHarness sim(testMap("sim_economy.json"));
        int startGold = 0;
        rts::core::ecs::EntityId workerId {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            if (workers.empty()) {
                expect(false, "economy map has a worker");
                return;
            }
            startGold = sim.economy(TeamId::Player).gold;
            workerId = workers.front()->entityId();
        }
        sim.select(workerId);
        sim.send(command::BuildCommand(rts::test::buildingId("barracks"), { 640.0f, 640.0f }));

        // Construction starts once the worker reaches the site.
        const bool placed = sim.tickUntil([&] {
            return !sim.buildings(TeamId::Player, BuildingType::Barracks).empty();
        }, SimHarness::secondsToTicks(15.0f));
        expect(placed, "barracks construction site appears");
        if (!placed) return;

        {
            const auto lock = sim.world().acquireReadLock();
            const auto cost = rts::core::data::buildingStaticDataFor(BuildingType::Barracks).cost();
            expect(sim.economy(TeamId::Player).gold == startGold - cost.gold,
                   "barracks gold cost is paid");
            const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks);
            expect(!barracks.empty() && !barracks.front()->isComplete(),
                   "new barracks starts incomplete");
        }

        const float buildSeconds =
            rts::core::data::buildingStaticDataFor(BuildingType::Barracks).buildTimeSeconds;
        const bool completed = sim.tickUntil([&] {
            const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks);
            return !barracks.empty() && barracks.front()->isComplete();
        }, SimHarness::secondsToTicks(buildSeconds + 10.0f));
        expect(completed, "worker completes the barracks");
    }

    // Design doc 14, bug AE: a build order that was refused still took the worker's other orders away.
    void testRefusedBuildLeavesTheWorkerAlone() {
        SimHarness sim(testMap("sim_economy.json"));
        rts::core::ecs::EntityId workerId {};
        rts::core::model::Vector2D hall {};
        {
            const auto lock = sim.world().acquireReadLock();
            workerId = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
            hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front()->getPosition();
        }
        const rts::core::model::Vector2D goal { 700.0f, 800.0f };
        sim.select(workerId);
        sim.send(command::MoveCommand({ 520.0f, 680.0f }));
        sim.send(command::MoveCommand(goal, true));
        sim.send(command::BuildCommand(rts::test::buildingId("barracks"), hall));
        sim.tick(SimHarness::secondsToTicks(12.0f));
        const auto lock = sim.world().acquireReadLock();
        const auto worker = sim.units(TeamId::Player, rts::UnitType::Worker).front();
        expect(sim.buildings(TeamId::Player, BuildingType::Barracks).empty(), "no barracks on top of the town hall");
        expect(worker->getPosition().distanceTo(goal) < 8.0f,
               "a worker carries on when a build order is refused (" +
               std::to_string(worker->getPosition().distanceTo(goal)) + "px from its goal)");
    }

    // Design doc 14, bug AD: the training hotkey worked on a building that was not finished.
    void testUnfinishedBuildingsDoNotTrain() {
        SimHarness sim(testMap("sim_economy.json"));
        rts::core::ecs::EntityId workerId {};
        {
            const auto lock = sim.world().acquireReadLock();
            workerId = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
        }
        sim.select(workerId);
        sim.send(command::BuildCommand(rts::test::buildingId("barracks"), { 640.0f, 640.0f }));
        rts::core::ecs::EntityId barracksId {};
        int gold = 0;
        {
            const auto lock = sim.world().acquireReadLock();
            barracksId = sim.buildings(TeamId::Player, BuildingType::Barracks).front()->entityId();
            gold = sim.economy(TeamId::Player).gold;
        }
        sim.select(barracksId);
        sim.send(command::TrainUnitCommand(-1));
        const auto lock = sim.world().acquireReadLock();
        expect(sim.buildings(TeamId::Player, BuildingType::Barracks).front()->trainQueueSize() == 0 &&
               sim.economy(TeamId::Player).gold == gold,
               "a building under construction takes no training orders, and no gold");
    }

    // Four idle workers stand 50 px apart, as at the start of the portfolio map. The one sent to
    // build was pushed back by the others as far as it walked, and the site stayed empty for good.
    void testIdleWorkersLetABuilderOut() {
        SimHarness sim(testMap("sim_economy.json"));
        std::shared_ptr<rts::core::model::Unit> builder;
        const rts::core::model::Vector2D corner { 700.0f, 1100.0f };
        {
            const auto lock = sim.world().acquireWriteLock();
            for (const auto& offset : { rts::core::model::Vector2D { 0.0f, 0.0f }, { 50.0f, 0.0f }, { 0.0f, 60.0f }, { 50.0f, 60.0f } }) {
                auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                worker->setPosition(corner + offset);
                worker->setTeamId(TeamId::Player);
                sim.world().addElement(worker);
                if (!builder) builder = worker;
            }
            auto resources = sim.economy(TeamId::Player);
            resources.gold = resources.mana = 1000;
            sim.world().setPlayerResources(TeamId::Player, resources);
        }
        sim.tick(SimHarness::secondsToTicks(2.0f));  // until they stand still
        sim.select(builder->entityId());
        const rts::core::model::Vector2D site { 1300.0f, 1200.0f };  // straight through the other three
        sim.send(command::BuildCommand(rts::test::buildingId("barracks"), site));
        const bool started = sim.tickUntil([&] {
            const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks);
            return !barracks.empty() && barracks.back()->getHp() > barracks.back()->getMaxHp() * 0.12f;
        }, SimHarness::secondsToTicks(12.0f));
        expect(started, "a worker between idle ones gets out and builds (it is at " +
               std::to_string(builder->getPosition().x) + ", " + std::to_string(builder->getPosition().y) + ")");
    }

    // docs/15 chapter 5: every house gives 16, but nobody has more than 160.
    void testHousesRaiseTheSupplyUpToTheLimit() {
        SimHarness sim(testMap("sim_economy.json"));
        const auto capacityWith = [&sim](const int more) {
            {
                const auto lock = sim.world().acquireWriteLock();
                for (int i = 0; i < more; ++i) {
                    sim.world().addElement(std::make_shared<rts::core::model::Building>(
                        rts::test::buildingId("house"),
                        rts::core::model::Vector2D { 200.0f + 80.0f * static_cast<float>(i), 1700.0f }, TeamId::Player));
                }
            }
            sim.tick();
            return sim.economy(TeamId::Player).foodCapacity;
        };
        const int before = capacityWith(0);
        expect(before == 20, "a town hall gives 20 (" + std::to_string(before) + ")");
        expect(capacityWith(1) == 36, "a house gives 16 more");
        const int full = capacityWith(9);
        expect(full == rts::core::model::kMaxFoodCapacity, "ten houses do not go past the limit (" +
               std::to_string(full) + ")");
    }

    // Design doc 14, bug AF: with more units than the cap, nothing could be built, not even
    // the town hall that raises the cap again.
    void testBuildingsNeedNoSupply() {
        SimHarness sim(testMap("sim_economy.json"));
        rts::core::ecs::EntityId workerId {};
        rts::core::ecs::EntityId hallId {};
        {
            const auto lock = sim.world().acquireWriteLock();
            workerId = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
            hallId = sim.buildings(TeamId::Player, BuildingType::TownHall).front()->entityId();
            auto resources = sim.economy(TeamId::Player);
            resources.foodUsed = 30;
            resources.foodCapacity = 20;
            sim.world().setPlayerResources(TeamId::Player, resources);
        }
        sim.select(hallId);
        sim.send(command::TrainUnitCommand(-1));
        sim.select(workerId);
        sim.send(command::BuildCommand(rts::test::buildingId("town_hall"), { 640.0f, 640.0f }));
        const auto lock = sim.world().acquireReadLock();
        const auto halls = sim.buildings(TeamId::Player, BuildingType::TownHall);
        expect(halls.size() == 2, "a player over the supply cap can build a town hall");
        expect(halls.front()->trainQueueSize() == 0, "a player over the supply cap cannot train");
    }

    // Water all around a free square, so that nobody can walk to `center`.
    void digMoat(SimHarness& sim, const rts::core::model::Vector2D& center) {
        const auto lock = sim.world().acquireWriteLock();
        const auto cell = sim.world().gridTransform().worldToGrid(center);
        constexpr int kRadius = 5;
        std::vector<rts::core::path::GridPos> water;
        for (int dy = -kRadius; dy <= kRadius; ++dy) {
            for (int dx = -kRadius; dx <= kRadius; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) == kRadius) {
                    water.push_back({ cell.x + dx, cell.y + dy });
                }
            }
        }
        sim.world().blockTiles(water);
    }

    // Design doc 14, section 8.1: every refused order says why, and only refused ones do.
    using rts::core::world::RefusalReason;

    class RefusalScene {
    public:
        RefusalScene() : sim(testMap("sim_economy.json")) {
            const auto lock = sim.world().acquireReadLock();
            worker = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
            hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front()->entityId();
        }

        void setResources(const int gold, const int mana, const int foodUsed = 1, const int foodCapacity = 20) {
            const auto lock = sim.world().acquireWriteLock();
            auto resources = sim.economy(TeamId::Player);
            resources.gold = gold;
            resources.mana = mana;
            resources.foodUsed = foodUsed;
            resources.foodCapacity = foodCapacity;
            sim.world().setPlayerResources(TeamId::Player, resources);
        }

        // Gives one order and expects this refusal, or None for an accepted order.
        void expectRefusal(const std::string& what, const rts::core::ecs::EntityId selected,
                           const command::LogicCommand& order, const RefusalReason reason,
                           const std::string& text = {}) {
            sim.select(selected);
            const auto before = snapshot();
            sim.send(order);
            const auto lock = sim.world().acquireReadLock();
            const auto& events = rts::core::world::refusalEvents(sim.world());
            const std::size_t expected = before.refusals + (reason == RefusalReason::None ? 0 : 1);
            expect(events.size() == expected, what + ": " + std::to_string(events.size() - before.refusals) +
                   " refusals for one order");
            if (reason == RefusalReason::None || events.size() != expected) return;
            const auto& event = events.back();
            expect(event.refusal.reason == reason && event.playerId == TeamId::Player, what + ": wrong reason");
            const auto shown = rts::core::manager::refusalText(event.refusal);
            expect(shown == text, what + ": says \"" + shown + "\"");
            const auto& now = sim.economy(TeamId::Player);
            expect(now.gold == before.gold && now.mana == before.mana &&
                   sim.all<rts::core::model::Building>().size() == before.buildings,
                   what + ": a refused order costs and builds nothing");
        }

        SimHarness sim;
        rts::core::ecs::EntityId worker {};
        rts::core::ecs::EntityId hall {};

    private:
        struct Snapshot { std::size_t refusals; std::size_t buildings; int gold; int mana; };
        Snapshot snapshot() {
            const auto lock = sim.world().acquireReadLock();
            const auto& resources = sim.economy(TeamId::Player);
            return { rts::core::world::refusalEvents(sim.world()).size(),
                     sim.all<rts::core::model::Building>().size(), resources.gold, resources.mana };
        }
    };

    const auto kBarracks = rts::test::buildingId("barracks");
    const rts::core::model::Vector2D kFreeSite { 640.0f, 640.0f };

    void testRefusalsForCost() {
        const ChangedData changed(
            "buildings.json",
            R"({ "buildings": [ { "id": "barracks", "goldCost": 150, "manaCost": 80 } ] })");
        RefusalScene scene;
        const command::BuildCommand build(kBarracks, kFreeSite);
        scene.setResources(120, 300);
        scene.expectRefusal("gold", scene.worker, build, RefusalReason::NotEnoughResources, "금이 30 부족합니다");
        scene.setResources(150, 60);
        scene.expectRefusal("mana", scene.worker, build, RefusalReason::NotEnoughResources, "마정석이 20 부족합니다");
        scene.setResources(0, 0);
        scene.expectRefusal("both", scene.worker, build, RefusalReason::NotEnoughResources,
                            "금이 150, 마정석이 80 부족합니다");
        scene.setResources(49, 0);
        scene.expectRefusal("training", scene.hall, command::TrainUnitCommand(-1),
                            RefusalReason::NotEnoughResources, "금이 1 부족합니다");
        scene.setResources(150, 80);
        scene.expectRefusal("just enough", scene.worker, build, RefusalReason::None);
    }

    void testRefusalsForTraining() {
        RefusalScene scene;
        const command::TrainUnitCommand train(-1);
        scene.setResources(5000, 5000, 20);
        scene.expectRefusal("supply", scene.hall, train, RefusalReason::SupplyFull,
                            "인구가 가득 찼습니다. 집을 더 지어야 합니다");
        scene.setResources(5000, 5000, 160, 160);
        scene.expectRefusal("supply at its limit", scene.hall, train, RefusalReason::SupplyCapped,
                            "인구가 상한에 닿았습니다");
        scene.expectRefusal("a unit of the barracks in the town hall", scene.hall,
                            command::TrainUnitCommand(-1, rts::test::unitId("warrior")),
                            RefusalReason::NotTrainedHere, "이 건물에서는 훈련할 수 없습니다");
        scene.setResources(5000, 5000);
        for (int i = 0; i < rts::core::model::Building::kMaxTrainQueue; ++i) {
            scene.expectRefusal("room in the queue", scene.hall, train, RefusalReason::None);
        }
        scene.expectRefusal("full queue", scene.hall, train, RefusalReason::QueueFull,
                            "생산 대기열이 가득 찼습니다");
        scene.expectRefusal("a new barracks", scene.worker, command::BuildCommand(kBarracks, kFreeSite),
                            RefusalReason::None);
        rts::core::ecs::EntityId barracks {};
        {
            const auto lock = scene.sim.world().acquireReadLock();
            barracks = scene.sim.buildings(TeamId::Player, BuildingType::Barracks).front()->entityId();
        }
        scene.expectRefusal("under construction", barracks, train, RefusalReason::UnderConstruction,
                            "아직 짓고 있는 건물입니다");
    }

    void testRefusalsForWorkers() {
        {
            RefusalScene scene;
            rts::core::model::Vector2D hall {};
            rts::core::model::Vector2D gold {};
            {
                const auto lock = scene.sim.world().acquireReadLock();
                hall = scene.sim.buildings(TeamId::Player, BuildingType::TownHall).front()->getPosition();
                gold = scene.sim.resources(ResourceNode::ResourceType::Gold).front()->getPosition();
            }
            scene.expectRefusal("blocked site", scene.worker, command::BuildCommand(kBarracks, hall),
                                RefusalReason::BlockedSite, "여기에는 지을 수 없습니다");
            scene.expectRefusal("no resource there", scene.worker, command::GatherCommand(rts::core::model::Vector2D { 1000.0f, 1000.0f }),
                                RefusalReason::NothingToGather, "여기에는 채집할 자원이 없습니다");
            scene.expectRefusal("gold there", scene.worker, command::GatherCommand(gold), RefusalReason::None);
        }
        {
            RefusalScene scene;
            digMoat(scene.sim, kFreeSite);
            scene.expectRefusal("a site behind water", scene.worker, command::BuildCommand(kBarracks, kFreeSite),
                                RefusalReason::SiteOutOfReach, "일꾼이 갈 수 없는 곳입니다");
        }
        // A town hall that needs a barracks first: the player has none.
        const ChangedData changed(
            "buildings.json",
            R"({ "buildings": [ { "id": "town_hall", "requirements": [ "barracks" ] } ] })");
        RefusalScene scene;
        scene.expectRefusal("no barracks yet", scene.worker,
                            command::BuildCommand(rts::test::buildingId("town_hall"), kFreeSite),
                            RefusalReason::MissingBuilding, "병영부터 지어야 합니다");
    }

    // The UI skips the sounds and refusals it has seen by their serial. A load began the serials
    // again at 1, so the game fell silent until they had caught up.
    void testFeedbackSerialsKeepRisingAfterALoad() {
        rts::core::app::MatchConfig config;
        config.mapPath = testMap("sim_economy.json");
        config.recordReplay = false;
        config.saveDirectory = tempSaveDir("serials");
        SimHarness sim(config);
        const auto lastSerial = [&] {
            const auto lock = sim.world().acquireReadLock();
            const auto& events = rts::core::world::feedbackEvents(sim.world());
            return events.empty() ? 0 : events.back().serial;
        };
        const command::SelectCommand select({ 0.0f, 0.0f }, { 100.0f, 100.0f });
        for (int i = 0; i < 5; ++i) sim.send(select);
        const auto before = lastSerial();
        sim.send(command::SaveGameCommand());
        sim.send(command::LoadGameCommand());
        sim.send(select);
        expect(before != 0 && lastSerial() > before, "sounds after a load are newer than those before it");
        std::error_code ec;
        std::filesystem::remove_all(config.saveDirectory, ec);
    }

    // Files the game writes for the player go to a folder of the test while this exists.
    class OwnAppData {
    public:
        explicit OwnAppData(const char* name) : m_dir(tempSaveDir(name)) {
            if (const char* before = std::getenv("LOCALAPPDATA")) m_before = before;
            _putenv_s("LOCALAPPDATA", m_dir.c_str());
        }
        ~OwnAppData() {
            _putenv_s("LOCALAPPDATA", m_before.c_str());
            std::error_code ec;
            std::filesystem::remove_all(m_dir, ec);
        }
        OwnAppData(const OwnAppData&) = delete;
        OwnAppData& operator=(const OwnAppData&) = delete;

        std::vector<std::filesystem::path> replays() const {
            std::vector<std::filesystem::path> files;
            std::error_code ec;
            for (const auto& entry :
                 std::filesystem::directory_iterator(std::filesystem::path(m_dir) / "RTS" / "replays", ec)) {
                files.push_back(entry.path());
            }
            return files;
        }

    private:
        std::string m_dir;
        std::string m_before;
    };

    rts::core::app::MatchConfig combatConfig(const std::string& saveDir);
    void startCombat(SimHarness& sim);

    // A pause stops the match between two ticks. Orders do not count meanwhile, and afterwards the
    // match goes on as if there had been none.
    void testPauseHoldsTheMatch() {
        const auto saveDir = tempSaveDir("pause");
        SimHarness reference(combatConfig(saveDir));
        startCombat(reference);
        reference.tick(300);

        SimHarness sim(combatConfig(saveDir));
        startCombat(sim);
        sim.tick(100);
        const auto before = sim.worldHash();
        sim.send(command::PauseGameCommand());
        sim.tick(50);
        sim.send(command::MoveCommand({ 100.0f, 100.0f }));
        sim.send(command::SelectCommand({ 0.0f, 0.0f }, { 10.0f, 10.0f }));
        sim.send(command::StopCommand(-1));
        sim.send(command::SurrenderCommand());
        sim.tick(50);
        expect(sim.worldHash() == before && sim.world().currentTick() == 100, "a paused match stands still");
        sim.send(command::ResumeGameCommand());
        sim.tick(200);
        expect(sim.worldHash() == reference.worldHash(), "a pause leaves no trace in the match");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Giving up is a defeat at once. It is an order like others to a replay, which ends the same way.
    void testSurrenderIsADefeatAndReplays() {
        using rts::core::world::GameResult;
        const OwnAppData appData("surrender_appdata");
        const auto saveDir = tempSaveDir("surrender");
        SimHarness sim(combatConfig(saveDir));
        sim.send(command::ToggleRecordCommand());
        startCombat(sim);
        sim.tick(100);
        sim.send(command::SurrenderCommand());
        expect(sim.world().gameResult() == GameResult::Defeat, "a surrender is a defeat");
        sim.tick();
        const auto lastHash = sim.worldHash();
        sim.tick(10);
        const auto saved = appData.replays();
        expect(saved.size() == 1, "a match given up saves its replay once");
        if (saved.empty()) return;

        rts::core::replay::ReplayLog replay;
        expect(replay.load(saved.front().string()) && replay.result() == "defeat" && replay.lastTick() == 101,
               "the replay ends with the tick after the surrender");
        std::error_code ec;
        std::filesystem::copy_file(saved.front(), std::filesystem::path(saveDir) / "replay.json",
                                   std::filesystem::copy_options::overwrite_existing, ec);
        sim.send(command::PlayReplayCommand());
        sim.tick(100);
        expect(sim.world().gameResult() == GameResult::InProgress, "the replay is not over before the surrender");
        sim.tick(20);
        expect(sim.world().gameResult() == GameResult::Defeat && sim.world().currentTick() == 101 &&
               sim.worldHash() == lastHash, "the replay ends in the same defeat");
        std::filesystem::remove_all(saveDir, ec);
    }

    // A replay plays a map from its first tick, so a match that went on from a save has none. The
    // recording used to go on over the load and was saved with orders from two different pasts.
    void testNoReplayOfALoadedMatch() {
        const OwnAppData appData("loaded_appdata");
        const auto saveDir = tempSaveDir("loaded");
        SimHarness sim(combatConfig(saveDir));
        sim.send(command::ToggleRecordCommand());
        startCombat(sim);
        sim.tick(60);
        sim.send(command::LoadGameCommand());  // there is nothing to load yet: still recording
        sim.send(command::SaveGameCommand());
        sim.tick(60);
        sim.send(command::LoadGameCommand());
        sim.send(command::SurrenderCommand());
        sim.tick(2);
        expect(appData.replays().empty(), "a match that went on from a save leaves no replay");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Every hit on a unit or building is told with its owner and place, the deadly one too.
    // Gathering takes from a resource, but nobody is attacked by that.
    void testAttacksNameTheirVictim() {
        struct Seen { int units { 0 }; int buildings { 0 }; bool atVictim { true }; };
        const auto run = [](SimHarness& sim, const int ticks, const std::function<bool()>& until) {
            std::map<int, Seen> seen;
            std::uint64_t last = 0;
            if (const auto& before = rts::core::world::attackEvents(sim.world()); !before.empty()) {
                last = before.back().serial;
            }
            for (int i = 0; i < ticks && !until(); ++i) {
                sim.tick();
                const auto lock = sim.world().acquireReadLock();
                for (const auto& event : rts::core::world::attackEvents(sim.world())) {
                    if (event.serial <= last) continue;
                    last = event.serial;
                    auto& of = seen[event.playerId];
                    ++(event.building ? of.buildings : of.units);
                    // Not through the harness, which leaves out those that this hit killed.
                    of.atVictim = of.atVictim &&
                        std::ranges::any_of(sim.world().getElements(), [&](const auto& element) {
                            const auto victim = std::dynamic_pointer_cast<rts::core::model::IGameElement>(element);
                            return victim && victim->getTeamId() == event.playerId &&
                                   victim->getPosition() == event.position &&
                                   event.building == (dynamic_cast<const rts::core::model::Building*>(victim.get()) != nullptr);
                        });
                }
            }
            return seen;
        };

        SimHarness combat(testMap("sim_combat.json"));
        startCombat(combat);
        const auto enemyWarriorDead = [&] {
            const auto lock = combat.world().acquireReadLock();
            return combat.units(TeamId::Enemy, rts::UnitType::Warrior).empty();
        };
        float health = 0.0f;
        {
            const auto lock = combat.world().acquireReadLock();
            health = combat.units(TeamId::Enemy, rts::UnitType::Warrior).front()->getHp();
        }
        const auto fight = run(combat, 900, enemyWarriorDead);
        const auto enemy = fight.contains(TeamId::Enemy) ? fight.at(TeamId::Enemy) : Seen {};
        expect(enemy.units > 0 && enemy.atVictim, "hits on the enemy warrior are told where it stands");
        expect(health > 0.0f && enemyWarriorDead(), "the enemy warrior falls");

        combat.send(command::AttackMoveCommand(-1, { 1400.0f, 1400.0f }));
        const auto siege = run(combat, 900, [&] {
            const auto lock = combat.world().acquireReadLock();
            const auto halls = combat.buildings(TeamId::Enemy, BuildingType::TownHall);
            return halls.empty() || halls.front()->getHp() < halls.front()->getMaxHp() * 0.9f;
        });
        expect(siege.contains(TeamId::Enemy) && siege.at(TeamId::Enemy).buildings > 0 &&
               siege.at(TeamId::Enemy).atVictim, "hits on the enemy hall are told as a building's");

        // One hit that kills at once.
        SimHarness single(testMap("sim_combat.json"));
        single.tick();
        {
            const auto lock = single.world().acquireWriteLock();
            single.units(TeamId::Player, rts::UnitType::Archer).front()->takeDamage(10000.0f, nullptr);
        }
        const auto deadly = run(single, 1, [] { return false; });
        expect(deadly.contains(TeamId::Player) && deadly.at(TeamId::Player).units == 1, "a deadly hit is told");

        SimHarness economy(testMap("sim_economy.json"));
        economy.send(command::SelectCommand({ 0.0f, 0.0f }, { 2048.0f, 2048.0f }));
        rts::core::model::Vector2D gold {};
        int before = 0;
        const auto remaining = [&] {
            const auto lock = economy.world().acquireReadLock();
            const auto nodes = economy.all<rts::core::model::ResourceNode>();
            if (!nodes.empty()) gold = nodes.front()->getPosition();
            int sum = 0;
            for (const auto& node : nodes) sum += node->remaining();
            return sum;
        };
        before = remaining();
        economy.send(command::GatherCommand(gold));
        const auto work = run(economy, 600, [] { return false; });
        expect(remaining() < before && work.empty(), "gathering is no attack");
    }

    // The player hears how every save and load went, and a load that fails changes nothing.
    void testSavesTellHowTheyWent() {
        using rts::core::world::SaveNotice;
        const auto saveDir = tempSaveDir("notices");
        const auto slot = std::filesystem::path(saveDir) / "quicksave.json";
        SimHarness sim(combatConfig(saveDir));
        sim.tick(30);
        const auto expectNotice = [&](const command::LogicCommand& order, const SaveNotice notice,
                                      const std::string& what) {
            const auto before = sim.worldHash();
            const auto countOf = [&] {
                const auto lock = sim.world().acquireReadLock();
                return rts::core::world::saveEvents(sim.world()).size();
            };
            const bool replaced = notice == SaveNotice::Loaded;  // a load begins the events again
            const auto count = replaced ? 0 : countOf();
            sim.send(order);
            const auto lock = sim.world().acquireReadLock();
            const auto& events = rts::core::world::saveEvents(sim.world());
            expect(events.size() == count + 1 && events.back().notice == notice, what + " is reported");
            expect(sim.world().worldHash() == before, what + " leaves the match as it was");
        };
        expectNotice(command::LoadGameCommand(), SaveNotice::NothingToLoad, "a load without a save");
        expectNotice(command::SaveGameCommand(), SaveNotice::Saved, "a save");
        expectNotice(command::LoadGameCommand(), SaveNotice::Loaded, "a load");
        std::ofstream(slot) << "{ \"units\": [";
        expectNotice(command::LoadGameCommand(), SaveNotice::NotLoaded, "a torn save");
        std::ofstream(slot) << R"({ "version": 10, "players": [ { "team": 1, "gold": 5, "wood": 5 } ] })";
        expectNotice(command::LoadGameCommand(), SaveNotice::OtherVersion, "a save from before the mana");

        // A file where the folder should be.
        auto config = combatConfig(slot.string());
        SimHarness blocked(config);
        blocked.send(command::SaveGameCommand());
        {
            const auto lock = blocked.world().acquireReadLock();
            const auto& events = rts::core::world::saveEvents(blocked.world());
            expect(events.size() == 1 && events.back().notice == SaveNotice::NotSaved,
                   "a save that cannot be written is reported");
        }
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // A mixed army attack-moves onto the enemy base: the lone enemy warrior dies
    // first, then destroying the town hall ends the match in victory.
    void testCombatToVictory() {
        SimHarness sim(testMap("sim_combat.json"));
        rts::core::model::Vector2D hallPos {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto warriors = sim.units(TeamId::Player, rts::UnitType::Warrior);
            const auto archers = sim.units(TeamId::Player, rts::UnitType::Archer);
            const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
            expect(warriors.size() == 2 && archers.size() == 6 && halls.size() == 1,
                   "combat map spawns 2 warriors, 6 archers and the enemy hall");
            if (halls.empty()) return;
            hallPos = halls.front()->getPosition();
        }
        // Box-select the army block, then attack-move onto the hall.
        sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1120.0f }));
        sim.send(command::AttackMoveCommand(-1, hallPos));

        const bool enemyWarriorDead = sim.tickUntil([&] {
            return sim.units(TeamId::Enemy, rts::UnitType::Warrior).empty();
        }, SimHarness::secondsToTicks(30.0f));
        expect(enemyWarriorDead, "attack-move kills the enemy warrior within 30s");

        const bool won = sim.tickUntil([&] {
            return sim.world().gameResult() == rts::core::world::GameResult::Victory;
        }, SimHarness::secondsToTicks(120.0f));

        const auto lock = sim.world().acquireReadLock();
        expect(won, "destroying the enemy town hall wins the match within 120s");
        expect(sim.units(TeamId::Player, rts::UnitType::Archer).size() == 6,
               "no archer is lost against a single warrior");
    }

    // Every warrior is Idle, near the point, and not standing inside another one.
    void expectSettledAround(SimHarness& sim, const rts::core::model::Vector2D& point,
                             const std::size_t count, const std::string& label) {
        const auto lock = sim.world().acquireReadLock();
        const auto warriors = sim.units(TeamId::Player, rts::UnitType::Warrior);
        int idle = 0;
        float farthest = 0.0f;
        float closestPair = std::numeric_limits<float>::max();
        for (std::size_t i = 0; i < warriors.size(); ++i) {
            const auto p = warriors[i]->getPosition();
            if (warriors[i]->getAction() == rts::core::model::ActionType::Idle) ++idle;
            farthest = std::max(farthest, std::hypot(p.x - point.x, p.y - point.y));
            for (std::size_t j = i + 1; j < warriors.size(); ++j) {
                const auto q = warriors[j]->getPosition();
                closestPair = std::min(closestPair, std::hypot(p.x - q.x, p.y - q.y));
            }
        }
        expect(warriors.size() == count && idle == static_cast<int>(count),
               label + ": every unit stops and turns idle (" + std::to_string(idle) + "/" +
               std::to_string(warriors.size()) + " idle, expected " + std::to_string(count) + ")");
        expect(farthest <= 200.0f,
               label + ": the group stays near the point (farthest " + std::to_string(farthest) + ")");
        expect(closestPair >= 50.0f,
               label + ": units do not overlap (closest pair " + std::to_string(closestPair) + ")");
    }

    // Design doc 14, bug A: units trained with a shared rally point used to push
    // toward the exact same pixel forever. They never turned Idle, so they ignored
    // nearby enemies and the AI never counted them for an attack.
    void testProducedUnitsSettleAtRally() {
        SimHarness sim(testMap("sim_rally.json"));
        const rts::core::model::Vector2D rally { 1100.0f, 700.0f };
        rts::core::ecs::EntityId barracksId {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks);
            expect(barracks.size() == 1, "rally map has one barracks");
            if (barracks.empty()) return;
            barracksId = barracks.front()->entityId();
        }
        sim.select(barracksId);
        sim.send(command::MoveCommand(rally));  // on a building this sets the rally point
        constexpr std::size_t kCount = 5;
        for (std::size_t i = 0; i < kCount; ++i) {
            sim.send(command::TrainUnitCommand(-1, rts::test::unitId("warrior")));
        }

        const float buildSeconds =
            rts::core::data::unitStaticDataFor(rts::UnitType::Warrior).buildTimeSeconds;
        sim.tick(SimHarness::secondsToTicks(buildSeconds * kCount + 10.0f));
        expectSettledAround(sim, rally, kCount, "rally");
    }

    // Design doc 14, bug K: only M set a rally point. A right-click, also with Shift, did
    // nothing, wherever it landed.
    void testRightClickSetsRallyPoint() {
        using rts::core::model::Vector2D;
        const Vector2D rally { 1100.0f, 700.0f };
        const auto firstBuilding = [](SimHarness& sim, const int team, const BuildingType type) {
            const auto lock = sim.world().acquireReadLock();
            return sim.buildings(team, type).front();
        };
        const auto isRally = [](const rts::core::model::Building& building, const Vector2D& at) {
            return building.rally() && building.rally()->point.distanceTo(at) < 1.0f;
        };

        SimHarness sim(testMap("sim_rally.json"));
        const auto barracks = firstBuilding(sim, TeamId::Player, BuildingType::Barracks);
        sim.select(barracks->entityId());
        sim.send(command::AttackCommand(rally));
        sim.send(command::TrainUnitCommand(-1, rts::test::unitId("warrior")));
        const float buildSeconds =
            rts::core::data::unitStaticDataFor(rts::UnitType::Warrior).buildTimeSeconds;
        sim.tick(SimHarness::secondsToTicks(buildSeconds + 10.0f));
        expectSettledAround(sim, rally, 1, "right-click rally");

        const auto playerHall = firstBuilding(sim, TeamId::Player, BuildingType::TownHall);
        const auto enemyHall = firstBuilding(sim, TeamId::Enemy, BuildingType::TownHall);
        sim.send(command::AttackCommand(enemyHall->getPosition(), false, enemyHall->entityId()));
        expect(isRally(*barracks, enemyHall->getPosition()), "a right-click on an enemy rallies there");
        sim.send(command::AttackCommand(playerHall->getPosition(), true, playerHall->entityId()));
        expect(isRally(*barracks, playerHall->getPosition()), "Shift does not keep a building from rallying");

        // An enemy building can be selected, but not told anything.
        sim.select(enemyHall->entityId());
        sim.send(command::AttackCommand(rally));
        sim.send(command::MoveCommand(rally));
        expect(!enemyHall->rally(), "the player cannot rally for the enemy");

        // With units selected as well, each does its own part.
        SimHarness mixed(testMap("sim_economy.json"));
        const auto hall = firstBuilding(mixed, TeamId::Player, BuildingType::TownHall);
        std::shared_ptr<rts::core::model::Unit> worker;
        Vector2D gold {};
        {
            const auto lock = mixed.world().acquireReadLock();
            worker = mixed.units(TeamId::Player, rts::UnitType::Worker).front();
            gold = mixed.resources(rts::core::model::ResourceNode::ResourceType::Gold)
                       .front()->getPosition();
        }
        mixed.select(hall->entityId());
        const auto at = worker->getPosition();
        mixed.send(command::SelectCommand(at, at, true));
        mixed.send(command::AttackCommand(gold));
        expect(isRally(*hall, gold), "a building selected with units rallies too");
        expect(worker->getAction() == rts::core::model::ActionType::Gather,
               "and the worker selected with it gathers");
    }

    // sim_economy with its town hall selected.
    class RallyEconomy {
    public:
        using Type = ResourceNode::ResourceType;
        using Vector2D = rts::core::model::Vector2D;

        explicit RallyEconomy(rts::core::app::MatchConfig config = {}) : sim(prepared(std::move(config))) {
            findHall();
        }
        void findHall() {
            {
                const auto lock = sim.world().acquireReadLock();
                hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front();
            }
            sim.select(hall->entityId());
        }
        std::shared_ptr<ResourceNode> node(const Type type) const {
            const auto lock = sim.world().acquireReadLock();
            return sim.resources(type).front();
        }
        std::shared_ptr<ResourceNode> addGold(const Vector2D& at) {
            const auto lock = sim.world().acquireWriteLock();
            auto gold = std::make_shared<ResourceNode>(at, Type::Gold, 5000);
            sim.world().addElement(gold);
            return gold;
        }
        void addMine(const ResourceNode& vein) {
            {
                const auto lock = sim.world().acquireWriteLock();
                sim.world().addElement(std::make_shared<rts::core::model::Building>(
                    rts::test::buildingId("refinery"), vein.getPosition(), TeamId::Player));
            }
            sim.tick();
        }
        // Trains a worker and returns it on the tick it appears.
        std::shared_ptr<rts::core::model::Unit> train() {
            const auto workers = [&] { return sim.units(TeamId::Player, rts::UnitType::Worker); };
            std::size_t before = 0;
            {
                const auto lock = sim.world().acquireReadLock();
                before = workers().size();
            }
            sim.send(command::TrainUnitCommand(-1, rts::test::unitId("worker")));
            const bool appeared = sim.tickUntil([&] { return workers().size() > before; }, 1200);
            expect(appeared, "the town hall trains a worker");
            const auto lock = sim.world().acquireReadLock();
            return workers().back();
        }
        bool ralliesTo(const Vector2D& at, const std::optional<Type> gather) const {
            const auto& rally = hall->rally();
            return rally && rally->point.distanceTo(at) < 1.0f && rally->gather == gather;
        }

        // Mutable: reading the world under its lock is not const in the harness.
        mutable SimHarness sim;
        std::shared_ptr<rts::core::model::Building> hall;

    private:
        static rts::core::app::MatchConfig prepared(rts::core::app::MatchConfig config) {
            config.mapPath = testMap("sim_economy.json");
            config.enemyAiPassive = true;
            config.recordReplay = false;
            return config;
        }
    };

    bool gathersAt(const rts::core::model::Unit& worker, const ResourceNode& node) {
        return worker.getAction() == rts::core::model::ActionType::Gather &&
               worker.runtimeState().targetResourceId == node.entityId();
    }

    // Design doc 14, 8.2: a rally point on a resource puts new workers to work there.
    void testWorkersGatherAtRally() {
        using Type = RallyEconomy::Type;
        RallyEconomy game;
        const auto gold = game.node(Type::Gold), mana = game.node(Type::Mana);
        game.addMine(*mana);
        const auto beside = [](const ResourceNode& node) {
            return rts::core::model::Vector2D { node.getPosition().x + 25.0f, node.getPosition().y - 20.0f };
        };

        game.sim.send(command::AttackCommand(beside(*gold)));
        expect(game.ralliesTo(gold->getPosition(), Type::Gold), "a right-click on gold rallies to the gold");
        const auto miner = game.train();
        expect(gathersAt(*miner, *gold), "the new worker mines the gold at once");
        const auto before = game.sim.economy(TeamId::Player).gold;
        expect(game.sim.tickUntil([&] { return game.sim.economy(TeamId::Player).gold > before; }, 1200),
               "and brings gold home");

        game.sim.send(command::MoveCommand(beside(*mana)));
        expect(game.ralliesTo(mana->getPosition(), Type::Mana), "M on a mine rallies to its vein");
        const auto manaMiner = game.train();
        expect(gathersAt(*manaMiner, *mana), "the next worker mines the mana");
        expect(miner->getAction() == rts::core::model::ActionType::Gather &&
               miner->runtimeState().carryingType == Type::Gold, "the first one stays with the gold");

        const rts::core::model::Vector2D ground { 620.0f, 620.0f };
        game.sim.send(command::AttackCommand(ground));
        expect(game.ralliesTo(ground, std::nullopt), "a right-click on the ground is a plain rally point again");
        const auto idler = game.train();
        game.sim.tick(SimHarness::secondsToTicks(8.0f));
        expect(idler->getAction() == rts::core::model::ActionType::Idle &&
               idler->getPosition().distanceTo(ground) < 80.0f, "a worker sent to the ground waits there");

        // Soldiers cannot gather. Theirs is the clicked spot, not the middle of the resource.
        SimHarness army(testMap("sim_rally.json"));
        const rts::core::model::Vector2D click { 1120.0f, 690.0f };
        std::shared_ptr<rts::core::model::Building> barracks;
        {
            const auto lock = army.world().acquireWriteLock();
            army.world().addElement(std::make_shared<ResourceNode>(
                rts::core::model::Vector2D { 1100.0f, 700.0f }, Type::Gold, 5000));
            barracks = army.buildings(TeamId::Player, BuildingType::Barracks).front();
        }
        army.select(barracks->entityId());
        army.send(command::AttackCommand(click));
        expect(barracks->rally() && barracks->rally()->point.distanceTo(click) < 1.0f && !barracks->rally()->gather,
               "a barracks rallies to the clicked spot beside a resource");
        army.send(command::TrainUnitCommand(-1, rts::test::unitId("warrior")));
        army.tick(SimHarness::secondsToTicks(
            rts::core::data::unitStaticDataFor(rts::UnitType::Warrior).buildTimeSeconds + 10.0f));
        expectSettledAround(army, click, 1, "soldiers rallied to a resource");
    }

    // When the clicked node is full or used up, the next one of its kind around the rally point
    // takes the worker, not one that happens to be nearer to the town hall.
    void testRallyWithoutRoomToGather() {
        using Type = RallyEconomy::Type;
        RallyEconomy game;
        const auto gold = game.node(Type::Gold);  // at 320, 640; the hall is at 320, 320
        const auto nearHall = game.addGold({ 100.0f, 420.0f });
        const auto nearRally = game.addGold({ 320.0f, 880.0f });
        game.sim.send(command::AttackCommand(gold->getPosition()));

        std::vector<std::shared_ptr<rts::core::model::Unit>> others;
        {
            const auto lock = game.sim.world().acquireWriteLock();
            while (gold->reservedGathererCount() < gold->maxGatherers()) {
                others.push_back(std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker));
                gold->reserveGatherSlot(*others.back());
            }
        }
        expect(gathersAt(*game.train(), *nearRally), "with the gold full, the worker takes the one next to it");

        {
            const auto lock = game.sim.world().acquireWriteLock();
            for (const auto& other : others) gold->releaseGatherSlot(*other);
            gold->setRemaining(0);
        }
        expect(gathersAt(*game.train(), *nearRally), "with the gold used up as well");

        const auto behind = game.addGold({ 320.0f, 1400.0f });
        {
            const auto lock = game.sim.world().acquireWriteLock();
            nearHall->setRemaining(0);
            for (const auto& other : others) nearRally->reserveGatherSlot(*other);
        }
        expect(gathersAt(*game.train(), *nearRally), "and full, but not the one far behind that");

        {
            const auto lock = game.sim.world().acquireWriteLock();
            nearRally->setRemaining(0);
        }
        const auto idler = game.train();
        expect(idler->getAction() != rts::core::model::ActionType::Gather, "without any gold left it does not gather");
        game.sim.tick(SimHarness::secondsToTicks(8.0f));
        expect(idler->getAction() == rts::core::model::ActionType::Idle &&
               idler->getPosition().distanceTo(gold->getPosition()) < 120.0f, "but goes where the gold was");
    }

    // sim_economy with a crew of player workers between the town hall (320, 320) and the only
    // gold (320, 640), all selected.
    class GoldCrew : public RallyEconomy {
    public:
        using Unit = rts::core::model::Unit;

        explicit GoldCrew(const int size, rts::core::app::MatchConfig config = {})
            : RallyEconomy(std::move(config)), gold(node(Type::Gold)) {
            {
                const auto lock = sim.world().acquireWriteLock();
                crew = sim.units(TeamId::Player, rts::UnitType::Worker);
                while (static_cast<int>(crew.size()) < size) {
                    const auto i = static_cast<float>(crew.size());
                    auto worker = std::make_shared<Unit>(rts::UnitType::Worker);
                    worker->setPosition({ 320.0f + 45.0f * i, 500.0f });
                    worker->setTeamId(TeamId::Player);
                    sim.world().addElement(worker);
                    crew.push_back(std::move(worker));
                }
            }
            sim.tick();
            for (const auto& worker : crew) {
                const auto at = worker->getPosition();
                sim.send(command::SelectCommand(at, at, worker != crew.front()));
            }
        }
        int countAt(const ResourceNode& node) const {
            return static_cast<int>(std::ranges::count_if(crew, [&](const auto& w) { return gathersAt(*w, node); }));
        }
        int idle() const {
            return static_cast<int>(std::ranges::count_if(crew, [](const auto& w) {
                return w->getAction() == rts::core::model::ActionType::Idle;
            }));
        }
        struct Shift {
            int income { 0 };
            int mostIdle { 0 };
            float farthest { 0.0f };  // from the gold
        };
        Shift work(const float seconds) {
            Shift shift;
            const auto before = sim.economy(TeamId::Player).gold;
            for (int i = 0; i < SimHarness::secondsToTicks(seconds); ++i) {
                sim.tick();
                shift.mostIdle = std::max(shift.mostIdle, idle());
                for (const auto& worker : crew) {
                    shift.farthest = std::max(shift.farthest, worker->getPosition().distanceTo(gold->getPosition()));
                }
            }
            shift.income = sim.economy(TeamId::Player).gold - before;
            return shift;
        }

        std::vector<std::shared_ptr<Unit>> crew;
        std::shared_ptr<ResourceNode> gold;
    };

    // Design doc 14, bug AG: a resource has three places, and a fourth worker sent there stood idle.
    void testCrewSpreadsOverNearbyResources() {
        GoldCrew game(5);
        const auto next = game.addGold({ 320.0f, 880.0f });
        const auto across = game.addGold({ 640.0f, 640.0f });
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        expect(game.countAt(*game.gold) == 3 && game.countAt(*next) == 2 && game.countAt(*across) == 0,
               "those without a place take the gold closest to the clicked one");

        // Clicking again must not send the crew of the neighbor away from its own places.
        const auto third = game.crew[2];
        {
            const auto lock = game.sim.world().acquireWriteLock();
            next->reserveGatherSlot(*game.gold);
        }
        game.sim.send(command::GatherCommand(game.gold->getPosition()));
        expect(game.countAt(*game.gold) == 3 && game.countAt(*next) == 2, "ordered again, each keeps its place");
        expect(gathersAt(*third, *game.gold), "the first three at the clicked one");
        const auto shift = game.work(30.0f);
        expect(shift.mostIdle == 0 && shift.income >= 200, "and the whole crew works (idle " +
               std::to_string(shift.mostIdle) + ", income " + std::to_string(shift.income) + ")");
    }

    // The limit is exact: decided in fixed point, so that every build agrees on it. Rounded to a
    // float, the second distance is 640 as well.
    void testNearbyEndsAtTheSameDistanceEverywhere() {
        const auto crewAt = [](const rts::core::model::Vector2D& position) {
            GoldCrew game(4);
            const auto other = game.addGold(position);
            game.sim.send(command::AttackCommand(game.gold->getPosition()));
            return game.countAt(*other);
        };
        expect(crewAt({ 320.0f + 384.0f, 640.0f + 512.0f }) == 1, "a gold 640 px away is close enough");
        expect(crewAt({ 320.0f + 640.0f, 640.15f }) == 0, "one a hair farther is not");
    }

    // With nothing else around, the rest go there too and take turns. They do not walk to the next
    // base over, which is the enemy's.
    void testCrewWaitsForItsTurn() {
        const auto threeAlone = [] {
            GoldCrew three(3);
            three.sim.send(command::AttackCommand(three.gold->getPosition()));
            return three.work(60.0f).income;
        }();

        GoldCrew game(6);
        const auto enemyGold = game.addGold({ 1500.0f, 1400.0f });
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        expect(game.idle() == 0 && game.countAt(*game.gold) == 6, "the whole crew goes to the clicked gold");
        game.sim.tick(SimHarness::secondsToTicks(3.0f));
        const auto near = std::ranges::count_if(game.crew, [&](const auto& w) {
            return w->getPosition().distanceTo(game.gold->getPosition()) < 160.0f;
        });
        expect(near >= 3, "those that wait do it at the gold");
        const auto shift = game.work(57.0f);
        expect(shift.mostIdle == 0, "nobody is idle (most: " + std::to_string(shift.mostIdle) + ")");
        expect(shift.farthest < 640.0f && enemyGold->remaining() == enemyGold->totalAmount(),
               "nobody leaves for the enemy's gold (farthest: " + std::to_string(shift.farthest) + ")");
        expect(game.gold->reservedGathererCount() <= game.gold->maxGatherers(), "three places stay three places");
        expect(shift.income * 4 >= threeAlone * 5, "six bring home a quarter more than three (" +
               std::to_string(shift.income) + " against " + std::to_string(threeAlone) + ")");

        // Waiting is work. Any other order ends it, and an empty mine does.
        game.sim.send(command::StopCommand(-1));
        expect(game.idle() == 6 && game.gold->reservedGathererCount() == 0, "S stops the ones that wait as well");
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.gold->setRemaining(0);
        }
        game.sim.tick(SimHarness::secondsToTicks(1.0f));
        expect(std::ranges::none_of(game.crew, [&](const auto& w) { return gathersAt(*w, *game.gold); }),
               "nobody waits at an empty mine");
    }

    // The ones that wait stand all around the gold. The others get past them with their cargo.
    void testWaitingWorkersMakeWay() {
        GoldCrew game(12);
        {
            const auto lock = game.sim.world().acquireWriteLock();
            for (std::size_t i = 0; i < game.crew.size(); ++i) {
                const auto column = static_cast<float>(i % 4), row = static_cast<float>(i / 4);
                game.crew[i]->setPosition({ 240.0f + 50.0f * column, 450.0f + 50.0f * row });
            }
        }
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        const auto start = game.work(30.0f), later = game.work(30.0f);
        expect(start.income >= 150 && later.income >= 150, "twelve workers at one gold keep it coming (" +
               std::to_string(start.income) + ", then " + std::to_string(later.income) + ")");

        // They keep apart from each other, so that the player can see and click each of them.
        int stacked = 0;
        for (std::size_t i = 0; i < game.crew.size(); ++i) {
            for (std::size_t j = i + 1; j < game.crew.size(); ++j) {
                const auto &a = *game.crew[i], &b = *game.crew[j];
                stacked += a.isWaitingToGather() && b.isWaitingToGather() &&
                           a.getPosition().distanceTo(b.getPosition()) < 24.0f;
            }
        }
        expect(stacked == 0, "those that wait do not stand in one spot (" + std::to_string(stacked) + " pairs)");
    }

    std::vector<std::shared_ptr<GoldCrew::Unit>> addWarriors(
        SimHarness& sim, const std::vector<rts::core::model::Vector2D>& spots) {
        const auto lock = sim.world().acquireWriteLock();
        std::vector<std::shared_ptr<GoldCrew::Unit>> warriors;
        for (const auto& spot : spots) {
            warriors.push_back(std::make_shared<GoldCrew::Unit>(rts::UnitType::Warrior));
            warriors.back()->setPosition(spot);
            warriors.back()->setTeamId(TeamId::Player);
            sim.world().addElement(warriors.back());
        }
        return warriors;
    }

    // Design doc 14, bug AH: three idle warriors side by side between the gold and the hall
    // brought the income down to nothing. Workers walk through them and leave them in place.
    void testFriendsDoNotHoldUpWorkers() {
        const auto incomePast = [](const std::vector<rts::core::model::Vector2D>& spots, const bool hold,
                                   const int crew = 3) {
            GoldCrew game(crew);
            game.sim.send(command::AttackCommand(game.gold->getPosition()));
            game.sim.tick(SimHarness::secondsToTicks(2.0f));
            const auto guards = addWarriors(game.sim, spots);
            for (const auto& guard : guards) {
                if (hold) {
                    game.sim.select(guard->entityId());
                    game.sim.send(command::HoldPositionCommand(-1));
                }
            }
            const int income = game.work(40.0f).income;
            for (std::size_t i = 0; i < guards.size(); ++i) {
                expect(guards[i]->getPosition().distanceTo(spots[i]) < 1.0f, "workers do not push a warrior around");
            }
            return income;
        };
        const std::vector<rts::core::model::Vector2D> row { { 260.0f, 470.0f }, { 320.0f, 470.0f }, { 380.0f, 470.0f } };
        const int open = incomePast({}, false), idle = incomePast(row, false), onHold = incomePast(row, true);
        expect(open >= 200 && idle == open && onHold == open, "warriors on the way do not cost any gold (" +
               std::to_string(open) + " without, " + std::to_string(idle) + " idle, " +
               std::to_string(onHold) + " on hold)");
        expect(incomePast({ { 290.0f, 566.0f }, { 350.0f, 566.0f } }, false) == open, "nor do warriors at the gold");

        // Those that go back to a gold with no free slot used to push harder than any.
        const int six = incomePast({}, false, 6), sixPast = incomePast(row, false, 6);
        expect(six >= 400 && sixPast == six, "also with three workers waiting for their turn (" +
               std::to_string(six) + " without, " + std::to_string(sixPast) + " with warriors)");
    }

    bool isMining(const rts::core::model::Unit& worker) {
        return worker.runtimeState().gatherPhase == rts::core::model::GatherPhase::Gathering;
    }

    // How often anything but its own feet moved a worker that has its slot.
    int ticksPushed(GoldCrew& game, const int ticks) {
        int pushed = 0;
        const float step = game.crew.front()->getMoveSpeed() / 30.0f;
        for (int t = 0; t < ticks; ++t) {
            std::vector<std::tuple<bool, bool, rts::core::model::Vector2D>> before;
            for (const auto& worker : game.crew) {
                before.emplace_back(isMining(*worker), worker->isWaitingToGather(), worker->getPosition());
            }
            game.sim.tick();
            for (std::size_t i = 0; i < game.crew.size(); ++i) {
                const auto& worker = *game.crew[i];
                const auto& [mined, waited, from] = before[i];
                if (!waited && !worker.isWaitingToGather()) {
                    pushed += from.distanceTo(worker.getPosition()) > (mined && isMining(worker) ? 0.0f : step) + 0.1f;
                }
            }
        }
        return pushed;
    }

    // They used to push each other back whenever they met.
    void testWorkersDoNotHoldUpEachOther() {
        GoldCrew one(1), three(3), many(10);
        for (auto* game : { &one, &three, &many }) {
            game->sim.send(command::AttackCommand(game->gold->getPosition()));
        }
        const int alone = one.work(60.0f).income, before = three.sim.economy(TeamId::Player).gold;
        const int pushed = ticksPushed(three, SimHarness::secondsToTicks(60.0f));
        const int together = three.sim.economy(TeamId::Player).gold - before;
        expect(together >= 2.9f * static_cast<float>(alone), "three workers bring home three times as much as one (" +
               std::to_string(together) + " against " + std::to_string(alone) + ")");
        expect(pushed == 0, "nobody pushes them, neither on the way nor at the gold (" + std::to_string(pushed) + " ticks)");
        const int inTheCrowd = ticksPushed(many, SimHarness::secondsToTicks(30.0f));
        expect(inTheCrowd == 0, "nor do those that wait for their turn (" + std::to_string(inTheCrowd) + " ticks)");

        // Even two in exactly the same place leave each other alone: there, at work and back.
        GoldCrew twins(2);
        twins.sim.send(command::AttackCommand(twins.gold->getPosition()));
        {
            const auto lock = twins.sim.world().acquireWriteLock();
            for (const auto& worker : twins.crew) worker->setPosition({ 320.0f, 440.0f });
        }
        float apart = 0.0f;
        for (int t = 0; t < SimHarness::secondsToTicks(10.0f); ++t) {
            twins.sim.tick();
            apart = std::max(apart, twins.crew[0]->getPosition().distanceTo(twins.crew[1]->getPosition()));
        }
        expect(apart < 0.1f && twins.sim.economy(TeamId::Player).gold > 0,
               "two workers in one spot go on as they are (" + std::to_string(apart) + " px apart)");
    }

    // Whoever stands at the gold does not mind the worker there, nor the other way around.
    void testMinerKeepsItsPlace() {
        GoldCrew game(1);
        const auto miner = game.crew.front();
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        expect(game.sim.tickUntil([&] { return isMining(*miner); }, SimHarness::secondsToTicks(5.0f)), "a worker mines");
        const auto place = miner->getPosition();
        const auto guard = addWarriors(game.sim, { { place.x + 12.0f, place.y - 6.0f } }).front();
        const auto post = guard->getPosition();
        game.sim.tick(SimHarness::secondsToTicks(1.0f));
        expect(isMining(*miner) && miner->getPosition().distanceTo(place) < 0.1f &&
               guard->getPosition().distanceTo(post) < 0.1f, "a worker and a warrior in one spot stay there");
    }

    // How many of sixteen get to the other side of a crew at work within a minute.
    int armyAcrossTheWorkersWay(const float shift) {
        GoldCrew game(16);
        for (const float x : { 180.0f, 460.0f, 600.0f }) {
            game.addGold({ x, 640.0f });
        }
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        std::vector<rts::core::model::Vector2D> spots;
        for (int i = 0; i < 16; ++i) {
            spots.push_back({ 810.0f + 60.0f * static_cast<float>(i % 4),
                              460.0f + shift + 60.0f * static_cast<float>(i / 4) });
        }
        const auto army = addWarriors(game.sim, spots);
        game.sim.tick(SimHarness::secondsToTicks(5.0f));
        for (const auto& warrior : army) {
            const auto at = warrior->getPosition();
            game.sim.send(command::SelectCommand(at, at, warrior != army.front()));
        }
        game.sim.send(command::MoveCommand({ 110.0f, 510.0f }));
        game.sim.tick(SimHarness::secondsToTicks(60.0f));
        return static_cast<int>(std::ranges::count_if(army, [](const auto& warrior) {
            return warrior->getPosition().x < 420.0f;
        }));
    }

    void testArmyCrossesTheWorkersWay() {
        const int first = armyAcrossTheWorkersWay(0.0f), second = armyAcrossTheWorkersWay(-26.0f),
                  third = armyAcrossTheWorkersWay(26.0f);
        expect(first + second + third >= 44, "an army gets past sixteen workers (" + std::to_string(first) + ", " +
               std::to_string(second) + " and " + std::to_string(third) + " of 16)");
    }

    void testBuilderWalksPastFriends() {
        GoldCrew game(1);
        const auto builder = game.crew.front();
        {
            const auto lock = game.sim.world().acquireWriteLock();
            builder->setPosition({ 520.0f, 576.0f });
        }
        std::vector<rts::core::model::Vector2D> row;
        for (int i = 0; i < 7; ++i) {
            row.push_back({ 610.0f, 400.0f + 58.0f * static_cast<float>(i) });
        }
        const auto friends = addWarriors(game.sim, row);
        game.sim.select(builder->entityId());
        game.sim.send(command::BuildCommand(rts::test::buildingId("barracks"), { 768.0f, 576.0f }));
        expect(builder->isWalkingToSite(), "a builder is on its way to the site");
        expect(game.sim.tickUntil([&] { return !builder->isWalkingToSite(); }, SimHarness::secondsToTicks(4.0f)) &&
               builder->getAction() == rts::core::model::ActionType::Build,
               "it gets past a row of warriors and builds");
        for (std::size_t i = 0; i < friends.size(); ++i) {
            expect(friends[i]->getPosition().distanceTo(row[i]) < 1.0f, "and leaves them where they are");
        }
    }

    // The footprint of this gold reaches a little into the tiles at the edge of the map. All
    // tiles around the worker counted as blocked, and it dropped its cargo and stood idle.
    void testWorkerGetsAwayFromTheEdge(const rts::core::model::Vector2D& gold,
                                       const rts::core::model::Vector2D& start,
                                       const rts::core::model::Vector2D& hall) {
        SimHarness sim(testMap("sim_siege_large_tiles.json"));
        std::shared_ptr<GoldCrew::Unit> worker;
        {
            const auto lock = sim.world().acquireWriteLock();
            worker = std::make_shared<GoldCrew::Unit>(rts::UnitType::Worker);
            worker->setPosition(start);
            worker->setTeamId(TeamId::Player);
            sim.world().addElement(worker);
            sim.world().addElement(std::make_shared<rts::core::model::Building>(
                BuildingType::TownHall, hall, TeamId::Player));
            sim.world().addElement(std::make_shared<ResourceNode>(gold, ResourceNode::ResourceType::Gold, 500));
        }
        sim.select(worker->entityId());
        const int before = sim.economy(TeamId::Player).gold;
        sim.send(command::GatherCommand(gold));
        float longestStep = 0.0f;
        for (int t = 0; t < SimHarness::secondsToTicks(25.0f); ++t) {
            const auto from = worker->getPosition();
            sim.tick();
            longestStep = std::max(longestStep, from.distanceTo(worker->getPosition()));
        }
        const int gained = sim.economy(TeamId::Player).gold - before;
        expect(gained >= 20, "a worker behind the gold brings its cargo home (" + std::to_string(gained) + ")");
        // A footprint throws out whoever cuts its corner.
        expect(longestStep < 8.0f, "around the gold (longest step " + std::to_string(longestStep) + " px)");
    }

    // Home with the cargo, and the place at the gold is taken: which one next?
    void testSlotTakenWhileAway() {
        const auto someoneAt = [](const GoldCrew& game, const ResourceNode& node) {
            return [&game, &node] { return game.countAt(node) > 0; };
        };
        {
            // Both are close to the last one. Of those, the one on the way is better.
            GoldCrew game(3);
            game.sim.send(command::AttackCommand(game.gold->getPosition()));
            const auto onTheWay = game.addGold({ 650.0f, 320.0f }), behind = game.addGold({ 320.0f, 880.0f });
            // Whoever leaves with cargo finds somebody else in its place.
            game.sim.tick(SimHarness::secondsToTicks(3.0f));
            std::vector<std::shared_ptr<GoldCrew::Unit>> others;
            {
                const auto lock = game.sim.world().acquireWriteLock();
                while (game.gold->reservedGathererCount() < game.gold->maxGatherers()) {
                    others.push_back(std::make_shared<GoldCrew::Unit>(rts::UnitType::Worker));
                    game.gold->reserveGatherSlot(*others.back());
                }
            }
            expect(!others.empty() && game.sim.tickUntil(someoneAt(game, *onTheWay), 600),
                   "a worker without a place takes the gold closest to where it is");
            expect(game.countAt(*behind) == 0, "not the one behind the last");
        }
        {
            // Too far from the last one to look for, but it is right at home.
            GoldCrew game(6);
            const auto last = game.addGold({ 320.0f, 1400.0f });
            game.sim.send(command::MoveCommand({ 320.0f, 1250.0f }));  // nobody has seen it yet
            game.sim.tick(SimHarness::secondsToTicks(10.0f));
            game.sim.send(command::AttackCommand(last->getPosition()));
            expect(game.countAt(*last) == 6, "the crew goes to a gold far from home");
            expect(game.sim.tickUntil(someoneAt(game, *game.gold), 1800), "and moves to a free one closer to home");
        }
    }

    // Design doc 14, bug AK: whoever stood at a mine when it ran out was done working.
    void testCrewLeavesAnEmptyMine() {
        using rts::core::model::Vector2D;
        // The crew works at the only mine around. The others appear right before somebody takes the
        // last of that, so nobody has gone to them on its own.
        const auto runsOut = [](GoldCrew& game, const std::vector<Vector2D>& others,
                                const std::optional<Vector2D>& queued = std::nullopt, const float after = 4.0f) {
            game.sim.send(command::AttackCommand(game.gold->getPosition()));
            if (queued) game.sim.send(command::AttackCommand(*queued, true));
            const auto carries = [](const auto& w) { return w->isReturningCargo(); };
            const auto isAboutToTake = [](const auto& w) { return isMining(*w) && w->runtimeState().gatherProgressSeconds > 1.4f; };
            game.sim.tick(SimHarness::secondsToTicks(after));
            expect(game.sim.tickUntil([&] { return std::ranges::any_of(game.crew, isAboutToTake) &&
                                                       std::ranges::count_if(game.crew, carries) + 1 < std::ssize(game.crew); },
                                      SimHarness::secondsToTicks(30.0f)), "somebody mines");
            {
                const auto lock = game.sim.world().acquireWriteLock();
                game.gold->setRemaining(10);
            }
            std::vector<std::shared_ptr<ResourceNode>> nodes;
            for (const auto& at : others) nodes.push_back(game.addGold(at));
            expect(game.sim.tickUntil([&] { return game.gold->isDepleted(); }, 10) &&
                   std::ranges::any_of(game.crew, carries) && !std::ranges::all_of(game.crew, carries),
                   "the mine runs out with some there and some on their way home (" + std::to_string(std::ranges::count_if(game.crew, carries)) + " of " +
                   std::to_string(game.crew.size()) + " carry, " + std::to_string(game.gold->remaining()) + " left)");
            return nodes;
        };
        {
            GoldCrew game(6);
            const auto next = runsOut(game, { { 520.0f, 640.0f } }).front();
            const auto later = game.work(8.0f);
            expect(later.mostIdle == 0 && game.countAt(*next) == 6, "the whole crew goes on at the next one (" +
                   std::to_string(game.countAt(*next)) + " of 6, up to " + std::to_string(later.mostIdle) + " idle)");
            expect(later.income >= 60, "and keeps the gold coming (" + std::to_string(later.income) + ")");
        }
        {
            // 600 px from the mine, but 920 px from the hall. The other one is close to both.
            GoldCrew game(3);
            const auto nodes = runsOut(game, { { 320.0f, 1240.0f }, { 900.0f, 400.0f } });
            expect(game.countAt(*nodes[0]) == 3, "the next one is the closest to the mine (" +
                   std::to_string(game.countAt(*nodes[0])) + " of 3)");
        }
        {
            GoldCrew game(6);
            const auto nodes = runsOut(game, { { 320.0f, 1240.0f }, { 900.0f, 400.0f } });
            expect(game.countAt(*nodes[0]) == 3 && game.countAt(*nodes[1]) == 3, "and those without a place there take the other");
        }
        {
            // The next one is 600 px away, and too small for all. There is room 600 px behind that.
            GoldCrew game(9);
            const auto nodes = runsOut(game, { { 920.0f, 640.0f }, { 1520.0f, 640.0f } });
            const auto shift = game.work(20.0f);
            expect(game.countAt(*nodes[0]) == 9 && shift.farthest < 700.0f && shift.mostIdle == 0,
                   "they take turns instead of going from base to base (" + std::to_string(game.countAt(*nodes[0])) +
                   " of 9, up to " + std::to_string(shift.farthest) + " px away)");
        }
        {
            // Nothing around the mine, but at home.
            GoldCrew game(6);
            const auto home = game.gold;
            game.gold = game.addGold({ 320.0f, 1400.0f });
            game.sim.send(command::MoveCommand({ 320.0f, 1250.0f }));
            game.sim.tick(SimHarness::secondsToTicks(10.0f));
            runsOut(game, {}, std::nullopt, 3.0f);  // before the first ones are back at home and stay there
            expect(game.countAt(*home) == 6, "from a mine far away they come home (" +
                   std::to_string(game.countAt(*home)) + " of 6)");
        }
        for (const bool roomAtHome : { true, false }) {
            // There are only three places at the next one. The others try at home before they take turns.
            GoldCrew game(9);
            const auto home = game.gold;
            game.gold = game.addGold({ 320.0f, 1400.0f });
            game.sim.send(command::MoveCommand({ 320.0f, 1250.0f }));
            game.sim.tick(SimHarness::secondsToTicks(10.0f));
            std::vector<std::shared_ptr<GoldCrew::Unit>> others;
            while (!roomAtHome && others.size() < 3) {
                const auto lock = game.sim.world().acquireWriteLock();
                others.push_back(std::make_shared<GoldCrew::Unit>(rts::UnitType::Worker));
                home->reserveGatherSlot(*others.back());
            }
            const auto next = runsOut(game, { { 320.0f, 1700.0f } }).front();
            const int near = game.countAt(*next), atHome = game.countAt(*home);
            expect(near + atHome == 9 && near >= 3 && (atHome > 0) == roomAtHome,
                   "with the next one full, a free one at home will do (" + std::to_string(near) + " and " +
                   std::to_string(atHome) + ")");
        }
        {
            // The next one could be in the base of an enemy. It is up to the player to send them there.
            GoldCrew game(6);
            const auto far = runsOut(game, { { 1500.0f, 1400.0f } }).front();
            const auto later = game.work(8.0f);
            expect(game.countAt(*far) == 0 && game.idle() == 6, "with nothing close by they stop (" +
                   std::to_string(game.idle()) + " of 6)");
            expect(later.income > 0 && std::ranges::all_of(game.crew, [](const auto& w) {
                return w->runtimeState().carryingAmount == 0;
            }), "and have brought home what they had");
        }
        {
            GoldCrew game(6);
            const auto ordered = game.addGold({ 1400.0f, 640.0f });
            game.sim.tick();
            runsOut(game, { { 520.0f, 640.0f } }, ordered->getPosition());
            game.sim.tick(SimHarness::secondsToTicks(8.0f));
            expect(game.countAt(*ordered) == 6, "queued orders come first (" +
                   std::to_string(game.countAt(*ordered)) + " of 6)");
        }
    }

    // One of two town halls falls. Those without cargo stopped working, those with cargo did not.
    void testCrewChangesTownHalls() {
        GoldCrew game(6);
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.sim.world().addElement(std::make_shared<rts::core::model::Building>(
                BuildingType::TownHall, rts::core::model::Vector2D { 640.0f, 640.0f }, TeamId::Player));
        }
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        game.sim.tick(SimHarness::secondsToTicks(5.0f));
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.hall->takeDamage(1e6f, nullptr);
        }
        const auto after = game.work(20.0f);
        expect(after.mostIdle == 0 && after.income >= 100, "the crew brings its gold to the other town hall (" +
               std::to_string(after.income) + ", up to " + std::to_string(after.mostIdle) + " idle)");
    }

    // Orders behind others (Shift) and workers that come out of the town hall follow the same rule.
    void testEveryWayToGatherSharesPlaces() {
        using Type = RallyEconomy::Type;
        GoldCrew queue(5);
        const auto next = queue.addGold({ 320.0f, 880.0f });
        queue.sim.send(command::MoveCommand({ 420.0f, 560.0f }));
        queue.sim.tick(5);
        queue.sim.send(command::AttackCommand(queue.gold->getPosition(), true));
        queue.sim.send(command::MoveCommand({ 700.0f, 700.0f }, true));
        expect(queue.sim.tickUntil([&] { return queue.countAt(*queue.gold) + queue.countAt(*next) == 5; }, 600),
               "a queued order sends the whole crew to work, and the orders behind it wait");
        expect(queue.countAt(*next) == 2, "it spreads the crew as well");

        GoldCrew alone(5);
        alone.sim.send(command::MoveCommand({ 420.0f, 560.0f }));
        alone.sim.tick(5);
        alone.sim.send(command::AttackCommand(alone.gold->getPosition(), true));
        expect(alone.sim.tickUntil([&] { return alone.countAt(*alone.gold) == 5; }, 600),
               "or has it take turns");

        GoldCrew rally(3);
        const auto far = rally.addGold({ 1500.0f, 1400.0f });
        rally.sim.send(command::AttackCommand(rally.gold->getPosition()));
        rally.findHall();
        rally.sim.send(command::AttackCommand(rally.gold->getPosition()));
        for (int i = 0; i < 2; ++i) {
            expect(gathersAt(*rally.train(), *rally.gold), "a new worker takes turns at the rally point");
        }
        {
            const auto lock = rally.sim.world().acquireWriteLock();
            rally.gold->setRemaining(0);
        }
        const auto worker = rally.train();
        expect(!gathersAt(*worker, *far), "and does not leave for the enemy's gold when there is none left");
        rally.sim.tick(SimHarness::secondsToTicks(8.0f));
        expect(worker->getPosition().distanceTo(rally.gold->getPosition()) < 120.0f, "but goes where the gold was");
    }

    // A worker that waits holds no place, before a save and after it.
    void testSaveKeepsTurns() {
        const auto saveDir = tempSaveDir("gather_turns");
        GoldCrew game(6, { .saveDirectory = saveDir });
        game.sim.send(command::AttackCommand(game.gold->getPosition()));
        game.sim.tick(SimHarness::secondsToTicks(4.0f));
        game.sim.send(command::SaveGameCommand());
        const auto saved = game.sim.worldHash();
        game.sim.tick(SimHarness::secondsToTicks(20.0f));
        const auto uninterrupted = game.sim.worldHash();
        game.sim.send(command::LoadGameCommand());
        expect(game.sim.worldHash() == saved, "a save keeps who has a place and who waits");
        game.sim.tick(SimHarness::secondsToTicks(20.0f));
        expect(game.sim.worldHash() == uninterrupted, "and the match goes on as if there had been no save");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Saves, replays and the WorldHash know what a rally point is for.
    void testRallyGatherIsKept() {
        using Type = RallyEconomy::Type;
        const auto saveDir = tempSaveDir("rally_gather");
        RallyEconomy game({ .saveDirectory = saveDir });
        const auto gold = game.node(Type::Gold)->getPosition();

        game.hall->setRally({ .point = gold });
        const auto plain = game.sim.worldHash();
        game.hall->setRally({ .point = gold, .gather = Type::Gold });
        const auto toGold = game.sim.worldHash();
        game.hall->setRally({ .point = gold, .gather = Type::Mana });
        const auto toMana = game.sim.worldHash();
        expect(plain != toGold && toGold != toMana && plain != toMana, "the WorldHash covers what to gather");

        game.sim.send(command::AttackCommand(gold));
        const auto saved = game.sim.worldHash();
        game.sim.send(command::SaveGameCommand());
        game.sim.send(command::MoveCommand({ 620.0f, 620.0f }));
        game.sim.send(command::LoadGameCommand());
        game.findHall();
        expect(game.sim.worldHash() == saved && game.ralliesTo(gold, Type::Gold), "a save keeps what to gather");
        expect(gathersAt(*game.train(), *game.node(Type::Gold)), "a worker trained after the load gathers");

        // A unit that waits for room beside its building has left the building's queue.
        rts::core::manager::ProductionSystem production, restored;
        rts::core::model::Building hall(BuildingType::TownHall, { 320.0f, 320.0f }, TeamId::Player);
        production.registerBuildingSpawn(game.sim.world(), hall);
        const auto finishOne = [&hall] {
            hall.trainUnit(rts::test::unitId("worker"));
            for (int i = 0; i < 3000 && hall.trainQueueSize() > 0; ++i) hall.tick(rts::core::sim::kFixedDeltaSeconds);
        };
        finishOne();
        hall.setRally({ .point = gold });
        finishOne();
        hall.setRally({ .point = gold, .gather = Type::Mana });
        finishOne();
        const auto waiting = production.saveState();
        restored.restoreState(waiting);
        expect(waiting.size() == 3 && !waiting[1].contains("rallyGather") && waiting[2].contains("rallyGather") &&
               restored.saveState() == waiting, "a save keeps where units go that wait for room");

        game.sim.send(command::ToggleRecordCommand());  // restarts the match and records
        game.findHall();
        game.sim.send(command::AttackCommand(gold));
        game.sim.send(command::TrainUnitCommand(-1, rts::test::unitId("worker")));
        const int ticks = SimHarness::secondsToTicks(25.0f);
        game.sim.tick(ticks);
        const auto recorded = game.sim.worldHash();
        const auto earned = game.sim.economy(TeamId::Player).gold;
        game.sim.send(command::ToggleRecordCommand());  // stop + save
        game.sim.send(command::PlayReplayCommand());
        game.sim.tick(ticks);
        expect(game.sim.worldHash() == recorded, "a replay sends the new worker to gather again");
        expect(earned > 500 - rts::core::data::unitStaticDataFor(rts::UnitType::Worker).cost().gold,
               "and the worker had earned something in it");

        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Design doc 14, bug AB: a click counted only within 30px of an element's position, which is
    // where a unit has its feet and a building its door. Heads, roofs and walls did not react.
    void testClicksCountOnThePicture() {
        using rts::core::model::Vector2D;
        SimHarness sim(testMap("sim_hit_in_melee.json"));
        const auto isSelected = [](const rts::core::model::IGameElement& element) {
            return element.state().selected;
        };
        std::shared_ptr<rts::core::model::Unit> warrior, foe;
        std::shared_ptr<rts::core::model::Building> hall, enemyHall;
        {
            const auto lock = sim.world().acquireReadLock();
            warrior = sim.units(TeamId::Player, rts::UnitType::Warrior).front();
            foe = sim.units(TeamId::Enemy, rts::UnitType::Warrior).front();
            hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front();
            enemyHall = sim.buildings(TeamId::Enemy, BuildingType::TownHall).front();
        }
        const auto clickAt = [&sim](const Vector2D& from, const float dx, const float dy) {
            const Vector2D point { from.x + dx, from.y + dy };
            sim.send(command::SelectCommand(point, point));
        };
        for (const auto& [dx, dy] : { std::pair { 0.0f, 0.0f }, { 55.0f, 0.0f }, { -55.0f, -40.0f },
                                      { 0.0f, -80.0f }, { 0.0f, 35.0f } }) {
            clickAt(hall->getPosition(), dx, dy);
            expect(isSelected(*hall), "a click on the town hall selects it (" +
                   std::to_string(dx) + ", " + std::to_string(dy) + ")");
        }
        // Its picture ends at the click box (rts_readability).
        const auto& hallBox = rts::core::data::DataRegistry::global().buildingOrDefault(hall->typeId()).clickBox;
        clickAt(hall->getPosition(), hallBox.halfWidth + 18.0f, 0.0f);
        expect(!isSelected(*hall), "a click beside the town hall does not select it");
        clickAt(warrior->getPosition(), 0.0f, -80.0f);
        expect(isSelected(*warrior), "a click on a warrior's head selects it");

        // The nearer picture wins, whichever position is nearer: this is the foe's shoulder.
        const auto feet = foe->getPosition();
        sim.send(command::AttackCommand(Vector2D { feet.x - 5.0f, feet.y - 55.0f }));
        expect(warrior->getAction() == rts::core::model::ActionType::Attack,
               "a right-click on an enemy's shoulder attacks it");
        const auto roof = enemyHall->getPosition();
        sim.send(command::StopCommand(-1));
        sim.send(command::AttackCommand(Vector2D { roof.x, roof.y - 80.0f }));
        expect(warrior->getAction() == rts::core::model::ActionType::Attack,
               "a right-click on an enemy's roof attacks the building");
    }

    // On maps with 32px or larger tiles the first free tile beside a building lies
    // inside the clearance that movement keeps from structures, so a unit spawned
    // there was blocked on its very first step and stood still for good.
    void testTrainedUnitLeavesBuilding() {
        SimHarness sim(testMap("sim_economy.json"));  // 32px tiles
        const rts::core::model::Vector2D rally { 800.0f, 700.0f };
        rts::core::ecs::EntityId hallId {};
        rts::core::ecs::EntityId firstWorker {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto halls = sim.buildings(TeamId::Player, BuildingType::TownHall);
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            if (halls.empty() || workers.empty()) {
                expect(false, "economy map has a town hall and a worker");
                return;
            }
            hallId = halls.front()->entityId();
            firstWorker = workers.front()->entityId();
        }
        sim.select(hallId);
        sim.send(command::MoveCommand(rally));
        sim.send(command::TrainUnitCommand(-1, rts::test::unitId("worker")));
        const float buildSeconds =
            rts::core::data::unitStaticDataFor(rts::UnitType::Worker).buildTimeSeconds;
        sim.tick(SimHarness::secondsToTicks(buildSeconds + 12.0f));

        const auto lock = sim.world().acquireReadLock();
        float distance = std::numeric_limits<float>::max();
        for (const auto& worker : sim.units(TeamId::Player, rts::UnitType::Worker)) {
            if (worker->entityId() == firstWorker) continue;
            const auto p = worker->getPosition();
            distance = std::hypot(p.x - rally.x, p.y - rally.y);
        }
        expect(distance <= 64.0f, "a trained unit walks from the building to its rally point (" +
               std::to_string(distance) + " px away)");
    }

    // The same deadlock without a building: separate move orders onto one point get
    // no formation slots, so late arrivals must accept a spot next to it.
    void testCrowdedMoveOrdersFinish() {
        SimHarness sim(testMap("sim_melee_vs_building.json"));
        const rts::core::model::Vector2D point { 700.0f, 800.0f };
        std::vector<rts::core::ecs::EntityId> ids;
        {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
                ids.push_back(unit->entityId());
            }
        }
        for (const auto id : ids) {
            sim.select(id);
            sim.send(command::MoveCommand(point));
        }
        sim.tick(SimHarness::secondsToTicks(20.0f));
        expectSettledAround(sim, point, ids.size(), "crowded move");
    }

    // Design doc 14, bug B: the chase stopped exactly on the weapon-range edge, and
    // float rounding could leave the attacker a hair outside it, frozen for good.
    // Sweeps many approach offsets because only some of them round the wrong way.
    void testChaseReachesWeaponRange() {
        using rts::core::model::Unit;
        int frozen = 0;
        constexpr int kApproaches = 400;
        for (int i = 0; i < kApproaches; ++i) {
            Unit attacker(rts::UnitType::Warrior);
            Unit target(rts::UnitType::Worker);
            attacker.setTeamId(TeamId::Player);
            target.setTeamId(TeamId::Enemy);
            attacker.setEntityId({ 1, 1 });
            target.setEntityId({ 2, 1 });
            attacker.setEntityResolver([&target](const rts::core::ecs::EntityId id)
                -> rts::core::model::IGameElement* {
                return id == target.entityId() ? &target : nullptr;
            });
            target.setPosition({ 2003.7f, 1501.3f });
            attacker.setPosition({ 1700.0f + static_cast<float>(i) * 0.73f,
                                   1250.0f - static_cast<float>(i) * 0.41f });
            attacker.attack(&target);
            for (int t = 0; t < SimHarness::secondsToTicks(8.0f) &&
                            target.getHp() >= target.getMaxHp(); ++t) {
                attacker.tick(rts::core::sim::kFixedDeltaSeconds);
            }
            if (target.getHp() >= target.getMaxHp()) ++frozen;
        }
        expect(frozen == 0, "a chasing unit always gets into weapon range (" +
               std::to_string(frozen) + "/" + std::to_string(kApproaches) + " froze)");
    }

    // Weapon range against a building ends at its footprint rectangle, whichever
    // side the attacker comes from (design doc 14, bug C).
    void testWeaponRangeEndsAtFootprintEdge() {
        using rts::core::sim::Fixed;
        constexpr float kHalf = 64.0f;
        const rts::core::model::Vector2D center { 1000.0f, 1000.0f };
        const rts::core::model::Vector2D starts[] {
            { 600.0f, 1000.0f }, { 600.0f, 1050.0f }, { 1000.0f, 1400.0f },
            { 1400.0f, 1400.0f }, { 1500.0f, 700.0f }, { 1037.0f, 500.0f }
        };
        for (const auto& start : starts) {
            rts::core::model::Building hall(BuildingType::TownHall, center, TeamId::Enemy);
            hall.setBodyHalfExtents({ Fixed::fromFloat(kHalf), Fixed::fromFloat(kHalf) });
            hall.setEntityId({ 2, 1 });
            rts::core::model::Unit warrior(rts::UnitType::Warrior);
            warrior.setTeamId(TeamId::Player);
            warrior.setEntityId({ 1, 1 });
            warrior.setEntityResolver([&hall](const rts::core::ecs::EntityId id)
                -> rts::core::model::IGameElement* {
                return id == hall.entityId() ? &hall : nullptr;
            });
            warrior.setPosition(start);
            warrior.attack(&hall);
            for (int t = 0; t < SimHarness::secondsToTicks(8.0f) && hall.getHp() >= hall.getMaxHp(); ++t) {
                warrior.tick(rts::core::sim::kFixedDeltaSeconds);
            }
            const auto p = warrior.getPosition();
            const float gap = std::hypot(std::max(std::abs(p.x - center.x) - kHalf, 0.0f),
                                         std::max(std::abs(p.y - center.y) - kHalf, 0.0f));
            const float range = warrior.getAttackRange();
            expect(hall.getHp() < hall.getMaxHp() && gap <= range && gap >= range - 5.0f,
                   "a warrior hits a building from its weapon range off the wall (" +
                   std::to_string(gap) + " px, range " + std::to_string(range) + ")");
        }
    }

    // Six warriors run at the same corner of a Town Hall. The ones stuck behind the
    // first arrivals must walk around them to a free stretch of wall.
    void testMeleeReachesBuilding() {
        SimHarness sim(testMap("sim_melee_vs_building.json"));
        rts::core::ecs::EntityId hallId {};
        rts::core::model::Vector2D hallPos {};
        float startHp = 0.0f;
        {
            const auto lock = sim.world().acquireReadLock();
            const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
            if (halls.empty()) {
                expect(false, "melee map has the enemy hall");
                return;
            }
            hallId = halls.front()->entityId();
            hallPos = halls.front()->getPosition();
            startHp = halls.front()->getHp();
        }
        sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1080.0f }));
        sim.send(command::AttackCommand(hallPos, false, hallId));

        // Let the group arrive, then measure damage over a fixed window.
        sim.tick(SimHarness::secondsToTicks(10.0f));
        float hpBefore = startHp;
        {
            const auto lock = sim.world().acquireReadLock();
            const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
            hpBefore = halls.empty() ? 0.0f : halls.front()->getHp();
        }
        constexpr float windowSeconds = 10.0f;  // ends well before the hall falls
        sim.tick(SimHarness::secondsToTicks(windowSeconds));

        const auto lock = sim.world().acquireReadLock();
        const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
        const float hpAfter = halls.empty() ? 0.0f : halls.front()->getHp();
        const auto warrior = rts::core::data::unitStaticDataFor(rts::UnitType::Warrior);
        const float perWarriorDps = warrior.attackDamage *
            rts::core::data::damageMultiplier(warrior.weaponType, rts::core::data::ArmorType::Fortified) /
            warrior.attackCooldown;
        const float attackers = (hpBefore - hpAfter) / windowSeconds / perWarriorDps;
        std::cout << "[rts_sim_scenarios] melee vs Town Hall: ~" << attackers
                  << " of 6 warriors deal damage\n";
        // Attack cycles round up to whole ticks, so six attackers measure a bit below 6.
        expect(attackers >= 5.2f, "all six warriors reach the Town Hall (~" +
               std::to_string(attackers) + " deal damage)");
    }

    rts::core::app::MatchConfig siegeConfig(const char* map, const std::string& saveDir) {
        rts::core::app::MatchConfig config;
        config.mapPath = testMap(map);
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = saveDir;
        return config;
    }

    void orderSiegeAroundBarracks(SimHarness& sim) {
        rts::core::ecs::EntityId hallId {};
        {
            const auto lock = sim.world().acquireReadLock();
            hallId = sim.buildings(TeamId::Enemy, BuildingType::TownHall).front()->entityId();
        }
        sim.send(command::SelectCommand({ 700.0f, 880.0f }, { 820.0f, 1140.0f }));
        sim.send(command::AttackCommand({ 1408.0f, 1008.0f }, false, hallId));
    }

    // An attack order survives a building standing in the way of the straight chase.
    void testAttackOrderGoesAroundABuilding() {
        SimHarness sim(siegeConfig("sim_siege_detour.json", {}));
        orderSiegeAroundBarracks(sim);
        int dropped = 0;
        for (int t = 0; t < SimHarness::secondsToTicks(20.0f); ++t) {
            sim.tick();
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
                dropped += unit->getAction() != rts::core::model::ActionType::Attack ? 1 : 0;
            }
        }
        expect(dropped == 0, "warriors keep their attack order around a building (" +
               std::to_string(dropped) + " unit-ticks without it)");
        const auto lock = sim.world().acquireReadLock();
        int hitting = 0;
        for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
            hitting += unit->getAnimationAction() == rts::core::model::ActionType::Attack ? 1 : 0;
        }
        expect(hitting == 4, "all four warriors get past the building and attack (" +
               std::to_string(hitting) + "/4)");
    }

    // Saving while a unit walks an attack route must not change what happens next.
    void checkSaveLoadKeepsAttackRoute(const char* map, const std::string& obstacle,
                                       const std::function<void(SimHarness&)>& order) {
        const auto anyRoute = [](SimHarness& sim) {
            const auto units = sim.units(TeamId::Player, rts::UnitType::Warrior);
            return std::any_of(units.begin(), units.end(),
                               [](const auto& unit) { return unit->hasAttackRoute(); });
        };
        const auto saveDir = tempSaveDir("attack_route");
        SimHarness reference(siegeConfig(map, saveDir));
        SimHarness loaded(siegeConfig(map, saveDir));
        for (auto* sim : { &reference, &loaded }) {
            order(*sim);
            expect(sim->tickUntil([&] { return anyRoute(*sim); }, SimHarness::secondsToTicks(15.0f)),
                   "a warrior takes an attack route around " + obstacle);
        }
        loaded.send(command::SaveGameCommand());
        loaded.send(command::LoadGameCommand());
        {
            const auto lock = loaded.world().acquireReadLock();
            expect(anyRoute(loaded), "loading restores the attack route around " + obstacle);
        }
        for (auto* sim : { &reference, &loaded }) {
            sim->tick(SimHarness::secondsToTicks(10.0f));
        }
        expect(loaded.worldHash() == reference.worldHash(),
               "save/load on an attack route around " + obstacle + " continues exactly like an uninterrupted run");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // sim_chase_lake.json: see the "_comment" of the map for what is where.
    std::vector<rts::core::ecs::EntityId> warriorsWithin(
        SimHarness& sim, const rts::core::model::Vector2D& low, const rts::core::model::Vector2D& high) {
        std::vector<rts::core::ecs::EntityId> ids;
        for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
            const auto p = unit->getPosition();
            if (p.x >= low.x && p.x <= high.x && p.y >= low.y && p.y <= high.y) {
                ids.push_back(unit->entityId());
            }
        }
        return ids;
    }

    int unitsInWater(SimHarness& sim, const rts::UnitType type) {
        const auto& world = sim.world();
        const auto units = sim.units(TeamId::Player, type);
        return static_cast<int>(std::count_if(units.begin(), units.end(), [&](const auto& unit) {
            const auto cell = world.gridTransform().worldToGrid(unit->getPosition());
            return world.isTileBlocked(cell.x, cell.y);
        }));
    }

    int warriorsInWater(SimHarness& sim) {
        return unitsInWater(sim, rts::UnitType::Warrior);
    }

    int warriorsWithAttackOrder(SimHarness& sim) {
        const auto warriors = sim.units(TeamId::Player, rts::UnitType::Warrior);
        return static_cast<int>(std::count_if(warriors.begin(), warriors.end(), [](const auto& unit) {
            return unit->getAction() == rts::core::model::ActionType::Attack;
        }));
    }

    std::shared_ptr<rts::core::model::Unit> enemyWorkerNear(SimHarness& sim, const float x) {
        for (const auto& worker : sim.units(TeamId::Enemy, rts::UnitType::Worker)) {
            if (std::abs(worker->getPosition().x - x) < 100.0f) {
                return worker;
            }
        }
        return nullptr;
    }

    // The four warriors west of the lake attack the worker (or barracks) east of it.
    void orderAttackAcrossLake(SimHarness& sim, const bool onBarracks) {
        rts::core::model::Vector2D position {};
        rts::core::ecs::EntityId targetId {};
        {
            const auto lock = sim.world().acquireReadLock();
            const std::shared_ptr<rts::core::model::IGameElement> target = onBarracks
                ? std::shared_ptr<rts::core::model::IGameElement>(
                      sim.buildings(TeamId::Enemy, BuildingType::Barracks).front())
                : enemyWorkerNear(sim, 1120.0f);
            position = target->getPosition();
            targetId = target->entityId();
        }
        sim.send(command::SelectCommand({ 700.0f, 640.0f }, { 780.0f, 900.0f }));
        sim.send(command::AttackCommand(position, false, targetId));
    }

    // Chasing is a straight walk, and used to lead right through water and walls.
    void testAttackersWalkAroundTerrain() {
        for (const bool onBarracks : { false, true }) {
            const std::string target = onBarracks ? "the barracks" : "the worker";
            SimHarness sim(testMap("sim_chase_lake.json"));
            orderAttackAcrossLake(sim, onBarracks);
            int inWater = 0;
            const bool hit = sim.tickUntil([&] {
                inWater += warriorsInWater(sim);
                if (!onBarracks) {
                    return enemyWorkerNear(sim, 1120.0f) == nullptr;
                }
                const auto barracks = sim.buildings(TeamId::Enemy, BuildingType::Barracks);
                return barracks.empty() || barracks.front()->getHp() < barracks.front()->getMaxHp();
            }, SimHarness::secondsToTicks(25.0f));
            expect(inWater == 0, "warriors attacking " + target + " behind the lake stay out of the water (" +
                   std::to_string(inWater) + " unit-ticks inside)");
            expect(hit, "warriors get around the lake to " + target);
        }
    }

    // An attacker that ran into a building or a row of friends used to trade its order for a
    // plain move, or to push for good.
    void testAttackerWalksAroundObstacles() {
        for (const auto& [obstacle, y] : { std::pair { "a barracks", 800.0f }, std::pair { "a row of friends", 1500.0f } }) {
            SimHarness sim(testMap("sim_chase_obstacles.json"));
            const auto worker = [&sim, y]() -> std::shared_ptr<rts::core::model::Unit> {
                for (const auto& unit : sim.units(TeamId::Enemy, rts::UnitType::Worker)) {
                    if (std::abs(unit->getPosition().y - y) < 100.0f) return unit;
                }
                return nullptr;
            };
            rts::core::ecs::EntityId targetId {};
            rts::core::model::Vector2D position {};
            {
                const auto lock = sim.world().acquireReadLock();
                targetId = worker()->entityId();
                position = worker()->getPosition();
            }
            sim.send(command::SelectCommand({ 360.0f, y - 40.0f }, { 440.0f, y + 40.0f }));
            sim.send(command::AttackCommand(position, false, targetId));
            int withoutOrder = 0;
            const bool killed = sim.tickUntil([&] {
                if (!worker()) return true;
                withoutOrder += warriorsWithAttackOrder(sim) == 0;
                return false;
            }, SimHarness::secondsToTicks(20.0f));
            expect(killed, std::string("a warrior gets around ") + obstacle + " to the worker behind it");
            expect(withoutOrder == 0, std::string("it keeps its order on the way around ") + obstacle + " (" +
                   std::to_string(withoutOrder) + " ticks without)");
        }
    }

    // A target nobody can walk to: the attackers go as far as the shore and let go,
    // instead of wading in or pushing against the shore forever.
    void testUnreachableTargetEndsAtTheShore() {
        SimHarness sim(testMap("sim_chase_lake.json"));
        rts::core::ecs::EntityId targetId {};
        {
            const auto lock = sim.world().acquireReadLock();
            targetId = enemyWorkerNear(sim, 400.0f)->entityId();
        }
        sim.send(command::SelectCommand({ 700.0f, 640.0f }, { 780.0f, 900.0f }));
        sim.send(command::AttackCommand({ 400.0f, 1424.0f }, false, targetId));
        int inWater = 0;
        for (int t = 0; t < SimHarness::secondsToTicks(20.0f); ++t) {
            sim.tick();
            const auto lock = sim.world().acquireReadLock();
            inWater += warriorsInWater(sim);
        }
        const auto lock = sim.world().acquireReadLock();
        expect(inWater == 0, "warriors stay out of the moat (" + std::to_string(inWater) + " unit-ticks inside)");
        expect(warriorsWithAttackOrder(sim) == 0, "warriors let go of a target they cannot reach");
        // The moat covers x 256-544 and y 1280-1568.
        const auto atShore = warriorsWithin(sim, { 100.0f, 1120.0f }, { 690.0f, 1730.0f });
        expect(atShore.size() == 4, "warriors walk up to the moat before giving up (" +
               std::to_string(atShore.size()) + "/4)");
    }

    // An army on attack-move passes an enemy that is close by, but far to walk to.
    void testAttackMoveIgnoresEnemyAcrossTheLake() {
        SimHarness sim(testMap("sim_chase_lake.json"));
        sim.send(command::SelectCommand({ 900.0f, 260.0f }, { 960.0f, 400.0f }));
        sim.send(command::AttackMoveCommand(-1, { 930.0f, 1300.0f }));
        int inWater = 0;
        int attacking = 0;
        const bool arrived = sim.tickUntil([&] {
            inWater += warriorsInWater(sim);
            attacking += warriorsWithAttackOrder(sim);
            return warriorsWithin(sim, { 850.0f, 1220.0f }, { 1010.0f, 1380.0f }).size() == 2;
        }, SimHarness::secondsToTicks(20.0f));
        expect(arrived, "attack-moving warriors reach their destination past the lake");
        expect(inWater == 0 && attacking == 0, "they ignore the worker across the lake (" +
               std::to_string(attacking) + " unit-ticks attacking, " + std::to_string(inWater) + " in the water)");
    }

    // A group squeezing past the corner of a lake pushes some units toward the water.
    // Those have to slide along the shore, or they block everyone behind them.
    void testGroupPassesALakeCorner() {
        SimHarness sim(testMap("sim_lake_corner.json"));
        sim.send(command::SelectCommand({ 700.0f, 500.0f }, { 950.0f, 1100.0f }));
        sim.send(command::MoveCommand({ 1500.0f, 800.0f }));
        int inWater = 0;
        std::size_t across = 0;
        sim.tickUntil([&] {
            inWater += warriorsInWater(sim);
            across = std::max(across, warriorsWithin(sim, { 1110.0f, 0.0f }, { 2048.0f, 2048.0f }).size());
            return across == 12;
        }, SimHarness::secondsToTicks(20.0f));
        expect(across == 12, "a group of twelve gets around the lake (" + std::to_string(across) + "/12)");
        expect(inWater == 0, "nobody is pushed into the lake (" + std::to_string(inWater) + " unit-ticks inside)");
    }

    // Every tile from `low` to `high`, both included.
    std::vector<rts::core::path::GridPos> tilesBetween(const rts::core::path::GridPos low,
                                                       const rts::core::path::GridPos high) {
        std::vector<rts::core::path::GridPos> tiles;
        for (int y = low.y; y <= high.y; ++y) {
            for (int x = low.x; x <= high.x; ++x) {
                tiles.push_back({ x, y });
            }
        }
        return tiles;
    }

    // Path searches gave up after 20,000 tiles, and then one was started for each of the
    // 288 tiles around the goal: the game stood still for seconds, and so did the unit.
    void testFarMoveOrders() {
        struct Case {
            std::string label;
            std::size_t warrior;  // 0 at (1900, 2048), 1 at (400, 3200), west of the town hall
            std::vector<rts::core::path::GridPos> blocked;
            rts::core::model::Vector2D target;
            float endsWithin;  // of the target
        };
        // Tiles are 16 px.
        auto moat = tilesBetween({ 170, 60 }, { 199, 89 });
        std::erase_if(moat, [](const auto& tile) {
            return tile.x >= 180 && tile.x <= 189 && tile.y >= 70 && tile.y <= 79;
        });
        // The town hall fills the only gap of this one.
        auto gate = tilesBetween({ 48, 0 }, { 51, 255 });
        std::erase_if(gate, [](const auto& tile) { return tile.y >= 198 && tile.y <= 201; });
        const std::vector<Case> cases {
            { "behind a long wall", 0, tilesBetween({ 124, 4 }, { 127, 251 }), { 2200.0f, 2048.0f }, 2.0f },
            { "on an island", 0, moat, { 2960.0f, 1200.0f }, 260.0f },
            { "in the middle of a lake", 0, tilesBetween({ 170, 60 }, { 199, 89 }), { 2960.0f, 1200.0f }, 260.0f },
            { "behind the town hall", 1, gate, { 1000.0f, 3200.0f }, 300.0f }
        };
        for (const auto& c : cases) {
            SimHarness sim(testMap("sim_far_orders.json"));
            std::shared_ptr<rts::core::model::Unit> warrior;
            {
                const auto lock = sim.world().acquireWriteLock();
                sim.world().blockTiles(c.blocked);
                warrior = sim.units(TeamId::Player, rts::UnitType::Warrior).at(c.warrior);
            }
            sim.select(warrior->entityId());
            sim.send(command::MoveCommand(c.target));

            const auto begin = std::chrono::steady_clock::now();
            sim.tick();
            const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin);
            // Milliseconds now, seconds before; the limit only has to tell those apart.
            expect(elapsed.count() < 1.0, "a move order to a spot " + c.label + " does not stall the game (" +
                   std::to_string(elapsed.count()) + " s)");

            const bool stopped = sim.tickUntil([&] {
                return warrior->getAction() == rts::core::model::ActionType::Idle;
            }, SimHarness::secondsToTicks(60.0f));
            const auto p = warrior->getPosition();
            const float distance = std::hypot(p.x - c.target.x, p.y - c.target.y);
            expect(stopped && distance <= c.endsWithin, "a unit ordered to a spot " + c.label +
                   " gets as close as it can (" + std::to_string(distance) + " px away)");

            sim.send(command::MoveCommand(c.target));
            sim.tick(SimHarness::secondsToTicks(1.0f));
            const auto q = warrior->getPosition();
            expect(std::hypot(p.x - q.x, p.y - q.y) < 2.0f,
                   "the same order again leaves the unit " + c.label + " where it is");
        }
    }

    // All four sides of a building are equally near to its middle.
    void testMoveOntoBuildingEndsOnTheNearSide() {
        SimHarness sim(testMap("sim_far_orders.json"));
        const rts::core::model::Vector2D hall { 800.0f, 3200.0f };
        std::vector<std::shared_ptr<rts::core::model::Unit>> warriors;
        {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
                if (unit->getPosition().y > 3000.0f) warriors.push_back(unit);
            }
        }
        expect(warriors.size() == 2, "two warriors stand beside the town hall");
        for (const auto& warrior : warriors) {
            sim.select(warrior->entityId());
            sim.send(command::MoveCommand(hall));
        }
        sim.tick(SimHarness::secondsToTicks(10.0f));
        const auto lock = sim.world().acquireReadLock();
        for (const auto& warrior : warriors) {
            const bool west = warrior->entityId() == warriors.front()->entityId();
            const auto p = warrior->getPosition();
            expect(std::abs(p.y - hall.y) < 40.0f && (west ? p.x < hall.x : p.x > hall.x) &&
                       std::abs(p.x - hall.x) < 160.0f,
                   std::string("a warrior sent onto a building from the ") + (west ? "west" : "east") +
                       " stops on that side (" + std::to_string(p.x) + ", " + std::to_string(p.y) + ")");
        }
    }

    // On large tiles a unit in the middle of a group has a neighbour on every tile around
    // it. Its order used to fail right away, though the neighbours were leaving as well.
    void testShutInUnitsFollowTheirOrder() {
        SimHarness sim(testMap("sim_shut_in.json"));
        const rts::core::model::Vector2D target { 1500.0f, 600.0f };
        sim.send(command::SelectCommand({ 400.0f, 400.0f }, { 700.0f, 700.0f }));
        sim.send(command::MoveCommand(target));
        std::size_t arrived = 0;
        sim.tickUntil([&] {
            arrived = warriorsWithin(sim, { target.x - 200.0f, target.y - 200.0f },
                                     { target.x + 200.0f, target.y + 200.0f }).size();
            return arrived == 9;
        }, SimHarness::secondsToTicks(25.0f));
        expect(arrived == 9, "every unit of a dense group follows a move order (" +
               std::to_string(arrived) + "/9)");
    }

    // sim_full_ways.json: see the "_comment" of the map for what is where.
    std::shared_ptr<rts::core::model::Unit> orderWarriorAt(
        SimHarness& sim, const rts::core::model::Vector2D& from, const rts::core::model::Vector2D& to) {
        sim.send(command::SelectCommand({ from.x - 20.0f, from.y - 20.0f }, { from.x + 20.0f, from.y + 20.0f }));
        sim.send(command::MoveCommand(to));
        const auto lock = sim.world().acquireReadLock();
        for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
            if (std::hypot(unit->getPosition().x - from.x, unit->getPosition().y - from.y) < 20.0f) {
                return unit;
            }
        }
        return nullptr;
    }

    bool isMoving(const rts::core::model::Unit& unit) {
        return unit.getAction() == rts::core::model::ActionType::Move;
    }

    // Design doc 14, bug T: units at the back of a big group are farther from their own
    // spots than "near enough to have arrived". Those pushed against the others forever.
    void testLastInAFullDeadEndStops() {
        SimHarness sim(testMap("sim_full_ways.json"));
        const rts::core::model::Vector2D spot { 1184.0f, 544.0f };
        const auto last = orderWarriorAt(sim, { 224.0f, 544.0f }, spot);
        expect(last != nullptr, "the map has a warrior west of the dead end");
        if (!last) return;
        sim.tick(SimHarness::secondsToTicks(1.0f));
        const bool stopped = sim.tickUntil([&] { return !isMoving(*last); }, SimHarness::secondsToTicks(12.0f));
        const float away = spot.x - last->getPosition().x;
        expect(stopped, "a unit stops behind the crowd that fills the way to its spot");
        expect(away > 256.0f && away < 620.0f,
               "it stops at the end of the crowd (" + std::to_string(away) + " px from its spot)");
    }

    // The other side of that rule: one friend in a pass is no crowd to join.
    void testFriendInAPassDoesNotEndTheOrder() {
        SimHarness sim(testMap("sim_full_ways.json"));
        const auto unit = orderWarriorAt(sim, { 800.0f, 1568.0f }, { 1900.0f, 1568.0f });
        expect(unit != nullptr, "the map has a warrior west of the pass");
        if (!unit) return;
        sim.tick(SimHarness::secondsToTicks(18.0f));
        expect(isMoving(*unit) && unit->getPosition().x < 1376.0f,
               "a unit keeps its order while a friend stands in the pass (at x " +
               std::to_string(unit->getPosition().x) + ")");
        orderWarriorAt(sim, { 1376.0f, 1568.0f }, { 1700.0f, 1200.0f });
        sim.tick(SimHarness::secondsToTicks(12.0f));
        expect(!isMoving(*unit) && unit->getPosition().x > 1880.0f,
               "it goes on once the friend is out of the way (at x " +
               std::to_string(unit->getPosition().x) + ")");
    }

    // Design doc 14, bug J: paths saw a standing unit as one tile, so they led through gaps
    // that no body fits through, and a row of friends stopped everyone behind it for good.
    // sim_standing_units.json: see the "_comment" of the map for what is where.
    void testUnitsWalkAroundStandingFriends() {
        struct Case { const char* what; rts::core::model::Vector2D from, to; float seconds; };
        for (const Case& c : {
                 Case { "a gap too narrow for it", { 200.0f, 296.0f }, { 1000.0f, 296.0f }, 12.0f },
                 Case { "a row of eight", { 196.0f, 904.0f }, { 1000.0f, 904.0f }, 14.0f },
                 Case { "a friend standing in a pass", { 500.0f, 1682.0f }, { 1100.0f, 1682.0f }, 18.0f } }) {
            SimHarness sim(testMap("sim_standing_units.json"));
            const auto unit = orderWarriorAt(sim, c.from, c.to);
            expect(unit != nullptr, std::string("the map has a warrior to send past ") + c.what);
            if (!unit) continue;
            sim.tick(SimHarness::secondsToTicks(c.seconds));
            const auto end = unit->getPosition();
            expect(!isMoving(*unit) && std::hypot(end.x - c.to.x, end.y - c.to.y) < 20.0f,
                   std::string("a unit gets past ") + c.what + " (at " + std::to_string(end.x) + ", " +
                   std::to_string(end.y) + ")");
        }
    }

    // A place that a standing friend's body covers in part is taken, not only its own tile.
    void testMoveNextToAFriendLeavesItAlone() {
        SimHarness sim(testMap("sim_standing_units.json"));
        const rts::core::model::Vector2D friendAt { 596.0f, 241.0f };
        const auto unit = orderWarriorAt(sim, { 200.0f, 296.0f }, { friendAt.x - 40.0f, friendAt.y });
        expect(unit != nullptr, "the map has a warrior west of the two");
        if (!unit) return;
        const auto distanceToFriend = [&friendAt](const rts::core::model::Vector2D& p) {
            return std::hypot(p.x - friendAt.x, p.y - friendAt.y);
        };
        sim.tick(5);
        const float planned = distanceToFriend(unit->finalTargetWorld());
        expect(isMoving(*unit) && planned >= 56.0f && planned < 90.0f,
               "a unit heads for room next to a friend, not into it (" + std::to_string(planned) + " px)");
        sim.tick(SimHarness::secondsToTicks(8.0f));
        const float end = distanceToFriend(unit->getPosition());
        expect(!isMoving(*unit) && std::abs(end - planned) < 10.0f,
               "it gets there (" + std::to_string(end) + " px)");
    }

    // Paths are planned a few per tick, so most of a group still stands when the first of
    // them get theirs. That must not send those on a detour around their own group.
    void testGroupDoesNotWalkAroundItself() {
        SimHarness sim(testMap("sim_standing_units.json"));
        sim.send(command::SelectCommand({ 1380.0f, 280.0f }, { 1600.0f, 500.0f }));
        sim.send(command::MoveCommand({ 1490.0f, 1100.0f }));
        sim.tick(5);
        const auto lock = sim.world().acquireReadLock();
        int leaving = 0;
        float farthest = 0.0f;
        for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
            if (!isMoving(*unit)) continue;
            ++leaving;
            const float from = unit->getPosition().x;
            const float to = unit->finalTargetWorld().x;
            for (const auto& cell : unit->runtimeState().gridPath) {
                const float x = sim.world().gridTransform().gridToWorldCenter(cell).x;
                farthest = std::max({ farthest, std::min(from, to) - x, x - std::max(from, to) });
            }
        }
        expect(leaving == 16, "all of the block is on its way (" + std::to_string(leaving) + "/16)");
        expect(farthest < 32.0f, "nobody walks around units that leave with it (" +
               std::to_string(farthest) + " px off the straight way)");
    }

    // sim_make_way.json: the 24 around the middle of the block and where they stood at first.
    struct Bystander { std::shared_ptr<rts::core::model::Unit> unit; rts::core::model::Vector2D post; };

    const rts::core::model::Vector2D kMiddleOfTheBlock { 700.0f, 600.0f };

    std::vector<Bystander> aroundTheMiddle(SimHarness& sim) {
        std::vector<Bystander> others;
        const auto lock = sim.world().acquireReadLock();
        for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
            const auto at = unit->getPosition();
            if (at.y < 1000.0f && std::hypot(at.x - kMiddleOfTheBlock.x, at.y - kMiddleOfTheBlock.y) > 20.0f) {
                others.push_back({ unit, at });
            }
        }
        return others;
    }

    float farthestFromPost(const std::vector<Bystander>& others) {
        float farthest = 0.0f;
        for (const auto& [unit, post] : others) {
            const auto at = unit->getPosition();
            farthest = std::max(farthest, std::hypot(at.x - post.x, at.y - post.y));
        }
        return farthest;
    }

    // Design doc 14, bug U: nobody made room for a friend, so a unit in the middle of a dense
    // group never got out of it.
    void testIdleUnitsMakeWayForAFriend() {
        SimHarness sim(testMap("sim_make_way.json"));
        const auto others = aroundTheMiddle(sim);
        const rts::core::model::Vector2D target { 1200.0f, 600.0f };
        const auto walker = orderWarriorAt(sim, kMiddleOfTheBlock, target);
        expect(walker != nullptr && others.size() == 24, "the map has a block of 25 warriors");
        if (!walker) return;
        sim.tick(SimHarness::secondsToTicks(12.0f));
        const auto end = walker->getPosition();
        expect(!isMoving(*walker) && std::hypot(end.x - target.x, end.y - target.y) < 20.0f,
               "a unit gets out of the middle of a group (at " + std::to_string(end.x) + ", " +
               std::to_string(end.y) + ")");
        expect(farthestFromPost(others) < 8.0f, "those who made room go back to their places (" +
               std::to_string(farthestFromPost(others)) + " px off)");
        expect(std::none_of(others.begin(), others.end(), [](const Bystander& other) {
                   return other.unit->getAction() != rts::core::model::ActionType::Idle ||
                          other.unit->isAwayFromPost();
               }), "and they are idle again");
    }

    struct HoldFire {
        float damage = 0.0f;
        int firstHitTick = 0;
        int ticksWithArrows = 0;
        float moved = 0.0f;
    };

    // One unit of `sim_hold_fire.json` hits the two barracks next to it, on hold or on order.
    // With `restless`, its target changes every tick, as in a melee.
    HoldFire hitBarracks(const rts::UnitType type, const bool onHold, const bool restless = false) {
        SimHarness sim(testMap("sim_hold_fire.json"));
        std::shared_ptr<rts::core::model::Unit> attacker;
        std::vector<std::shared_ptr<rts::core::model::Building>> barracks;
        rts::core::model::Vector2D post {};
        const auto totalHp = [&barracks] { return barracks[0]->getHp() + barracks[1]->getHp(); };
        {
            const auto lock = sim.world().acquireWriteLock();
            attacker = sim.units(TeamId::Player, type).front();
            barracks = sim.buildings(TeamId::Enemy, rts::core::model::BuildingType::Barracks);
            // The rest of the army would join in on its own.
            for (const auto& other : sim.all<rts::core::model::Unit>()) {
                if (other != attacker) other->takeDamage(1000.0f, nullptr);
            }
            post = attacker->getPosition();
            if (onHold) {
                attacker->holdPosition();
            } else {
                attacker->attack(barracks[0].get());
            }
        }
        HoldFire result;
        const float fullHp = totalHp();
        for (int t = 1; t <= SimHarness::secondsToTicks(10.0f); ++t) {
            if (restless) {
                const auto lock = sim.world().acquireWriteLock();
                attacker->holdEngage(barracks[t % 2].get());
            }
            sim.tick();
            const auto lock = sim.world().acquireReadLock();
            result.ticksWithArrows += !sim.world().projectiles().empty();
            if (result.firstHitTick == 0 && totalHp() < fullHp) result.firstHitTick = t;
        }
        result.damage = fullHp - totalHp();
        const auto end = attacker->getPosition();
        result.moved = std::hypot(end.x - post.x, end.y - post.y);
        return result;
    }

    // Design doc 14, bug D: units on hold hit at once and without a projectile.
    void testUnitsOnHoldAttackLikeOnOrder() {
        for (const auto type : { rts::UnitType::Archer, rts::UnitType::Warrior }) {
            const std::string name = type == rts::UnitType::Archer ? "an archer" : "a warrior";
            const HoldFire order = hitBarracks(type, false);
            const HoldFire hold = hitBarracks(type, true);
            expect(order.damage > 0.0f && order.moved == 0.0f, name + " starts in range of the barracks");
            expect(hold.moved == 0.0f, name + " on hold stays where it is");
            expect(hold.damage == order.damage, name + " deals the same damage on hold (" +
                   std::to_string(hold.damage) + " against " + std::to_string(order.damage) + ")");
            // Units on hold pick their target a tick later than an order names it.
            expect(std::abs(hold.firstHitTick - order.firstHitTick) <= 1, name +
                   " on hold takes as long for the first hit (tick " + std::to_string(hold.firstHitTick) +
                   " against " + std::to_string(order.firstHitTick) + ")");
            expect((hold.ticksWithArrows > 0) == (type == rts::UnitType::Archer),
                   name + " on hold shoots arrows only if it does so otherwise");
            const HoldFire restless = hitBarracks(type, true, true);
            expect(restless.damage == hold.damage, name + " loses no time when its target keeps changing (" +
                   std::to_string(restless.damage) + " against " + std::to_string(hold.damage) + ")");
        }
    }

    // Design doc 14, bug AC: the straight way counted as clear although the wall kept the unit
    // from walking it, so the unit gave up every route around the corner and stood still.
    void testUnitAtAWallReachesItsTarget() {
        SimHarness sim(testMap("sim_wall_corner.json"));
        std::shared_ptr<rts::core::model::Unit> warrior, foe;
        {
            const auto lock = sim.world().acquireWriteLock();
            warrior = sim.units(TeamId::Player, rts::UnitType::Warrior).front();
            foe = sim.units(TeamId::Enemy, rts::UnitType::Worker).front();
            warrior->attack(foe.get());
        }
        expect(sim.tickUntil([&] { return foe->getHp() < foe->getMaxHp(); }, SimHarness::secondsToTicks(3.0f)),
               "a unit at a wall hits the enemy around the corner (stands " +
               std::to_string(warrior->distanceToBody(*foe).toFloat()) + " px away)");
    }

    // One archer of `sim_shot_from_afar.json` shoots the warrior 260 px to its west, which is too
    // short-sighted to notice it on its own. Everyone else is gone.
    struct ShotFromAfar {
        // The archer shoots from 260 px, and the warrior lives long enough to get there. Neither
        // is so in the game: these checks are about who goes after whom, not about the balance.
        ChangedData shortSighted {
            "units.json", R"({ "units": [ { "id": "warrior", "acquisitionRange": 220, "maxHp": 120, "moveSpeed": 120 },
                                          { "id": "archer", "attackRange": 286, "attackDamage": 9 } ] })" };
        SimHarness sim;
        std::shared_ptr<rts::core::model::Unit> warrior;
        std::shared_ptr<rts::core::model::Unit> archer;
        rts::core::model::Vector2D post;

        explicit ShotFromAfar(const rts::core::model::Vector2D warriorAt, const std::string& saveDir = {})
            : sim(config(saveDir)), post(warriorAt) {
            const auto lock = sim.world().acquireWriteLock();
            for (const auto& unit : sim.all<rts::core::model::Unit>()) {
                const auto at = unit->getPosition();
                if (at.y != warriorAt.y) {
                    unit->takeDamage(1000.0f, nullptr);
                } else {
                    (at.x == warriorAt.x ? warrior : archer) = unit;
                }
            }
            archer->attack(warrior.get());
        }

        static rts::core::app::MatchConfig config(const std::string& saveDir) {
            rts::core::app::MatchConfig config;
            config.mapPath = testMap("sim_shot_from_afar.json");
            config.enemyAiPassive = true;
            config.recordReplay = false;
            config.saveDirectory = saveDir;
            return config;
        }

        bool isHit() const { return warrior->getHp() < warrior->getMaxHp(); }
        bool isArcherDead() const { return archer->getAction() == rts::core::model::ActionType::Dead; }
        // True when the warrior kills the archer in time.
        bool fightsBack() {
            return sim.tickUntil([this] { return isArcherDead(); }, SimHarness::secondsToTicks(12.0f));
        }
        float distanceFrom(const rts::core::model::Vector2D& point) const {
            const auto at = warrior->getPosition();
            return std::hypot(at.x - point.x, at.y - point.y);
        }
    };

    // Design doc 14, bug G: how far away a unit noticed an enemy depended on the tile size of the
    // map, 220 px on 16 px tiles and 512 px on 64 px tiles. The data says 320 px.
    void testUnitsNoticeEnemiesAtTheSameDistance() {
        const auto dir = tempSaveDir("notice");
        const auto notices = [&dir](const int tileSize, const int distance, const bool attackMoves) {
            const auto path = (std::filesystem::path(dir) / "map.json").string();
            const auto size = std::to_string(2048 / tileSize);
            std::ofstream(path) << R"({ "width": )" << size << R"(, "height": )" << size << R"(, "tileSize": )"
                                << tileSize << R"(, "resources": [], "buildings": [
                { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
                { "type": "town_hall", "team": "enemy", "x": 1792, "y": 1792 } ], "units": [
                { "type": "warrior", "team": "player", "x": 600, "y": 1000 },
                { "type": "worker", "team": "enemy", "x": )" << 600 + distance << R"(, "y": 1000 } ] })";
            SimHarness sim(path);
            std::shared_ptr<rts::core::model::Unit> warrior;
            {
                const auto lock = sim.world().acquireWriteLock();
                warrior = sim.units(TeamId::Player, rts::UnitType::Warrior).front();
                if (attackMoves) {
                    warrior->attackMove({ 600.0f, 1300.0f });
                }
            }
            sim.tick(1);
            return warrior->getAction() == rts::core::model::ActionType::Attack;
        };
        for (const int tileSize : { 16, 32, 64 }) {
            for (const bool attackMoves : { false, true }) {
                const std::string name = std::string(attackMoves ? "a unit on attack-move" : "an idle unit") +
                    " on " + std::to_string(tileSize) + " px tiles";
                expect(notices(tileSize, 310, attackMoves), name + " notices an enemy 310 px away");
                expect(!notices(tileSize, 330, attackMoves), name + " ignores an enemy 330 px away");
            }
        }
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    // A player unit next to, or within bowshot of, an enemy worker on its left, and what the
    // screen shows of it. Neither ever walks, so only the fight can turn the unit around.
    class WatchedFight {
    public:
        WatchedFight(const std::string& unitType, const int distance) : m_sim(makeMap(unitType, distance)) {
            const auto lock = m_sim.world().acquireWriteLock();
            unit = m_sim.all<rts::core::model::Unit>([](const auto& u) { return u.getTeamId() == TeamId::Player; }).front();
            victim = m_sim.all<rts::core::model::Unit>([](const auto& u) { return u.getTeamId() == TeamId::Enemy; }).front();
            victim->holdPosition();  // or it leaves for work
            unit->attack(victim.get());  // workers do not start a fight themselves
            m_view = std::make_unique<rts::core::viewmodel::UnitViewModel>(unit);
        }

        // One tick, and the unit's sprite halfway to the next one.
        rts::core::render::DrawSprite next() {
            m_sim.tick();
            const auto lock = m_sim.world().acquireReadLock();
            m_view->update({ .tick = ++m_tick, .tickAlpha = 0.5f });
            rts::core::render::RenderQueue queue;
            m_view->buildRenderCommands(queue);
            shadowsBelow.clear();
            for (const auto& command : queue.commands()) {
                if (const auto* sprite = std::get_if<rts::core::render::DrawSprite>(&command.data)) return *sprite;
                if (const auto* shadow = std::get_if<rts::core::render::DrawShadow>(&command.data)) {
                    shadowsBelow.push_back(*shadow);
                }
            }
            return {};
        }

        const rts::core::data::SpriteClip& clip(const char* action) const {
            const auto& registry = rts::core::data::DataRegistry::global();
            const auto set = registry.unitSpriteSet(std::string(unit->typeId().str()));
            return *registry.sprite("unit." + set + ".blue." + action);
        }

        std::size_t arrows() { return m_sim.world().projectiles().size(); }
        rts::core::model::Projectile& arrow() { return *m_sim.world().projectiles().front(); }

        std::shared_ptr<rts::core::model::Unit> unit, victim;
        std::vector<rts::core::render::DrawShadow> shadowsBelow;  // drawn before the last sprite

    private:
        static std::string makeMap(const std::string& unitType, const int distance) {
            const auto path = (std::filesystem::path(tempSaveDir("watch")) / "map.json").string();
            std::ofstream(path) << R"({ "width": 64, "height": 64, "tileSize": 32, "resources": [], "buildings": [
                { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
                { "type": "town_hall", "team": "enemy", "x": 1792, "y": 1792 } ], "units": [
                { "type": ")" << unitType << R"(", "team": "player", "x": 1000, "y": 1000 },
                { "type": "worker", "team": "enemy", "x": )" << 1000 - distance << R"(, "y": 1000 } ] })";
            return path;
        }

        SimHarness m_sim;
        std::unique_ptr<rts::core::viewmodel::UnitViewModel> m_view;
        rts::core::sim::TickCount m_tick { 0 };
    };

    // Attack sheets ran on a clock of their own, so units were hurt while the axe was still up.
    void testBlowsShowWhenTheyLand() {
        WatchedFight fight("warrior", 70);
        const auto& attack = fight.clip("attack");
        const int hitFrame = attack.hitFrame;
        expect(hitFrame > 0, "the warrior's attack says in which frame it hits");
        int blows = 0, shownBefore = -1;
        bool inStep = true, facesTarget = true;
        for (int t = 0; t < SimHarness::secondsToTicks(20.0f) && fight.victim->getHp() > 0.0f; ++t) {
            const float hp = fight.victim->getHp();
            const auto sprite = fight.next();
            if (fight.victim->getHp() < hp) {
                ++blows;
                inStep = inStep && sprite.frame == hitFrame && shownBefore == hitFrame - 1;
            }
            facesTarget = facesTarget && (!fight.unit->swing() || sprite.flipX);
            shownBefore = sprite.frame;
        }
        expect(blows >= 3 && fight.victim->getHp() <= 0.0f, "the warrior kills the worker with several blows");
        expect(inStep, "the axe comes down in the tick that hurts the worker");
        expect(facesTarget, "a unit that fights looks at its target");

        // The last blow ends the attack, but not the picture of it.
        int followThrough = 0;
        auto sprite = fight.next();
        for (; followThrough < 60 && sprite.texturePath == attack.texture; ++followThrough) {
            expect(sprite.frame >= hitFrame, "after the killing blow the axe does not go up again");
            sprite = fight.next();
        }
        const int recovery = SimHarness::secondsToTicks(0.75f * 0.65f);
        expect(std::abs(followThrough - recovery) <= 2, "the killing blow plays to its end (" +
               std::to_string(followThrough) + " ticks)");
        expect(sprite.texturePath == fight.clip("idle").texture && sprite.frame == -1,
               "and then the unit stands idle, on the shared clock");
    }

    void testArchersShootTheWayTheyLook() {
        WatchedFight fight("archer", 250);
        const int hitFrame = fight.clip("attack").hitFrame;
        std::size_t arrows = 0;
        int shots = 0;
        bool inStep = true, facesTarget = true;
        for (int t = 0; t < SimHarness::secondsToTicks(4.0f); ++t) {
            const auto sprite = fight.next();
            if (fight.arrows() > arrows) {
                ++shots;
                inStep = inStep && sprite.frame == hitFrame;
            }
            arrows = fight.arrows();
            facesTarget = facesTarget && (!fight.unit->swing() || sprite.flipX);
        }
        expect(shots >= 2 && inStep, "the bow lets go in the tick the arrow starts (" + std::to_string(shots) + " shots)");
        expect(facesTarget, "an archer that never walked looks at its target");
    }

    // A unit type whose attack sheet has no hitFrame would swing on the shared clock again.
    void testEveryUnitShowsItsBlows() {
        const auto& registry = rts::core::data::DataRegistry::global();
        std::vector<rts::core::type::TypeId> units;
        for (const auto& race : registry.races()) {
            for (const auto building : race.buildings) {
                const auto& produces = registry.buildingOrDefault(building).produces;
                units.insert(units.end(), produces.begin(), produces.end());
            }
        }
        units.insert(units.end(), registry.fusions().begin(), registry.fusions().end());
        for (const auto id : units) {
            const std::string type { id.str() };
            const auto& data = registry.unitOrDefault(id);
            if (data.isUnarmed() || !data.attacksGround) continue;  // the victim stands on the ground
            // Not too close for its weapon, and long enough for it to set itself up.
            WatchedFight fight(type, data.minRange > 0.0f ? 250 : 60);
            fight.victim->setHp(1000.0f);
            int shown = 0;
            bool inStep = true;
            for (int t = 0; t < SimHarness::secondsToTicks(1.5f + data.settleSeconds); ++t) {
                const auto sprite = fight.next();
                if (!fight.unit->swing()) continue;
                ++shown;
                inStep = inStep && sprite.frame >= 0;
            }
            expect(shown > 20 && inStep, "the attack of a " + type + " follows its blows");
        }
    }

    // The game draws the shadow a clip asks for, and none where it asks for none.
    void testShadowsLieUnderTheFeet() {
        WatchedFight orc("orc_warrior", 200);
        bool underFeet = orc.clip("idle").shadowW > 0.0f;
        for (int t = 0; t < SimHarness::secondsToTicks(4.0f); ++t) {  // runs there, then fights
            const auto sprite = orc.next();
            const auto& clip = orc.clip("idle");
            underFeet = underFeet && orc.shadowsBelow.size() == 1 && orc.shadowsBelow[0].width == clip.shadowW &&
                std::abs(orc.shadowsBelow[0].feet.x - (sprite.x + clip.anchorX)) < 0.01f &&
                std::abs(orc.shadowsBelow[0].feet.y - (sprite.y + clip.anchorY)) < 0.01f;
        }
        expect(underFeet, "the same shadow stays under the feet of a unit in all it does");

        const ChangedData changed("animations.json", R"({ "sprites": {
            "unit.archer.blue.idle": { "texture": "a.png", "displayW": 96, "displayH": 96 } } })");
        WatchedFight archer("archer", 200);
        expect(archer.next().texturePath == "a.png" && archer.shadowsBelow.empty(), "a clip without a shadow gets none");
    }

    // Arrows left the archer at its feet and hit those of its target.
    void testArrowsFlyAtTheHeightOfTheBow() {
        namespace render = rts::core::render;
        using rts::core::viewmodel::ProjectileViewModel;
        // The shot of the water spirit leaves at the height at which all of them hit, so it flies level.
        WatchedFight fight("fae_water", 150);
        expect(rts::core::data::DataRegistry::global().sprite("unit.fae_water.blue.projectile")->launchHeight ==
               ProjectileViewModel::kFlightHeight, "a shot that flies level");
        for (int t = 0; t < SimHarness::secondsToTicks(3.0f) && fight.arrows() == 0; ++t) fight.next();
        expect(fight.arrows() == 1, "it shoots");
        if (fight.arrows() != 1) return;
        const auto& arrow = fight.arrow();
        ProjectileViewModel view(std::shared_ptr<rts::core::model::Projectile>(&fight.arrow(), [](auto*) {}));
        view.update({ .tick = 1, .tickAlpha = 1.0f });
        render::RenderQueue queue;
        view.buildRenderCommands(queue);
        const auto* sprite = std::get_if<render::DrawSprite>(&queue.commands().front().data);
        expect(sprite && sprite->centered &&
               std::abs(sprite->x + sprite->w * 0.5f - arrow.position().x) < 0.01f &&
               std::abs(sprite->y + sprite->h * 0.5f - (arrow.position().y - ProjectileViewModel::kFlightHeight)) < 0.01f &&
               sprite->rotation == arrow.angleDeg(),
               "a shot is drawn above its place on the ground, and points where it flies");
    }

    void testHitFrameOutsideTheSheetIsIgnored() {
        const ChangedData changed(
            "animations.json",
            R"({ "sprites": { "a": { "texture": "a.png", "frameCount": 3, "hitFrame": 3 },
                              "b": { "texture": "b.png", "frameCount": 3, "hitFrame": 2 } } })");
        const auto& registry = rts::core::data::DataRegistry::global();
        expect(registry.sprite("a")->hitFrame == -1, "a hitFrame past the last frame does not count");
        expect(registry.sprite("b")->hitFrame == 2, "the last frame may be the hit");
    }

    const rts::core::model::Vector2D kShotInTheOpen { 400.0f, 1000.0f };

    // Design doc 14, bug W: an idle unit shot from beyond its notice distance stood still
    // until it was dead.
    void testUnitsGoAfterAFarShooter() {
        {
            ShotFromAfar duel(kShotInTheOpen);
            const bool hit = duel.sim.tickUntil([&] { return duel.isHit(); }, SimHarness::secondsToTicks(3.0f));
            expect(hit && duel.warrior->attackTarget() == duel.archer.get(),
                   "an idle unit turns on its shooter in the tick the arrow lands");
            expect(duel.distanceFrom(kShotInTheOpen) < 1.0f, "and did not notice it before");
            // Kept any longer, it would have to be saved and hashed.
            expect(duel.warrior->shotBy() == rts::core::ecs::InvalidEntityId, "and forgets the shot itself");
            expect(duel.fightsBack(), "an idle unit gets the archer that shoots it from afar");
        }
        expect(ShotFromAfar({ 1200.0f, 1504.0f }).fightsBack(), "a pond in between is no excuse");
        expect(ShotFromAfar({ 400.0f, 1700.0f }).fightsBack(), "units of a passive AI player fight back too");
        {
            const rts::core::model::Vector2D target { 400.0f, 300.0f };
            ShotFromAfar duel(kShotInTheOpen);
            duel.warrior->attackMove(target);
            expect(duel.fightsBack(), "a unit on attack-move gets its shooter");
            duel.sim.tick(SimHarness::secondsToTicks(15.0f));
            expect(duel.distanceFrom(target) < 20.0f, "and then goes on to its goal (" +
                   std::to_string(duel.distanceFrom(target)) + " px off)");
        }
        {
            ShotFromAfar duel(kShotInTheOpen);
            duel.warrior->patrol(kShotInTheOpen, { 400.0f, 500.0f });
            expect(duel.fightsBack(), "a patrolling unit gets its shooter");
            expect(duel.warrior->isPatrolActive(), "and is still on patrol");
        }
    }

    // Who has something better to do, or no way to the shooter, does not go after it.
    void testUnitsLeaveSomeShootersAlone() {
        {
            const rts::core::model::Vector2D acrossTheLake { 1200.0f, 800.0f };
            ShotFromAfar duel(acrossTheLake);
            duel.sim.tick(SimHarness::secondsToTicks(10.0f));
            expect(duel.isHit() && duel.distanceFrom(acrossTheLake) < 1.0f,
                   "an idle unit does not walk around a lake for its shooter");
        }
        {
            const rts::core::model::Vector2D refuge { 100.0f, 1000.0f };
            ShotFromAfar duel(kShotInTheOpen);
            duel.sim.tickUntil([&] { return !duel.sim.world().projectiles().empty(); },
                               SimHarness::secondsToTicks(3.0f));
            duel.warrior->moveTo(refuge);
            // Once there it is idle again, and the next arrow counts.
            const bool escapes = duel.sim.tickUntil([&] { return duel.distanceFrom(refuge) < 20.0f; },
                                                    SimHarness::secondsToTicks(6.0f));
            expect(escapes && duel.isHit(), "an arrow does not turn a retreating unit around (" +
                   std::to_string(duel.distanceFrom(refuge)) + " px off)");
        }
        {
            ShotFromAfar duel(kShotInTheOpen);
            duel.sim.tickUntil([&] { return !duel.sim.world().projectiles().empty(); },
                               SimHarness::secondsToTicks(3.0f));
            duel.archer->takeDamage(1000.0f, nullptr);
            duel.sim.tick(SimHarness::secondsToTicks(3.0f));
            expect(duel.isHit() && duel.warrior->getAction() == rts::core::model::ActionType::Idle &&
                   duel.distanceFrom(kShotInTheOpen) < 1.0f,
                   "a unit stays when its shooter died before the arrow landed");
        }
    }

    // The arrow in the air decides whom the unit goes after, so a save has to keep its shooter.
    void testSaveLoadKeepsTheShooterOfAnArrow() {
        const auto play = [](const std::string& saveDir) {
            ShotFromAfar duel(kShotInTheOpen, saveDir);
            const bool inTheAir = duel.sim.tickUntil(
                [&] { return !duel.sim.world().projectiles().empty(); }, SimHarness::secondsToTicks(3.0f));
            expect(inTheAir && !duel.isHit(), "save point has an arrow in the air");
            if (!saveDir.empty()) {
                duel.sim.send(command::SaveGameCommand());
                duel.sim.send(command::LoadGameCommand());
            }
            duel.sim.tick(SimHarness::secondsToTicks(4.0f));
            return duel.sim.worldHash();
        };
        const auto saveDir = tempSaveDir("shooter");
        expect(play(saveDir) == play({}), "a unit goes after its shooter after save/load as without it");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // The player's unit of `sim_hit_in_melee.json` in the given row, and the enemy warrior next
    // to it.
    struct HitInMelee {
        SimHarness sim;
        std::shared_ptr<rts::core::model::Unit> victim;
        std::shared_ptr<rts::core::model::Unit> foe;

        explicit HitInMelee(const float row, const char* map = "sim_hit_in_melee.json") : sim(testMap(map)) {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.all<rts::core::model::Unit>()) {
                if (unit->getPosition().y != row) continue;
                (unit->getTeamId() == TeamId::Player ? victim : foe) = unit;
            }
        }

        bool isHit() const { return victim->getHp() < victim->getMaxHp(); }
    };

    constexpr float kWarriorRow = 600.0f;
    constexpr float kWorkerRow = 1000.0f;

    // Design doc 14, bug X: one hit in melee, and a unit gave up its order to fight.
    void testUnitsCarryOnWhenHitInMelee() {
        const rts::core::model::Vector2D refuge { 400.0f, kWarriorRow };
        {
            HitInMelee scene(kWarriorRow);
            scene.foe->attack(scene.victim.get());
            scene.sim.tickUntil([&] { return scene.foe->isInWeaponRange(*scene.victim); }, 30);
            scene.victim->moveTo(refuge);
            const bool arrived = scene.sim.tickUntil(
                [&] { return scene.victim->getPosition().x < refuge.x + 20.0f; },
                SimHarness::secondsToTicks(8.0f));
            expect(scene.isHit(), "the enemy warrior hits before the other one is gone");
            expect(arrived, "a unit retreats from an enemy that hits it (at x " +
                   std::to_string(scene.victim->getPosition().x) + ")");
        }
        {
            HitInMelee scene(kWorkerRow);
            scene.sim.select(scene.victim->entityId());
            scene.sim.send(command::GatherCommand(rts::core::model::Vector2D { 800.0f, 1000.0f }));
            scene.foe->attack(scene.victim.get());
            bool fought = false;
            const bool delivered = scene.sim.tickUntil([&] {
                fought = fought || scene.victim->getAction() == rts::core::model::ActionType::Attack;
                return scene.sim.economy(TeamId::Player).gold > 500;
            }, SimHarness::secondsToTicks(12.0f));
            expect(scene.isHit() && delivered && !fought, "a worker brings its gold home under attack");
        }
        {
            HitInMelee scene(kWorkerRow);
            scene.sim.select(scene.victim->entityId());
            scene.sim.send(command::BuildCommand(rts::test::buildingId("barracks"), { 850.0f, 1200.0f }));
            scene.victim->takeDamage(1.0f, scene.foe.get());
            expect(scene.victim->getAction() == rts::core::model::ActionType::Build,
                   "a worker goes on building when hit");
        }
        {
            HitInMelee scene(kWarriorRow);
            scene.victim->enqueueOrder({ .type = rts::core::model::OrderType::Move, .targetPosition = refuge });
            scene.victim->takeDamage(1.0f, scene.foe.get());
            scene.sim.tick(2);  // one to take the order, one to find the way
            expect(scene.victim->getAction() == rts::core::model::ActionType::Move,
                   "a hit between two queued orders does not hold up the next one");
        }
    }

    // Design doc 14, bug Y: units that fight in place were no obstacle for a path, so the way led
    // right into them.
    void testUnitsWalkAroundEnemiesThatFight() {
        const rts::core::model::Vector2D beyond { 1400.0f, kWarriorRow };
        HitInMelee scene(kWarriorRow);
        scene.foe->attack(scene.victim.get());
        scene.sim.select(scene.victim->entityId());
        scene.sim.send(command::MoveCommand(beyond));
        bool fought = false;
        const bool arrived = scene.sim.tickUntil([&] {
            fought = fought || scene.victim->getAction() == rts::core::model::ActionType::Attack;
            return scene.victim->getPosition().x > beyond.x - 20.0f;
        }, SimHarness::secondsToTicks(6.0f));
        expect(arrived && !fought, "a unit walks around the enemy that hits it (at x " +
               std::to_string(scene.victim->getPosition().x) + ")");
    }

    // Told to walk right through its enemy, a unit pushed against it until it was dead.
    void testPinnedUnitFightsAndMovesOn() {
        const rts::core::model::Vector2D beyond { 1400.0f, kWarriorRow };
        HitInMelee scene(kWarriorRow, "sim_pinned.json");
        scene.foe->takeDamage(100.0f, nullptr);  // weak enough to lose
        scene.foe->attack(scene.victim.get());
        scene.sim.select(scene.victim->entityId());
        scene.sim.send(command::MoveCommand(beyond));
        const bool won = scene.sim.tickUntil(
            [&] { return scene.foe->getAction() == rts::core::model::ActionType::Dead; },
            SimHarness::secondsToTicks(5.0f));
        expect(won, "a unit that cannot get past its enemy fights it");
        const bool arrived = scene.sim.tickUntil(
            [&] { return scene.victim->getPosition().x > beyond.x - 20.0f; },
            SimHarness::secondsToTicks(6.0f));
        expect(arrived, "and then goes where it was sent (at x " +
               std::to_string(scene.victim->getPosition().x) + ")");
    }

    // Who has nothing better to do, or was sent out to fight, strikes back at once.
    void testUnitsStrikeBackWhenFreeToFight() {
        const rts::core::model::Vector2D goal { 400.0f, kWarriorRow };
        const auto strikesBack = [](HitInMelee& scene) {
            scene.victim->takeDamage(1.0f, scene.foe.get());
            return scene.victim->attackTarget() == scene.foe.get();
        };
        HitInMelee idle(kWorkerRow);  // workers never look for enemies on their own
        expect(strikesBack(idle), "an idle worker strikes back");
        HitInMelee sentOut(kWarriorRow);
        sentOut.victim->attackMove(goal);
        expect(strikesBack(sentOut) && sentOut.victim->isAttackMoveActive(),
               "a unit on attack-move strikes back and keeps its goal");
        HitInMelee patrolling(kWarriorRow);
        patrolling.victim->patrol(patrolling.victim->getPosition(), goal);
        expect(strikesBack(patrolling) && patrolling.victim->isPatrolActive(),
               "a patrolling unit strikes back and stays on patrol");
    }

    // Design doc 14, bug F: stopping cancels orders. It does not keep a unit out of a fight.
    void testStoppedUnitsStillFight() {
        HitInMelee scene(kWarriorRow);
        scene.sim.select(scene.victim->entityId());
        scene.sim.send(command::MoveCommand(rts::core::model::Vector2D { 400.0f, kWarriorRow }));
        scene.sim.send(command::StopCommand(-1));
        scene.sim.tick(2);
        expect(scene.victim->attackTarget() == scene.foe.get(), "a stopped unit fights the enemy next to it");
    }

    // Holding a position is an order to stay, even with a friend behind.
    void testUnitsOnHoldStandTheirGround() {
        SimHarness sim(testMap("sim_make_way.json"));
        const auto others = aroundTheMiddle(sim);
        sim.send(command::SelectCommand({ 500.0f, 400.0f }, { 900.0f, 800.0f }));
        sim.send(command::HoldPositionCommand(-1));
        const auto walker = orderWarriorAt(sim, kMiddleOfTheBlock, { 1200.0f, 600.0f });
        if (!walker) return;
        float farthest = 0.0f;
        for (int t = 0; t < SimHarness::secondsToTicks(8.0f); ++t) {
            sim.tick();
            farthest = std::max(farthest, farthestFromPost(others));
        }
        expect(farthest < 1.0f, "units on hold do not move over (" + std::to_string(farthest) + " px)");
        expect(walker->getPosition().x < 820.0f, "so the one between them stays where it is");
    }

    // Design doc 14, bug V: two groups met on a bridge and pushed against each other for good.
    void testGroupsPassEachOtherOnABridge() {
        SimHarness sim(testMap("sim_narrow_bridge.json"));
        std::vector<std::shared_ptr<rts::core::model::Unit>> eastward, westward;
        {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.units(TeamId::Player, rts::UnitType::Warrior)) {
                (unit->getPosition().x < 1280.0f ? eastward : westward).push_back(unit);
            }
        }
        sim.send(command::SelectCommand({ 700.0f, 200.0f }, { 1100.0f, 440.0f }));
        sim.send(command::MoveCommand({ 1880.0f, 320.0f }));
        sim.send(command::SelectCommand({ 1500.0f, 200.0f }, { 1860.0f, 440.0f }));
        sim.send(command::MoveCommand({ 680.0f, 320.0f }));
        const auto across = [&] {
            return std::count_if(eastward.begin(), eastward.end(),
                                 [](const auto& unit) { return unit->getPosition().x > 1376.0f; }) +
                   std::count_if(westward.begin(), westward.end(),
                                 [](const auto& unit) { return unit->getPosition().x < 1184.0f; });
        };
        int overlapping = 0;  // pairs less than 40 px apart, added up over the ticks; bodies are 56 px wide
        // An empty bridge takes them about nine seconds.
        for (int t = 0; t < SimHarness::secondsToTicks(15.0f) && across() < 16; ++t) {
            sim.tick();
            for (const auto& a : eastward) {
                overlapping += static_cast<int>(std::count_if(westward.begin(), westward.end(), [&a](const auto& b) {
                    return std::hypot(a->getPosition().x - b->getPosition().x,
                                      a->getPosition().y - b->getPosition().y) < 40.0f;
                }));
            }
        }
        expect(eastward.size() == 8 && westward.size() == 8 && across() == 16,
               "two groups pass each other on a narrow bridge (" + std::to_string(across()) + "/16 across)");
        expect(overlapping < 200, "they step aside rather than walk through each other (" +
               std::to_string(overlapping) + " pair-ticks on top of each other)");
    }

    // Two that come for the same place from opposite sides are not passing each other. They
    // used to make way for one another there, on top of each other, until the move timed out.
    void testUnitsMeetingAtTheirGoalStop() {
        SimHarness sim(testMap("sim_make_way.json"));
        const rts::core::model::Vector2D spot { 600.0f, 1100.0f };
        const auto fromWest = orderWarriorAt(sim, { 300.0f, 1100.0f }, spot);
        const auto fromEast = orderWarriorAt(sim, { 900.0f, 1100.0f }, spot);
        expect(fromWest && fromEast, "the map has a warrior on either side of the spot");
        if (!fromWest || !fromEast) return;
        // They meet after 2.6 s. The slower they walk, the longer they take to settle (5.3 s at 100 px/s).
        const bool atRest = sim.tickUntil([&] { return !isMoving(*fromWest) && !isMoving(*fromEast); },
                                          SimHarness::secondsToTicks(6.0f));
        const auto a = fromWest->getPosition();
        const auto b = fromEast->getPosition();
        const float apart = std::hypot(a.x - b.x, a.y - b.y);
        expect(atRest && apart > 50.0f, "two units sent to one place stop side by side (" +
               std::to_string(apart) + " px apart)");
    }

    // Where a unit goes back to, and when, is part of a save.
    void testSaveLoadKeepsUnitsMakingWay() {
        const auto saveDir = tempSaveDir("make_way");
        const auto count = [](const std::vector<Bystander>& others, const bool goingBack) {
            return std::count_if(others.begin(), others.end(), [goingBack](const Bystander& other) {
                return other.unit->isAwayFromPost() && other.unit->isMakingRoom() != goingBack;
            });
        };
        SimHarness reference(siegeConfig("sim_make_way.json", saveDir));
        SimHarness loaded(siegeConfig("sim_make_way.json", saveDir));
        for (auto* sim : { &reference, &loaded }) {
            const auto others = aroundTheMiddle(*sim);
            orderWarriorAt(*sim, kMiddleOfTheBlock, { 1200.0f, 600.0f });
            expect(sim->tickUntil([&] { return count(others, false) > 0 && count(others, true) > 0; },
                                  SimHarness::secondsToTicks(8.0f)),
                   "the save point has units making room and units going back");
        }
        loaded.send(command::SaveGameCommand());
        loaded.send(command::LoadGameCommand());
        expect(loaded.worldHash() == reference.worldHash(), "loading restores who made room for whom");
        for (auto* sim : { &reference, &loaded }) {
            sim->tick(SimHarness::secondsToTicks(8.0f));
        }
        expect(loaded.worldHash() == reference.worldHash(),
               "save/load while units make room continues exactly like an uninterrupted run");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Walks a lone unit along `positionAt(tick)` with its spot at `spot`, and returns the
    // tick on which the move counted as over, or `limit`.
    int ticksUntilSettled(const rts::core::model::Vector2D& spot, const int limit,
                          const std::function<rts::core::model::Vector2D(int)>& positionAt) {
        rts::core::model::Unit unit(rts::UnitType::Warrior);
        unit.setPosition(positionAt(0));
        unit.moveTo(spot);
        for (int t = 0; t < limit; ++t) {
            unit.setPosition(positionAt(t));
            unit.trackMoveProgress();
            if (!isMoving(unit)) return t;
        }
        return limit;
    }

    // Two units in each other's way, or one between two taken places, got a new path every
    // second and walked to and fro for good. No single tick of that looks stuck.
    void testSwayingUnitsSettle() {
        const int minute = SimHarness::secondsToTicks(60.0f);
        const auto sway = [](const int t) {  // 100 px to and fro at walking speed
            const int phase = t % 50;
            return rts::core::model::Vector2D { 1000.0f + 4.0f * static_cast<float>(phase < 25 ? phase : 50 - phase), 1000.0f };
        };
        const int swaying = ticksUntilSettled({ 1150.0f, 1000.0f }, minute, sway);
        expect(swaying >= SimHarness::secondsToTicks(7.0f) && swaying <= SimHarness::secondsToTicks(10.0f),
               "a unit swaying next to its spot settles after 8 s (" + std::to_string(swaying) + " ticks)");
        expect(ticksUntilSettled({ 1700.0f, 1000.0f }, minute, sway) == minute,
               "a unit swaying far from its spot keeps trying");
        const int walking = ticksUntilSettled({ 1000.0f, 1000.0f }, minute, [](const int t) {
            const float angle = static_cast<float>(t) * 4.0f / 200.0f;
            return rts::core::model::Vector2D { 1000.0f + 200.0f * std::cos(angle), 1000.0f + 200.0f * std::sin(angle) };
        });
        expect(walking == minute, "a unit walking around its spot is not cut off (" + std::to_string(walking) + " ticks)");
    }

    // From these places, and ordered on this tick, one of the 24 used to sway for good.
    void testBigGroupComesToRest() {
        SimHarness sim(testMap("sim_big_group.json"));
        sim.tick(2);
        rts::core::model::Vector2D hall {};
        {
            const auto lock = sim.world().acquireReadLock();
            hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front()->getPosition();
        }
        sim.send(command::SelectCommand({ 0.0f, 0.0f }, { 3072.0f, 3072.0f }));
        sim.send(command::MoveCommand(hall));
        sim.tick(SimHarness::secondsToTicks(2.0f));
        std::ptrdiff_t moving = 0;
        const bool atRest = sim.tickUntil([&] {
            const auto units = sim.units(TeamId::Player, rts::UnitType::Warrior);
            moving = std::count_if(units.begin(), units.end(), [](const auto& unit) { return isMoving(*unit); });
            return moving == 0;
        }, SimHarness::secondsToTicks(50.0f));
        expect(atRest, "a group of 24 comes to rest around the building it was sent to (" +
               std::to_string(moving) + " still moving)");
    }

    // The timers that end a jammed move are part of a save.
    void testSaveLoadKeepsJammedMove() {
        const auto saveDir = tempSaveDir("jammed_move");
        SimHarness reference(siegeConfig("sim_full_ways.json", saveDir));
        SimHarness loaded(siegeConfig("sim_full_ways.json", saveDir));
        for (auto* sim : { &reference, &loaded }) {
            const auto last = orderWarriorAt(*sim, { 224.0f, 544.0f }, { 1184.0f, 544.0f });
            sim->tickUntil([&] { return last->runtimeState().blockedTicks >= 40; }, SimHarness::secondsToTicks(10.0f));
            expect(isMoving(*last) && last->runtimeState().lingerTicks >= 40, "the save point has a jammed unit");
        }
        loaded.send(command::SaveGameCommand());
        loaded.send(command::LoadGameCommand());
        expect(loaded.worldHash() == reference.worldHash(), "loading restores how long a move has been stuck");
        for (auto* sim : { &reference, &loaded }) {
            sim->tick(SimHarness::secondsToTicks(5.0f));
        }
        expect(loaded.worldHash() == reference.worldHash(),
               "save/load in a jam continues exactly like an uninterrupted run");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Stuck on a building while the target is still far away.
    void testFarAttackOrderGoesAroundABuilding() {
        SimHarness sim(testMap("sim_chase_lake.json"));
        rts::core::ecs::EntityId hallId {};
        {
            const auto lock = sim.world().acquireReadLock();
            hallId = sim.buildings(TeamId::Enemy, BuildingType::TownHall).front()->entityId();
        }
        sim.send(command::SelectCommand({ 660.0f, 1580.0f }, { 740.0f, 1650.0f }));
        sim.send(command::AttackCommand({ 1664.0f, 1600.0f }, false, hallId));
        const bool hit = sim.tickUntil([&] {
            const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
            return halls.empty() || halls.front()->getHp() < halls.front()->getMaxHp();
        }, SimHarness::secondsToTicks(25.0f));
        expect(hit, "a warrior gets around the building in its way to a town hall 900 px away");
    }

    void testSaveLoadKeepsAttackRoute() {
        checkSaveLoadKeepsAttackRoute("sim_siege_detour.json", "a building", orderSiegeAroundBarracks);
        checkSaveLoadKeepsAttackRoute("sim_chase_lake.json", "a lake",
                                      [](SimHarness& sim) { orderAttackAcrossLake(sim, false); });
    }

    // sim_worker_river.json: see the "_comment" of the map for what is where.
    const rts::core::model::Vector2D kGoldAcrossRiver { 1088.0f, 1216.0f };
    const rts::core::model::Vector2D kGoldOnIsland { 400.0f, 1424.0f };
    const rts::core::model::Vector2D kManaBehindBarracks { 640.0f, 704.0f };

    // Sends the first `count` workers, one by one.
    void orderGather(SimHarness& sim, const rts::core::model::Vector2D& resource, const std::size_t count) {
        std::vector<rts::core::ecs::EntityId> ids;
        {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& worker : sim.units(TeamId::Player, rts::UnitType::Worker)) {
                ids.push_back(worker->entityId());
            }
        }
        for (std::size_t i = 0; i < std::min(count, ids.size()); ++i) {
            sim.select(ids[i]);
            sim.send(command::GatherCommand(resource));
        }
    }

    bool isInStructure(SimHarness& sim, const rts::core::model::Vector2D& p) {
        return !sim.all<rts::core::model::IGameElement>([&](const rts::core::model::IGameElement& element) {
            const auto half = element.bodyHalfExtents();
            const auto c = element.getPosition();
            return std::abs(p.x - c.x) < half.x.toFloat() && std::abs(p.y - c.y) < half.y.toFloat();
        }).empty();
    }

    // Ticks on and counts the unit-ticks workers spend where they must not be.
    struct WorkerWalks {
        int inWater { 0 };
        int inStructures { 0 };
    };
    WorkerWalks watchWorkers(SimHarness& sim, const float seconds) {
        WorkerWalks walks;
        for (int t = 0; t < SimHarness::secondsToTicks(seconds); ++t) {
            sim.tick();
            const auto lock = sim.world().acquireReadLock();
            walks.inWater += unitsInWater(sim, rts::UnitType::Worker);
            for (const auto& worker : sim.units(TeamId::Player, rts::UnitType::Worker)) {
                walks.inStructures += isInStructure(sim, worker->getPosition()) ? 1 : 0;
            }
        }
        return walks;
    }

    // Workers used to walk in a straight line, through water and into buildings. The
    // bridge is a single tile wide, and they pass each other on it all the time.
    void testWorkersWalkAroundObstacles() {
        const auto expectClean = [](const WorkerWalks& walks, const std::string& where) {
            expect(walks.inWater == 0, "workers on the way to " + where + " stay out of the water (" +
                   std::to_string(walks.inWater) + " unit-ticks inside)");
            expect(walks.inStructures == 0, "workers on the way to " + where + " walk around structures (" +
                   std::to_string(walks.inStructures) + " unit-ticks inside)");
        };
        {
            SimHarness sim(testMap("sim_worker_river.json"));
            orderGather(sim, kGoldAcrossRiver, 3);
            expectClean(watchWorkers(sim, 60.0f), "the gold across the river");
            const int gained = sim.economy(TeamId::Player).gold - 500;
            expect(gained >= 90, "three workers keep bringing gold over the bridge (" + std::to_string(gained) + ")");
        }
        {
            // One more than there are places. The gold on the island is close, but out of reach.
            SimHarness sim(testMap("sim_worker_river.json"));
            orderGather(sim, kGoldAcrossRiver, 4);
            expectClean(watchWorkers(sim, 60.0f), "the gold across the river, waiting for their turn");
            const int gained = sim.economy(TeamId::Player).gold - 500;
            expect(gained >= 120, "a fourth worker helps them (" + std::to_string(gained) + ")");
        }
        {
            SimHarness sim(testMap("sim_worker_river.json"));
            {
                const auto lock = sim.world().acquireWriteLock();
                sim.world().addElement(std::make_shared<rts::core::model::Building>(
                    rts::test::buildingId("refinery"), kManaBehindBarracks, TeamId::Player));
            }
            sim.tick();
            orderGather(sim, kManaBehindBarracks, 3);
            expectClean(watchWorkers(sim, 40.0f), "the mana behind the barracks");
            const int gained = sim.economy(TeamId::Player).mana - 300;
            expect(gained >= 48, "three workers keep bringing mana from behind the barracks (" +
                   std::to_string(gained) + ")");
        }
    }

    // Follows a unit for as long as `walks` holds: it covers what its data says, without a halt.
    void expectOwnPace(SimHarness& sim, const rts::core::model::Unit& unit, const std::string& what,
                       const std::function<bool()>& walks) {
        const float step = unit.getMoveSpeed() * rts::core::sim::kFixedDeltaSeconds;
        float covered = 0.0f;
        float shortest = step;
        int ticks = 0;
        for (int i = 0; i < SimHarness::secondsToTicks(30.0f) && walks(); ++i) {
            const auto from = unit.getPosition();
            sim.tick();
            if (!walks()) break;  // the last step is as short as it has to be
            const auto to = unit.getPosition();
            const float moved = std::hypot(to.x - from.x, to.y - from.y);
            covered += moved;
            shortest = std::min(shortest, moved);
            ++ticks;
        }
        const std::string name = std::string(unit.typeId().str()) + " " + what;
        expect(ticks >= SimHarness::secondsToTicks(2.0f), name + " for long enough to tell");
        // A step around a bend is shorter as the crow flies: 0.7 of it around a square corner.
        const float pace = covered / static_cast<float>(std::max(ticks, 1));
        expect(pace > step * 0.98f && pace < step * 1.01f, name + " at its own speed (" +
               std::to_string(pace / step) + " of it)");
        expect(shortest > step * 0.65f, name + " without a halt (" + std::to_string(shortest) + " px in a tick)");
    }

    // There is a waypoint in every tile. Units used to end their step there and to stand for the
    // next tick, which made them 16 to 31 % slower on tiles of 16 px.
    void testUnitsWalkAtTheirSpeed() {
        using rts::core::model::ActionType;
        using rts::core::model::Vector2D;
        for (const char* id : { "worker", "warrior", "cavalry", "catapult", "orc_berserker", "orc_wolf", "pegasus" }) {
            // Along the tiles, across them, and at an angle in between. The goals are the middle of a
            // tile, for the way to another spot in it may lead back a little.
            for (const Vector2D goal : { Vector2D { 2104.0f, 1512.0f }, Vector2D { 1912.0f, 2216.0f },
                                         Vector2D { 904.0f, 2312.0f } }) {
                for (const bool attackMoves : { false, true }) {
                    SimHarness sim(testMap("sim_far_orders.json"));
                    std::shared_ptr<rts::core::model::Unit> unit;
                    {
                        const auto lock = sim.world().acquireWriteLock();
                        unit = std::make_shared<rts::core::model::Unit>(rts::test::unitId(id));
                        unit->setPosition({ 1205.0f, 1507.0f });
                        unit->setTeamId(TeamId::Player);
                        sim.world().addElement(unit);
                    }
                    sim.select(unit->entityId());
                    if (attackMoves) sim.send(command::AttackMoveCommand(-1, goal));
                    else sim.send(command::MoveCommand(goal));
                    sim.tick();
                    expectOwnPace(sim, *unit, "walks", [&] { return unit->getAction() == ActionType::Move; });
                    expect(unit->getAction() == ActionType::Idle && unit->getPosition().x == goal.x &&
                           unit->getPosition().y == goal.y, std::string(id) + " ends right where it was sent");
                }
            }
        }
        {
            SimHarness sim(testMap("sim_chase_lake.json"));
            orderAttackAcrossLake(sim, true);
            // The one ahead of its three friends, so that none of them pushes it.
            const auto warrior = sim.units(TeamId::Player, rts::UnitType::Warrior).at(3);
            sim.tickUntil([&] { return warrior->hasAttackRoute(); }, 60);
            expectOwnPace(sim, *warrior, "gets around the lake to its target",
                          [&] { return warrior->hasAttackRoute(); });
        }
        {
            SimHarness sim(testMap("sim_worker_river.json"));
            orderGather(sim, kGoldAcrossRiver, 1);
            const auto worker = sim.units(TeamId::Player, rts::UnitType::Worker).front();
            sim.tickUntil([&] { return worker->hasWorkRoute(); }, 60);
            expectOwnPace(sim, *worker, "goes over the bridge to its gold",
                          [&] { return worker->hasWorkRoute(); });
        }
    }

    // sim_economy with one warrior next to its town hall (256..384 both ways), its wood
    // (528..592, 288..352) or buildings of the test.
    class CloseQuarters {
    public:
        using Vector2D = rts::core::model::Vector2D;
        using Unit = rts::core::model::Unit;
        enum class Order { Move, AttackMove, Patrol, Attack };

        explicit CloseQuarters(const std::vector<Vector2D>& townHalls = {},
                               const std::vector<rts::core::path::GridPos>& water = {})
            : sim(testMap("sim_economy.json")) {
            const auto lock = sim.world().acquireWriteLock();
            sim.units(TeamId::Player, rts::UnitType::Worker).front()->setPosition({ 100.0f, 1900.0f });  // out of the way
            for (const auto& at : townHalls) {
                sim.world().addElement(std::make_shared<rts::core::model::Building>(
                    BuildingType::TownHall, at, TeamId::Player));
            }
            sim.world().blockTiles(water);
        }
        std::shared_ptr<Unit> add(const Vector2D& at, const int team = TeamId::Player,
                                  const rts::UnitType type = rts::UnitType::Warrior) {
            auto unit = std::make_shared<Unit>(type);
            {
                const auto lock = sim.world().acquireWriteLock();
                unit->setPosition(at);
                unit->setTeamId(team);
                sim.world().addElement(unit);
            }
            sim.tick();
            return unit;
        }
        // Whether the unit gets there in time. It must not take a short cut through a structure.
        bool follows(const std::shared_ptr<Unit>& unit, const Order order, const Vector2D& to, const float seconds) {
            std::shared_ptr<Unit> enemy;
            if (order == Order::Attack) {
                enemy = add(to, TeamId::Enemy, rts::UnitType::Worker);
                const auto lock = sim.world().acquireWriteLock();
                enemy->holdPosition();  // or its player sends it to the gold
            }
            const auto from = unit->getPosition();
            sim.select(unit->entityId());
            switch (order) {
                case Order::Move: sim.send(command::MoveCommand(to)); break;
                case Order::AttackMove: sim.send(command::AttackMoveCommand(-1, to)); break;
                case Order::Patrol: sim.send(command::PatrolCommand(-1, from, to)); break;
                case Order::Attack: sim.send(command::AttackCommand(to, false, enemy->entityId())); break;
            }
            return sim.tickUntil([&] {
                throughStructures += isInStructure(sim, unit->getPosition()) ? 1 : 0;
                return enemy ? enemy->getHp() < enemy->getMaxHp() : unit->getPosition().distanceTo(to) < 40.0f;
            }, SimHarness::secondsToTicks(seconds));
        }

        SimHarness sim;
        int throughStructures { 0 };
    };

    // Design doc 14, bug AJ: paths stay two cells away from structures, so no path began right
    // next to one, and the collision rules undid every step there. The unit just stood still.
    void testUnitsNextToStructuresFollowOrders() {
        using Vector2D = CloseQuarters::Vector2D;
        using Order = CloseQuarters::Order;
        struct Case {
            const char* where;
            Vector2D from, to;  // `to` is behind the structure
        };
        const std::vector<Case> cases {
            { "north of the town hall", { 330.0f, 246.0f }, { 330.0f, 520.0f } },
            { "south of the town hall", { 310.0f, 394.0f }, { 310.0f, 120.0f } },
            { "west of the town hall", { 246.0f, 330.0f }, { 480.0f, 520.0f } },
            { "at a corner of the town hall", { 250.0f, 250.0f }, { 480.0f, 500.0f } },
            { "touching the town hall", { 384.0f, 330.0f }, { 120.0f, 330.0f } },
            { "deep in the wood", { 566.0f, 330.0f }, { 420.0f, 120.0f } },
            { "between the town hall and the wood", { 484.0f, 324.0f }, { 484.0f, 620.0f } },
        };
        const std::vector<std::pair<Order, const char*>> orders {
            { Order::Move, "a move" }, { Order::AttackMove, "an attack move" },
            { Order::Patrol, "a patrol" }, { Order::Attack, "an attack" },
        };
        for (const auto& [where, from, to] : cases) {
            for (const auto& [order, name] : orders) {
                CloseQuarters game;
                const auto unit = game.add(from);
                const bool arrived = game.follows(unit, order, to, 9.0f);
                const auto p = unit->getPosition();
                expect(arrived, std::string("a unit ") + where + " follows " + name + " order (" +
                       std::to_string(p.x) + ", " + std::to_string(p.y) + ")");
                // The one in the wood needs a moment to get out.
                expect(game.throughStructures <= (isInStructure(game.sim, from) ? 10 : 0),
                       std::string("a unit ") + where + " walks around it (" +
                       std::to_string(game.throughStructures) + " ticks inside)");
            }
        }
    }

    void testUnitsLeaveGapsBetweenBuildings() {
        // The gaps are 40, 60 and 100 px wide. In the last one the unit is not too close to either.
        for (const float gap : { 40.0f, 60.0f, 100.0f }) {
            CloseQuarters game({ { 1000.0f, 600.0f }, { 1128.0f + gap, 600.0f } });
            const auto unit = game.add({ 1064.0f + gap / 2.0f, 610.0f });
            expect(game.follows(unit, CloseQuarters::Order::Move, { 1000.0f, 900.0f }, 8.0f) &&
                       game.throughStructures == 0,
                   "a unit leaves a gap " + std::to_string(gap) + " px wide");
        }

        // Shut in by four of them, it must not walk through any.
        CloseQuarters closed({ { 1000.0f, 600.0f }, { 1128.0f, 560.0f }, { 1168.0f, 688.0f }, { 1040.0f, 728.0f } });
        const auto unit = closed.add({ 1084.0f, 644.0f });
        expect(!closed.follows(unit, CloseQuarters::Order::Move, { 1000.0f, 1000.0f }, 5.0f) &&
                   closed.throughStructures == 0 && unit->getAction() == rts::core::model::ActionType::Idle,
               "a unit that is walled in stays there");

        // The shore is so close to the hall that the straight way south leads through the water.
        std::vector<rts::core::path::GridPos> water;
        for (int x = 28; x <= 32; ++x) water.push_back({ x, 22 });
        for (const auto order : { CloseQuarters::Order::Move, CloseQuarters::Order::Attack }) {
            CloseQuarters shore({ { 1000.0f, 600.0f } }, water);
            const auto ashore = shore.add({ 980.0f, 668.0f });
            expect(shore.follows(ashore, order, { 980.0f, 900.0f }, 9.0f) && shore.throughStructures == 0,
                   "a unit between a building and the water leaves along the shore (" +
                   std::to_string(ashore->getPosition().x) + ", " + std::to_string(ashore->getPosition().y) + ")");
        }

        // It is already as close as it can get to what it is sent onto.
        CloseQuarters beside;
        const auto close = beside.add({ 320.0f, 394.0f });
        beside.follows(close, CloseQuarters::Order::Move, { 320.0f, 320.0f }, 2.0f);
        expect(close->getPosition().distanceTo({ 320.0f, 394.0f }) < 32.0f,
               "a unit next to a building it is sent onto stays there (" + std::to_string(close->getPosition().y) + ")");
        const auto mover = beside.add({ 262.0f, 388.0f });
        beside.sim.select(mover->entityId());
        beside.sim.send(command::MoveCommand({ 270.0f, 410.0f }));
        beside.sim.tick(SimHarness::secondsToTicks(1.0f));
        expect(mover->getPosition().distanceTo({ 270.0f, 410.0f }) < 2.0f, "and one can move just a few pixels there (" +
               std::to_string(mover->getPosition().x) + ", " + std::to_string(mover->getPosition().y) + ")");
    }

    // Units that overlap push each other apart. Next to a structure that must not lead into it,
    // and those that kept their distance still do.
    void testCrowdsStayOutOfStructures() {
        const float wall = 384.0f;  // the town hall ends there
        for (const float gap : { 2.0f, 50.0f }) {
            CloseQuarters game;
            std::vector<std::shared_ptr<CloseQuarters::Unit>> crowd { game.add({ 320.0f, wall + gap }) };
            for (const float x : { 310.0f, 320.0f, 330.0f }) crowd.push_back(game.add({ x, wall + gap + 6.0f }));
            float closest = 1000.0f;
            for (int t = 0; t < SimHarness::secondsToTicks(2.0f); ++t) {
                game.sim.tick();
                for (const auto& unit : crowd) closest = std::min(closest, unit->getPosition().y - wall);
            }
            expect(closest >= std::min(gap - 2.0f, 44.0f), "a crowd " + std::to_string(gap) +
                   " px from a building comes no closer (" + std::to_string(closest) + ")");
        }
    }

    // The gold ran out, so the crew stands where it brought the last of it: all in one place.
    void testIdleWorkersLeaveTheirTownHall() {
        GoldCrew game(3);
        game.sim.send(command::GatherCommand(game.gold->getPosition()));
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.gold->setRemaining(60);
            game.sim.resources(ResourceNode::ResourceType::Mana).front()->setRemaining(0);
        }
        game.work(25.0f);
        const auto isAtHall = [&](const auto& worker) {
            return worker->getPosition().distanceTo(game.hall->getPosition()) < 110.0f;
        };
        expect(game.idle() == 3 && std::ranges::all_of(game.crew, isAtHall), "without gold the crew stands at the town hall");

        const rts::core::model::Vector2D to { 760.0f, 900.0f };
        game.sim.send(command::MoveCommand(to));
        game.work(15.0f);
        expect(std::ranges::all_of(game.crew, [&](const auto& w) { return w->getPosition().distanceTo(to) < 120.0f; }),
               "and leaves it when it is sent away");
    }

    // Units that get two orders, the second one with Shift: they have to come by `kFirst` on their
    // way to `kNext`.
    class OrderChain : public CloseQuarters {
    public:
        inline static const Vector2D kStart { 700.0f, 900.0f };
        inline static const Vector2D kFirst { 1200.0f, 900.0f };
        inline static const Vector2D kNext { 1200.0f, 1400.0f };

        explicit OrderChain(const int count = 1, const rts::UnitType type = rts::UnitType::Warrior) {
            for (int i = 0; i < count; ++i) {
                units.push_back(add({ kStart.x + 60.0f * static_cast<float>(i % 4),
                                      kStart.y + 60.0f * static_cast<float>(i / 4) }, TeamId::Player, type));
            }
            sim.send(command::SelectCommand({ kStart.x - 40.0f, kStart.y - 40.0f },
                                            { kStart.x + 260.0f, kStart.y + 260.0f }));
        }
        void order(const Order kind) {
            switch (kind) {
                case Order::Move: sim.send(command::MoveCommand(kFirst)); break;
                case Order::AttackMove: sim.send(command::AttackMoveCommand(-1, kFirst)); break;
                case Order::Patrol: sim.send(command::PatrolCommand(-1, kStart, kFirst)); break;
                case Order::Attack: break;
            }
        }
        // How many come close to `kFirst` before `isDone` holds for the unit.
        int countThere(const std::function<bool(const Unit&)>& isDone, const float seconds) {
            std::vector<bool> there(units.size()), done(units.size());
            sim.tickUntil([&] {
                for (std::size_t i = 0; i < units.size(); ++i) {
                    done[i] = done[i] || isDone(*units[i]);
                    there[i] = there[i] || (!done[i] && units[i]->getPosition().distanceTo(kFirst) < 180.0f);
                }
                return std::ranges::all_of(done, std::identity {});
            }, SimHarness::secondsToTicks(seconds));
            finished = static_cast<int>(std::ranges::count(done, true));
            return static_cast<int>(std::ranges::count(there, true));
        }
        int countThere(const float seconds = 20.0f) {
            return countThere([](const Unit& unit) { return unit.getPosition().distanceTo(kNext) < 180.0f; }, seconds);
        }

        std::vector<std::shared_ptr<Unit>> units;
        int finished { 0 };  // of those countThere() looked at
    };

    // Design doc 14, bug AL: a unit looks idle until its path is there. An order given with Shift
    // began in that moment, and one of the two was lost.
    void testQueuedOrdersWaitForThePath() {
        using Order = OrderChain::Order;
        for (const auto& [name, kind] : { std::pair { "move", Order::Move }, std::pair { "attack-move", Order::AttackMove },
                                          std::pair { "patrol", Order::Patrol } }) {
            OrderChain chain;
            chain.order(kind);
            chain.sim.send(command::MoveCommand(OrderChain::kNext, true));
            expect(chain.countThere() == 1 && chain.finished == 1,
                   std::string("a unit follows its ") + name + " order before the move behind it");
        }
        for (const int ticks : { 0, 1 }) {  // a few get their path per tick
            OrderChain chain(12);
            chain.order(Order::Move);
            chain.sim.tick(ticks);
            chain.sim.send(command::MoveCommand(OrderChain::kNext, true));
            const int there = chain.countThere();
            expect(there == 12 && chain.finished == 12,
                   "a whole group follows both orders (" + std::to_string(there) + " of 12 the first one)");
        }
        {
            OrderChain chain;
            const auto enemy = chain.add(OrderChain::kNext, TeamId::Enemy, rts::UnitType::Worker);
            {
                const auto lock = chain.sim.world().acquireWriteLock();
                enemy->holdPosition();
            }
            chain.order(Order::Move);
            chain.sim.send(command::AttackCommand(OrderChain::kNext, true, enemy->entityId()));
            const int there = chain.countThere([&](const auto&) { return enemy->getHp() < enemy->getMaxHp(); }, 20.0f);
            expect(there == 1 && chain.finished == 1, "a unit moves first and attacks then");
        }
        {
            OrderChain chain(1, rts::UnitType::Worker);
            const auto gold = std::make_shared<ResourceNode>(
                OrderChain::kNext, ResourceNode::ResourceType::Gold, 1000);
            {
                const auto lock = chain.sim.world().acquireWriteLock();
                chain.sim.world().addElement(gold);
            }
            chain.sim.tick();
            chain.order(Order::Move);
            chain.sim.send(command::AttackCommand(OrderChain::kNext, true, gold->entityId()));
            const int there = chain.countThere([&](const auto&) { return gold->remaining() < 1000; }, 20.0f);
            expect(there == 1 && chain.finished == 1, "a worker moves first and gathers then");
        }
        {
            OrderChain chain;
            chain.sim.send(command::MoveCommand(OrderChain::kFirst, true));
            chain.sim.send(command::MoveCommand({ 1500.0f, 1100.0f }, true));
            chain.sim.send(command::MoveCommand(OrderChain::kNext, true));
            expect(chain.countThere() == 1 && chain.finished == 1, "an idle unit follows a chain from its first order on");
        }
        {
            OrderChain chain;
            chain.order(Order::Move);
            chain.sim.send(command::StopCommand(-1));
            chain.sim.send(command::MoveCommand(OrderChain::kNext, true));
            chain.sim.tick();
            const auto to = chain.units.front()->finalTargetWorld();
            expect(chain.units.front()->getAction() == rts::core::model::ActionType::Move &&
                   to.distanceTo(OrderChain::kNext) < 1.0f, "an order that was called off holds up nobody");
        }
    }

    // The same moment comes after every fight on the way: the unit has to find the way on.
    void testQueuedOrdersWaitForTheRestOfTheWay() {
        using Order = OrderChain::Order;
        for (const auto kind : { Order::AttackMove, Order::Patrol }) {
            const std::string name = kind == Order::Patrol ? "patrol" : "attack-move";
            OrderChain chain(6);
            const auto enemy = chain.add({ 1000.0f, 930.0f }, TeamId::Enemy, rts::UnitType::Worker);
            {
                const auto lock = chain.sim.world().acquireWriteLock();
                enemy->holdPosition();
            }
            chain.order(kind);
            chain.sim.tick(10);
            chain.sim.send(command::MoveCommand(OrderChain::kNext, true));
            const int there = chain.countThere();
            expect(enemy->getAction() == rts::core::model::ActionType::Dead, "the group on " + name + " wins its fight");
            expect(there == 6 && chain.finished == 6, "after a fight on " + name + " all go on to its goal first (" +
                   std::to_string(there) + " of 6)");
        }
    }

    // A patrol has no end, so an order behind it begins where the unit would turn around.
    void testPatrolEndsForTheNextOrder() {
        OrderChain chain;
        chain.order(OrderChain::Order::Patrol);
        const auto& unit = *chain.units.front();
        const auto isNear = [&](const rts::core::model::Vector2D& point) {
            return chain.sim.tickUntil([&] { return unit.getPosition().distanceTo(point) < 20.0f; },
                                       SimHarness::secondsToTicks(10.0f));
        };
        expect(isNear(OrderChain::kFirst) && isNear(OrderChain::kStart) && isNear(OrderChain::kFirst),
               "a patrol goes back and forth");
        chain.sim.tick(30);
        chain.sim.send(command::MoveCommand({ 700.0f, 1400.0f }, true));
        expect(isNear(OrderChain::kStart), "with an order behind it, it still goes to the end of the way");
        const bool ended = chain.sim.tickUntil([&] { return !unit.isPatrolActive(); }, 15);
        chain.sim.tick(2);  // one to find the way
        expect(ended && unit.getAction() == rts::core::model::ActionType::Move, "and then the next order begins");
        expect(isNear({ 700.0f, 1400.0f }), "which the unit follows");
        chain.sim.tick(30);
        expect(isNear({ 700.0f, 1400.0f }) && unit.getAction() == rts::core::model::ActionType::Idle,
               "the patrol does not start again");
    }

    // Paths are made anew every second, a few per tick. A unit that arrives before its turn has
    // nothing to wait for.
    void testArrivedUnitsGoOnAtOnce() {
        CloseQuarters scene;
        std::vector<std::shared_ptr<CloseQuarters::Unit>> units;
        constexpr int kGroups = 4;
        const auto corner = [](const int group) {
            return CloseQuarters::Vector2D { 600.0f, 700.0f + 280.0f * static_cast<float>(group) };
        };
        for (int i = 0; i < kGroups * 20; ++i) {
            const auto from = corner(i / 20);
            units.push_back(scene.add({ from.x + 56.0f * static_cast<float>(i % 5),
                                        from.y + 56.0f * static_cast<float>(i % 20 / 5) }));
        }
        for (int group = 0; group < kGroups; ++group) {
            const auto from = corner(group);
            scene.sim.send(command::SelectCommand({ from.x - 25.0f, from.y - 25.0f }, { from.x + 250.0f, from.y + 195.0f }));
            scene.sim.send(command::MoveCommand({ from.x + 700.0f, from.y + 80.0f }));
            scene.sim.send(command::MoveCommand({ from.x + 100.0f, from.y + 80.0f }, true));
        }
        scene.sim.tick(30);  // all are on their way
        int arrived = 0;
        int waited = 0;
        scene.sim.tickUntil([&] {
            arrived = static_cast<int>(std::ranges::count_if(units, [](const auto& unit) { return !unit->hasQueuedOrders(); }));
            waited += static_cast<int>(std::ranges::count_if(units, [](const auto& unit) {
                return unit->hasQueuedOrders() && unit->getAction() == rts::core::model::ActionType::Idle;
            }));
            return arrived == kGroups * 20;
        }, SimHarness::secondsToTicks(20.0f));
        expect(arrived == kGroups * 20 && waited == 0, "units that arrive go on at once (" + std::to_string(arrived) +
               " arrived, " + std::to_string(waited) + " ticks of waiting)");
    }

    // A building that goes up right on a route: the workers find a new one.
    void testWorkersAvoidNewBuildingOnRoute() {
        SimHarness sim(testMap("sim_worker_river.json"));
        orderGather(sim, kGoldAcrossRiver, 3);
        expect(sim.tickUntil([&] {
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            return std::any_of(workers.begin(), workers.end(), [](const auto& worker) {
                return worker->hasWorkRoute();
            });
        }, SimHarness::secondsToTicks(5.0f)), "workers take a route to the gold across the river");
        {
            // Between the workers and the bridge, all the way to the river bank.
            const auto lock = sim.world().acquireWriteLock();
            sim.world().addElement(std::make_shared<rts::core::model::Building>(
                BuildingType::Barracks, rts::core::model::Vector2D { 848.0f, 1456.0f }, TeamId::Player));
        }
        sim.tick(SimHarness::secondsToTicks(0.5f));
        {
            // Looks at the routes, because a wall can also be passed by sliding along it.
            const auto lock = sim.world().acquireReadLock();
            const auto fixed = [](const rts::core::model::Vector2D& p) {
                return rts::core::sim::FixedVec2 { rts::core::sim::Fixed::fromFloat(p.x),
                                                   rts::core::sim::Fixed::fromFloat(p.y) };
            };
            const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks).back();
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            expect(std::none_of(workers.begin(), workers.end(), [&](const auto& worker) {
                return worker->hasWorkRoute() && rts::core::path::segmentCrossesRect(
                    fixed(worker->getPosition()),
                    fixed(sim.world().gridTransform().gridToWorldCenter(worker->nextWorkRouteCell())),
                    fixed(barracks->getPosition()), barracks->bodyHalfExtents());
            }), "a new building on a route makes workers plan again");
        }
        const auto walks = watchWorkers(sim, 60.0f);
        const int gained = sim.economy(TeamId::Player).gold - 500;
        expect(walks.inWater == 0 && walks.inStructures == 0, "workers walk around a new building on their route (" +
               std::to_string(walks.inWater) + " unit-ticks in the water, " +
               std::to_string(walks.inStructures) + " inside structures)");
        expect(gained >= 80, "they keep delivering (" + std::to_string(gained) + ")");
    }

    // Nobody can walk to the island: the worker goes as far as the shore and stops, and
    // no worker looking for gold by itself picks it, although it is the closest.
    void testWorkersLeaveOutOfReachGoldAlone() {
        SimHarness sim(testMap("sim_worker_river.json"));
        orderGather(sim, kGoldOnIsland, 1);
        const auto walks = watchWorkers(sim, 15.0f);
        const auto lock = sim.world().acquireReadLock();
        const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
        expect(walks.inWater == 0, "a worker stays out of the moat (" + std::to_string(walks.inWater) + " ticks inside)");
        const auto stopped = workers.front()->getPosition();
        expect(workers.front()->getAction() == rts::core::model::ActionType::Idle && stopped.x < 620.0f,
               "a worker sent to gold out of reach stops at the shore (x " + std::to_string(stopped.x) + ")");
        const auto pick = rts::core::manager::queries::findClosestAvailableResource(
            sim.world(), ResourceNode::ResourceType::Gold, *workers.back());
        expect(pick && pick->getPosition().x == kGoldAcrossRiver.x, "a worker choosing gold picks one it can walk to");
    }

    // Both drop-offs are the player's. The one across the river is closer to the mine in
    // a straight line, but not on foot.
    void testWorkersUseTheDropOffNearestOnFoot() {
        SimHarness sim(testMap("sim_worker_river.json"));
        {
            const auto lock = sim.world().acquireWriteLock();
            sim.world().addElement(std::make_shared<rts::core::model::Building>(
                BuildingType::TownHall, rts::core::model::Vector2D { 1408.0f, 1536.0f }, TeamId::Player));
        }
        orderGather(sim, kGoldAcrossRiver, 1);
        const bool delivered = sim.tickUntil([&] {
            return sim.economy(TeamId::Player).gold >= 520;
        }, SimHarness::secondsToTicks(40.0f));
        const auto lock = sim.world().acquireReadLock();
        const auto worker = sim.units(TeamId::Player, rts::UnitType::Worker).front();
        expect(delivered && worker->getPosition().x > 960.0f,
               "a worker brings its gold to the town hall on its side of the river (x " +
               std::to_string(worker->getPosition().x) + ")");
    }

    void testBuildOrdersNeedAWayThere() {
        SimHarness sim(testMap("sim_worker_river.json"));
        rts::core::ecs::EntityId workerId {};
        {
            const auto lock = sim.world().acquireReadLock();
            workerId = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
        }
        const auto barracks = rts::test::buildingId("barracks");
        const auto finished = [&] {
            const auto all = sim.buildings(TeamId::Player, BuildingType::Barracks);
            return std::count_if(all.begin(), all.end(), [](const auto& b) { return b->isComplete(); });
        };
        const rts::core::model::Vector2D island { 320.0f, 320.0f };
        digMoat(sim, island);
        sim.select(workerId);
        sim.send(command::BuildCommand(barracks, island));
        {
            const auto lock = sim.world().acquireReadLock();
            expect(sim.buildings(TeamId::Player, BuildingType::Barracks).size() == 1 &&
                   sim.economy(TeamId::Player).gold == 500,
                   "a site on the island is refused, and costs nothing");
        }
        sim.send(command::BuildCommand(barracks, { 1088.0f, 1024.0f }));
        const auto walks = watchWorkers(sim, 35.0f);
        const auto lock = sim.world().acquireReadLock();
        expect(finished() == 2, "a worker builds a barracks across the river");
        expect(walks.inWater == 0, "it takes the bridge (" + std::to_string(walks.inWater) + " ticks in the water)");
    }

    // With 64 px tiles the walls of a Town Hall are farther from its center than workers
    // reach. They used to bounce off without ever delivering or building anything.
    void testWorkersOnLargeTiles() {
        SimHarness sim(testMap("sim_siege_large_tiles.json"));
        rts::core::ecs::EntityId workerId {};
        {
            const auto lock = sim.world().acquireWriteLock();
            auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
            worker->setPosition({ 512.0f, 736.0f });
            worker->setTeamId(TeamId::Player);
            sim.world().addElement(worker);
            workerId = worker->entityId();
            sim.world().addElement(std::make_shared<rts::core::model::Building>(
                BuildingType::TownHall, rts::core::model::Vector2D { 512.0f, 512.0f }, TeamId::Player));
            sim.world().addElement(std::make_shared<ResourceNode>(
                rts::core::model::Vector2D { 960.0f, 704.0f }, ResourceNode::ResourceType::Gold, 500));
            auto economy = sim.world().playerResources(TeamId::Player);
            economy.gold = 150;
            economy.mana = 200;
            sim.world().setPlayerResources(TeamId::Player, economy);
        }
        sim.select(workerId);
        sim.send(command::GatherCommand(rts::core::model::Vector2D { 960.0f, 704.0f }));
        expect(sim.tickUntil([&] { return sim.economy(TeamId::Player).gold >= 170; },
                             SimHarness::secondsToTicks(30.0f)),
               "a worker delivers gold on a map with 64 px tiles");
        sim.send(command::BuildCommand(rts::test::buildingId("barracks"), { 736.0f, 992.0f }));
        expect(sim.tickUntil([&] {
            const auto barracks = sim.buildings(TeamId::Player, BuildingType::Barracks);
            return !barracks.empty() && barracks.back()->isComplete();
        }, SimHarness::secondsToTicks(40.0f)), "and builds a barracks there");
    }

    void testSaveLoadKeepsWorkRoute() {
        const auto saveDir = tempSaveDir("work_route");
        SimHarness reference(siegeConfig("sim_worker_river.json", saveDir));
        SimHarness loaded(siegeConfig("sim_worker_river.json", saveDir));
        const auto routes = [](SimHarness& sim) {
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            return std::count_if(workers.begin(), workers.end(), [](const auto& w) { return w->hasWorkRoute(); });
        };
        for (auto* sim : { &reference, &loaded }) {
            orderGather(*sim, kGoldAcrossRiver, 3);
            expect(sim->tickUntil([&] { return routes(*sim) == 3; }, SimHarness::secondsToTicks(5.0f)),
                   "three workers take a route over the bridge");
        }
        loaded.send(command::SaveGameCommand());
        loaded.send(command::LoadGameCommand());
        {
            const auto lock = loaded.world().acquireReadLock();
            expect(routes(loaded) == 3, "loading restores the routes of workers");
        }
        for (auto* sim : { &reference, &loaded }) {
            sim->tick(SimHarness::secondsToTicks(30.0f));
        }
        expect(loaded.worldHash() == reference.worldHash(),
               "save/load on a work route continues exactly like an uninterrupted run");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // An idle worker has no destination. Pushed against a wall, it used to get a path
    // around it to (0, 0), the corner of the map.
    void testPushedIdleWorkersStay() {
        SimHarness sim(testMap("sim_worker_river.json"));
        const rts::core::model::Vector2D beside { 724.0f, 1216.0f };  // the Town Hall's wall is at x 704
        {
            const auto lock = sim.world().acquireWriteLock();
            const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
            workers[0]->setPosition(beside);
            workers[1]->setPosition({ beside.x + 10.0f, beside.y });
        }
        sim.tick(SimHarness::secondsToTicks(8.0f));
        const auto lock = sim.world().acquireReadLock();
        const auto workers = sim.units(TeamId::Player, rts::UnitType::Worker);
        for (std::size_t i = 0; i < 2; ++i) {
            const auto p = workers[i]->getPosition();
            expect(workers[i]->getAction() == rts::core::model::ActionType::Idle &&
                   std::hypot(p.x - beside.x, p.y - beside.y) < 100.0f,
                   "an idle worker pushed against a wall stays there (" +
                   std::to_string(p.x) + ", " + std::to_string(p.y) + ")");
        }
    }

    // Units do not walk around the dead, and that must not change by loading a save.
    void testLoadingLeavesNoCorpsesInTheWay() {
        const auto saveDir = tempSaveDir("corpse");
        SimHarness sim(siegeConfig("sim_worker_river.json", saveDir));
        rts::core::path::GridPos cell {};
        {
            const auto lock = sim.world().acquireWriteLock();
            const auto worker = sim.units(TeamId::Player, rts::UnitType::Worker).front();
            cell = sim.world().gridTransform().worldToGrid(worker->getPosition());
            expect(sim.world().isUnitCellOccupied(cell.x, cell.y), "a live worker occupies its tile");
            worker->takeDamage(10000.0f, nullptr);
        }
        const auto isFree = [&] {
            const auto lock = sim.world().acquireReadLock();
            return !sim.world().isUnitCellOccupied(cell.x, cell.y);
        };
        sim.tick();
        expect(isFree(), "a dead worker frees its tile");
        sim.send(command::SaveGameCommand());
        sim.send(command::LoadGameCommand());
        expect(isFree(), "and the tile is still free after loading");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Enemies are noticed by the edge of their body. With 64 px tiles the center of a
    // Town Hall is farther from its own walls than the acquire radius.
    void testAttackMoveNoticesLargeBuilding() {
        SimHarness sim(testMap("sim_siege_large_tiles.json"));
        sim.send(command::SelectCommand({ 850.0f, 1400.0f }, { 950.0f, 1660.0f }));
        sim.send(command::AttackMoveCommand(-1, { 1536.0f, 1536.0f }));
        sim.tick(SimHarness::secondsToTicks(20.0f));
        const auto lock = sim.world().acquireReadLock();
        const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
        expect(!halls.empty() && halls.front()->getHp() < halls.front()->getMaxHp(),
               "attack-moving workers attack the building they were sent to");
    }

    // Same scenario and commands twice must give the same WorldHash (same
    // build, same machine), which replays rely on.
    void testDeterministicReplayOfScenario() {
        const auto run = [] {
            SimHarness sim(testMap("sim_combat.json"));
            rts::core::model::Vector2D hallPos {};
            {
                const auto lock = sim.world().acquireReadLock();
                const auto halls = sim.buildings(TeamId::Enemy, BuildingType::TownHall);
                if (halls.empty()) return std::uint64_t { 0 };
                hallPos = halls.front()->getPosition();
            }
            sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1120.0f }));
            sim.send(command::AttackMoveCommand(-1, hallPos));
            sim.tick(SimHarness::secondsToTicks(20.0f));
            const auto lock = sim.world().acquireReadLock();
            return sim.world().worldHash();
        };
        const auto first = run();
        const auto second = run();
        expect(first != 0 && first == second, "identical scenario runs produce identical WorldHash");
    }

    rts::core::app::MatchConfig combatConfig(const std::string& saveDir) {
        rts::core::app::MatchConfig config;
        config.mapPath = testMap("sim_combat.json");
        config.enemyAiPassive = false;
        config.recordReplay = false;
        config.saveDirectory = saveDir;
        return config;
    }

    void startCombat(SimHarness& sim) {
        sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1120.0f }));
        sim.send(command::AttackMoveCommand(-1, { 1400.0f, 1400.0f }));
    }

    // Quick-save mid-fight (a dead unit still in the world, arrows in flight,
    // units walking paths), play on, then quick-load: the world must match the
    // saved one exactly (save format v4).
    void testSaveLoadRestoresWorldHash() {
        const auto saveDir = tempSaveDir("save");
        SimHarness sim(combatConfig(saveDir));
        startCombat(sim);
        sim.tick(SimHarness::secondsToTicks(10.0f));
        {
            const auto lock = sim.world().acquireReadLock();
            expect(!sim.world().projectiles().empty(), "save point has arrows in flight");
        }
        const auto savedHash = sim.worldHash();
        sim.send(command::SaveGameCommand());
        expect(std::filesystem::exists(std::filesystem::path(saveDir) / "quicksave.json"),
               "quick-save writes to MatchConfig::saveDirectory");

        sim.tick(SimHarness::secondsToTicks(4.0f));
        expect(sim.worldHash() != savedHash, "simulation advanced after the save");
        sim.send(command::LoadGameCommand());
        expect(sim.worldHash() == savedHash, "quick-load restores the saved WorldHash");

        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // F6 record -> F6 stop -> F7 play: playback must reproduce the recorded
    // WorldHash at every sampled tick until the recording ends.
    void testReplayPlaybackMatchesRecording() {
        const auto saveDir = tempSaveDir("replay");
        SimHarness sim(combatConfig(saveDir));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        startCombat(sim);

        constexpr int kTicks = 900;
        constexpr int kSample = 60;
        std::vector<std::uint64_t> recorded;
        for (int t = 1; t <= kTicks; ++t) {
            sim.tick();
            if (t % kSample == 0) recorded.push_back(sim.worldHash());
        }
        sim.send(command::ToggleRecordCommand());  // stop + save replay.json
        expect(std::filesystem::exists(std::filesystem::path(saveDir) / "replay.json"),
               "F6 replay slot writes to MatchConfig::saveDirectory");

        sim.send(command::PlayReplayCommand());
        int mismatches = 0;
        for (int t = 1; t <= kTicks; ++t) {
            sim.tick();
            if (t % kSample == 0 && sim.worldHash() != recorded[static_cast<std::size_t>(t / kSample - 1)]) {
                ++mismatches;
            }
        }
        expect(mismatches == 0, "replay playback matches the recording at every sample (" +
               std::to_string(mismatches) + " mismatches)");

        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Design doc 14, bug AA: picking one unit by its portrait was not recorded, so the playback
    // gave the next order to everyone who had been selected before.
    void testReplayKeepsPortraitSelection() {
        const auto saveDir = tempSaveDir("replay_portrait");
        SimHarness sim(combatConfig(saveDir));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1120.0f }));
        rts::core::ecs::EntityId one {};
        {
            const auto lock = sim.world().acquireReadLock();
            one = sim.units(TeamId::Player, rts::UnitType::Warrior).front()->entityId();
        }
        sim.select(one);
        sim.send(command::MoveCommand({ 700.0f, 700.0f }));
        const int ticks = SimHarness::secondsToTicks(5.0f);
        sim.tick(ticks);
        const auto recorded = sim.worldHash();
        sim.send(command::ToggleRecordCommand());  // stop + save

        sim.send(command::PlayReplayCommand());
        sim.tick(ticks);
        expect(sim.worldHash() == recorded, "a replay knows which unit was picked by its portrait");

        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Selecting the army takes all of it and nothing else: more than the 24 of a drag box, but
    // no workers and nobody else's units.
    void testSelectArmyTakesAllOfIt() {
        using rts::core::model::Unit;
        SimHarness sim(testMap("sim_big_group.json"));  // 24 warriors
        {
            const auto lock = sim.world().acquireWriteLock();
            const auto add = [&](const rts::UnitType type, const int team, const int count, const float y) {
                for (int i = 0; i < count; ++i) {
                    auto unit = std::make_shared<Unit>(type);
                    unit->setPosition({ 300.0f + 60.0f * static_cast<float>(i), y });
                    unit->setTeamId(team);
                    sim.world().addElement(unit);
                }
            };
            add(rts::UnitType::Archer, TeamId::Player, 8, 300.0f);
            add(rts::UnitType::Worker, TeamId::Player, 2, 400.0f);
            add(rts::UnitType::Warrior, TeamId::Enemy, 1, 2600.0f);
        }
        sim.tick();
        const auto selected = [&] {
            const auto lock = sim.world().acquireReadLock();
            return sim.all<Unit>([](const Unit& unit) { return unit.state().selected; });
        };
        const auto isArmy = [](const auto& units, const std::size_t count) {
            return units.size() == count && std::ranges::all_of(units, [](const auto& unit) {
                return unit->getTeamId() == TeamId::Player && unit->typeId() != rts::test::unitId("worker");
            });
        };
        sim.send(command::SelectArmyCommand());
        expect(isArmy(selected(), 32), "the whole army is selected, 32 units");

        sim.send(command::MoveCommand({ 1500.0f, 900.0f }));
        sim.tick(10);  // only some of the ways are searched on each tick
        expect(std::ranges::all_of(selected(), [](const auto& unit) { return isMoving(*unit); }),
               "all of the army follows an order");

        rts::core::ecs::EntityId worker {};
        {
            const auto lock = sim.world().acquireWriteLock();
            worker = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
            for (const auto& archer : sim.units(TeamId::Player, rts::UnitType::Archer)) archer->takeDamage(9999.0f, nullptr);
        }
        sim.select(worker);
        sim.send(command::SelectArmyCommand());
        expect(isArmy(selected(), 24), "the dead are not selected, nor what was selected before");

        sim.select(worker);
        {
            const auto lock = sim.world().acquireWriteLock();
            for (const auto& warrior : sim.units(TeamId::Player, rts::UnitType::Warrior)) warrior->takeDamage(9999.0f, nullptr);
        }
        sim.send(command::SelectArmyCommand());
        const auto left = selected();
        expect(left.size() == 1 && left.front()->entityId() == worker, "without an army the selection stays");
    }

    void testReplayKeepsArmySelection() {
        const auto saveDir = tempSaveDir("replay_army");
        SimHarness sim(combatConfig(saveDir));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        sim.send(command::SelectArmyCommand());
        sim.send(command::MoveCommand({ 700.0f, 700.0f }));
        const int ticks = SimHarness::secondsToTicks(5.0f);
        sim.tick(ticks);
        const auto recorded = sim.worldHash();
        sim.send(command::ToggleRecordCommand());  // stop + save

        sim.send(command::PlayReplayCommand());
        sim.tick(ticks);
        expect(sim.worldHash() == recorded, "a replay selects the army again");

        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // An idle worker has nothing left to do. One between two orders is not idle.
    void testIdleWorkers() {
        using rts::core::model::Unit;
        SimHarness sim(testMap("sim_big_group.json"));
        std::vector<std::shared_ptr<Unit>> workers;
        {
            const auto lock = sim.world().acquireWriteLock();
            for (int i = 0; i < 5; ++i) {
                auto worker = std::make_shared<Unit>(rts::UnitType::Worker);
                worker->setPosition({ 300.0f + 100.0f * static_cast<float>(i), 300.0f });
                worker->setTeamId(i == 4 ? TeamId::Enemy : TeamId::Player);
                sim.world().addElement(worker);
                workers.push_back(std::move(worker));
            }
            sim.world().addElement(std::make_shared<ResourceNode>(
                rts::core::model::Vector2D { 900.0f, 1400.0f }, ResourceNode::ResourceType::Gold, 5000));
        }
        const auto idle = [&] {
            const auto lock = sim.world().acquireReadLock();
            return rts::core::manager::queries::idleWorkers(sim.world(), TeamId::Player);
        };
        const auto idleAre = [&](const std::vector<std::size_t>& expected) {
            const auto now = idle();
            return std::ranges::equal(now, expected, {}, {}, [&](const std::size_t i) { return workers[i]; });
        };
        sim.tick();
        expect(idleAre({ 0, 1, 2, 3 }), "every worker of the player is idle at first, none of the enemy");

        sim.select(workers[1]->entityId());
        sim.send(command::GatherCommand(rts::core::model::Vector2D { 900.0f, 1400.0f }));
        sim.select(workers[2]->entityId());
        sim.send(command::MoveCommand({ 500.0f, 600.0f }));
        sim.send(command::MoveCommand({ 700.0f, 600.0f }, true));  // the next one, on arrival
        sim.tick();
        expect(idleAre({ 0, 3 }), "workers with an order are not idle");
        const int limit = SimHarness::secondsToTicks(10.0f);
        int ticks = 0;
        for (; ticks < limit && !idleAre({ 0, 2, 3 }); ++ticks) sim.tick();
        // Not at the first of its two places already.
        expect(ticks < limit && workers[2]->getPosition().distanceTo({ 700.0f, 600.0f }) < 40.0f,
               "a worker is idle again after its last order (" + std::to_string(ticks) + " ticks)");

        sim.select(workers[0]->entityId());
        sim.send(command::HoldPositionCommand(-1));
        {
            const auto lock = sim.world().acquireWriteLock();
            workers[3]->takeDamage(9999.0f, nullptr);
        }
        sim.tick();
        expect(idleAre({ 2 }), "neither a worker on hold nor a dead one is idle");
    }

    // Only a few units get their way per tick. The rest of a big group stands still until then,
    // but has an order: the button and F1 must not offer those workers.
    void testWorkersWaitingForAWayAreNotIdle() {
        SimHarness sim(testMap("sim_big_group.json"));
        constexpr int kCount = 12;
        std::vector<std::shared_ptr<rts::core::model::Unit>> workers;
        {
            const auto lock = sim.world().acquireWriteLock();
            for (int i = 0; i < kCount; ++i) {
                auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                worker->setPosition({ 300.0f + 70.0f * static_cast<float>(i % 4), 300.0f + 70.0f * static_cast<float>(i / 4) });
                worker->setTeamId(TeamId::Player);
                sim.world().addElement(worker);
                workers.push_back(std::move(worker));
            }
        }
        sim.tick();
        sim.send(command::SelectCommand({ 250.0f, 250.0f }, { 600.0f, 500.0f }));
        const auto idle = [&] {
            const auto lock = sim.world().acquireReadLock();
            return rts::core::manager::queries::idleWorkers(sim.world(), TeamId::Player).size();
        };
        expect(idle() == kCount, "all workers of the group are idle at first");
        sim.send(command::MoveCommand({ 700.0f, 900.0f }));
        expect(idle() == 0, "no worker is idle right after the order");
        sim.tick();
        const auto waiting = std::ranges::count_if(workers, [](const auto& worker) {
            return worker->getAction() == rts::core::model::ActionType::Idle;
        });
        expect(waiting > 0, "some of the group still wait for their way");
        expect(idle() == 0, "workers that wait for their way are not idle");
        sim.send(command::StopCommand(-1));
        expect(idle() == kCount, "workers told to stop are idle, whether they had set off or not");
    }

    // The same group saved at that moment: everyone still leaves after the load.
    void testSaveKeepsWaitingOrders() {
        const auto saveDir = tempSaveDir("waiting_orders");
        SimHarness sim({ .mapPath = testMap("sim_big_group.json"), .enemyAiPassive = true, .recordReplay = false,
                         .saveDirectory = saveDir });
        {
            const auto lock = sim.world().acquireWriteLock();
            for (int i = 0; i < 12; ++i) {
                auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                worker->setPosition({ 300.0f + 70.0f * static_cast<float>(i % 4), 300.0f + 70.0f * static_cast<float>(i / 4) });
                worker->setTeamId(TeamId::Player);
                sim.world().addElement(worker);
            }
        }
        sim.tick();
        sim.send(command::SelectCommand({ 250.0f, 250.0f }, { 600.0f, 500.0f }));
        sim.send(command::MoveCommand({ 700.0f, 900.0f }));
        sim.tick();
        sim.send(command::MoveCommand({ 300.0f, 1100.0f }, true));  // has to wait as well
        sim.send(command::SaveGameCommand());
        sim.tick(60);
        const auto uninterrupted = sim.worldHash();
        sim.send(command::LoadGameCommand());
        sim.tick(60);
        expect(sim.worldHash() == uninterrupted, "units that waited for their way in a save still leave");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    // Save 10s into the fight (a dead unit lingers, arrows in flight), load,
    // and continue: the match must play out exactly like an uninterrupted run.
    void testSaveLoadContinuation() {
        constexpr float kBefore = 10.0f;
        constexpr float kAfter = 20.0f;
        std::uint64_t reference = 0;
        {
            SimHarness sim(combatConfig(tempSaveDir("ref")));
            startCombat(sim);
            sim.tick(SimHarness::secondsToTicks(kBefore + kAfter));
            reference = sim.worldHash();
        }
        const auto saveDir = tempSaveDir("continue");
        SimHarness sim(combatConfig(saveDir));
        startCombat(sim);
        sim.tick(SimHarness::secondsToTicks(kBefore));
        sim.send(command::SaveGameCommand());
        sim.send(command::LoadGameCommand());
        sim.tick(SimHarness::secondsToTicks(kAfter));
        expect(sim.worldHash() == reference,
               "save/load mid-fight continues exactly like an uninterrupted run");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    rts::core::model::PlayerSlot slot(const int id, const int alliance,
                                      const rts::core::model::PlayerController controller) {
        return rts::core::model::PlayerSlot {
            id, alliance, controller, rts::core::model::defaultPlayerColor(id), false };
    }

    bool fogVisibleAt(const rts::core::world::GameWorld& world, const int playerId,
                      const rts::core::model::Vector2D& pos) {
        const auto cell = world.gridTransform().worldToGrid(pos);
        return world.fog(playerId).get(cell.x, cell.y) == rts::core::map::FogOfWar::State::Visible;
    }

    // Four AI players, one per corner, free-for-all: each runs its own economy
    // and vision, and they end up fighting each other (roadmap M0-E3 done
    // criterion: 3+ AIs, no crash, separate resources and fog).
    void testFourPlayerFreeForAll() {
        using rts::core::model::PlayerController;
        rts::core::app::MatchConfig config;
        config.mapPath = testMap("sim_ffa4.json");
        config.recordReplay = false;
        config.localPlayerId = 1;  // spectating player 1's view; every slot is AI
        for (int id = 1; id <= 4; ++id) {
            config.players.push_back(slot(id, id, PlayerController::Ai));
        }
        SimHarness sim(config);

        std::vector<rts::core::model::Vector2D> halls(5);
        {
            const auto lock = sim.world().acquireReadLock();
            expect(sim.world().players().size() == 4, "FFA map creates 4 player slots");
            for (int id = 1; id <= 4; ++id) {
                expect(sim.world().isAiControlled(id), "every FFA slot is AI-controlled");
                expect(sim.economy(id).gold == 500, "each player starts with its own 500 gold");
                const auto hall = sim.buildings(id, BuildingType::TownHall);
                expect(hall.size() == 1, "each player owns one Town Hall");
                if (!hall.empty()) halls[static_cast<std::size_t>(id)] = hall.front()->getPosition();
            }
            for (int a = 1; a <= 4; ++a) {
                for (int b = 1; b <= 4; ++b) {
                    expect(sim.world().areEnemies(a, b) == (a != b), "FFA: every other player is an enemy");
                }
            }
        }

        sim.tick();
        {
            const auto lock = sim.world().acquireReadLock();
            expect(fogVisibleAt(sim.world(), 1, halls[1]) && !fogVisibleAt(sim.world(), 1, halls[4]),
                   "player 1 sees its own base but not player 4's");
            expect(fogVisibleAt(sim.world(), 4, halls[4]) && !fogVisibleAt(sim.world(), 4, halls[1]),
                   "player 4 has its own fog");
        }

        // Run until some player loses a unit or building to an enemy attack.
        const auto anyCombatLoss = [&] {
            for (const auto& element : sim.world().getElements()) {
                const auto ge = std::dynamic_pointer_cast<rts::core::model::IGameElement>(element);
                if (ge && ge->getTeamId() != TeamId::Neutral &&
                    ge->getAction() == rts::core::model::ActionType::Dead) {
                    return true;
                }
            }
            return false;
        };
        const bool fought = sim.tickUntil(anyCombatLoss, SimHarness::secondsToTicks(300.0f));
        expect(fought, "the four AIs attack each other within 5 minutes");

        const auto lock = sim.world().acquireReadLock();
        int economiesMoved = 0;
        for (int id = 1; id <= 4; ++id) {
            const auto& e = sim.economy(id);
            if (e.gold != 500 || e.mana != 300) ++economiesMoved;
        }
        expect(economiesMoved == 4, "all four AI economies run independently (" +
               std::to_string(economiesMoved) + "/4 changed)");
        std::cout << "[rts_sim_scenarios] FFA after " << sim.world().currentTick() << " ticks:";
        for (int id = 1; id <= 4; ++id) {
            std::cout << " p" << id << " gold=" << sim.economy(id).gold
                      << " food=" << sim.economy(id).foodUsed
                      << (sim.world().player(id)->eliminated ? " (out)" : "");
        }
        std::cout << '\n';
    }

    // 2v2: players 1+2 vs 3+4. Allies never target each other, share vision,
    // and win together once both enemy Town Halls fall.
    void testAlliances() {
        using rts::core::model::PlayerController;
        rts::core::app::MatchConfig config;
        config.mapPath = testMap("sim_alliances.json");
        config.recordReplay = false;
        config.players = {
            slot(1, 1, PlayerController::Human), slot(2, 1, PlayerController::Human),
            slot(3, 2, PlayerController::Human), slot(4, 2, PlayerController::Human)
        };
        SimHarness sim(config);

        rts::core::model::Vector2D scoutPos {};
        {
            const auto lock = sim.world().acquireReadLock();
            const auto& w = sim.world();
            expect(!w.areEnemies(1, 2) && w.areAllies(1, 2), "players 1 and 2 are allies");
            expect(w.areEnemies(1, 3) && w.areEnemies(2, 4), "the two alliances are enemies");
            expect(!w.areEnemies(3, 4), "players 3 and 4 are allies");
            const auto p1 = sim.units(1, rts::UnitType::Warrior);
            const auto p2 = sim.units(2, rts::UnitType::Warrior);
            const auto p3 = sim.units(3, rts::UnitType::Warrior);
            if (!p1.empty() && !p2.empty() && !p3.empty()) {
                expect(!p1.front()->canAttackTarget(p2.front().get()), "a unit cannot target an ally");
                expect(p1.front()->canAttackTarget(p3.front().get()), "a unit can target an enemy alliance");
            }
            const auto scouts = sim.units(2, rts::UnitType::Worker);
            if (!scouts.empty()) scoutPos = scouts.front()->getPosition();
        }

        sim.tick();
        {
            const auto lock = sim.world().acquireReadLock();
            expect(fogVisibleAt(sim.world(), 1, scoutPos), "player 1 sees through its ally's scout");
            expect(!fogVisibleAt(sim.world(), 3, scoutPos), "the enemy alliance does not");
        }

        // Idle units auto-engage: the lone player-3 warrior should fall to the
        // four allied warriors, and the allies must never fight each other.
        const bool enemyDown = sim.tickUntil([&] {
            return sim.units(3, rts::UnitType::Warrior).empty();
        }, SimHarness::secondsToTicks(30.0f));
        {
            const auto lock = sim.world().acquireReadLock();
            expect(enemyDown, "the allied warriors kill the enemy warrior");
            expect(sim.units(1, rts::UnitType::Warrior).size() == 2 &&
                   sim.units(2, rts::UnitType::Warrior).size() == 2,
                   "no allied warrior is lost (no friendly fire between allies)");
        }

        // Knock out both enemy halls: the 1+2 alliance wins together.
        {
            const auto lock = sim.world().acquireWriteLock();
            for (const int enemy : { 3, 4 }) {
                for (const auto& hall : sim.buildings(enemy, BuildingType::TownHall)) {
                    hall->takeDamage(hall->getMaxHp() * 2.0f, nullptr);
                }
            }
        }
        sim.tick();
        const auto lock = sim.world().acquireReadLock();
        expect(sim.world().player(3)->eliminated && sim.world().player(4)->eliminated,
               "both enemy players are eliminated without a Town Hall");
        expect(!sim.world().player(2)->eliminated, "the ally stays in the game");
        expect(sim.world().gameResult() == rts::core::world::GameResult::Victory,
               "the local alliance wins once every enemy is eliminated");
    }

    // sim_alliances.json with player 2 as an ally (alliance 1) or an enemy of player 1. Player
    // 2's worker is on its way and its Town Hall trains, so an order to stop or cancel would show.
    struct NeighborBase {
        explicit NeighborBase(const int allianceOfPlayer2) : sim(rules(allianceOfPlayer2)) {
            {
                const auto lock = sim.world().acquireWriteLock();
                auto& world = sim.world();
                ownWorker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                ownWorker->setPosition({ 700.0f, 300.0f });
                ownWorker->setTeamId(1);
                world.addElement(ownWorker);
                world.addElement(std::make_shared<ResourceNode>(kGold, ResourceNode::ResourceType::Gold, 500));
                for (const int player : { 1, 2 }) {
                    auto economy = world.playerResources(player);
                    economy.gold = 1000;
                    economy.mana = 1000;
                    world.setPlayerResources(player, economy);
                }
                ownHall = sim.buildings(1, BuildingType::TownHall).front();
                hall = sim.buildings(2, BuildingType::TownHall).front();
                hall->trainUnit(rts::test::unitId("worker"));
                worker = sim.units(2, rts::UnitType::Worker).front();
                worker->moveTo({ 1500.0f, 1500.0f });
            }
            sim.tick();
        }

        static rts::core::app::MatchConfig rules(const int allianceOfPlayer2) {
            using rts::core::model::PlayerController;
            rts::core::app::MatchConfig config;
            config.mapPath = testMap("sim_alliances.json");
            config.recordReplay = false;
            config.players = {
                slot(1, 1, PlayerController::Human), slot(2, allianceOfPlayer2, PlayerController::Human),
                slot(3, 3, PlayerController::Human), slot(4, 3, PlayerController::Human)
            };
            return config;
        }

        // Player 2's element first, then the player's own with Shift.
        void selectBoth(const rts::core::model::IGameElement& theirs,
                        const rts::core::model::IGameElement& own) {
            sim.select(theirs.entityId());
            const auto at = own.getPosition();
            sim.send(command::SelectCommand(at, at, true));
            expect(theirs.state().selected && own.state().selected, "Shift adds to a selected enemy");
        }

        static inline const rts::core::model::Vector2D kGold { 1300.0f, 600.0f };

        SimHarness sim;
        std::shared_ptr<rts::core::model::Unit> worker, ownWorker;
        std::shared_ptr<rts::core::model::Building> hall, ownHall;
    };

    // Design doc 14, bug Z: anything that can be selected took orders, so the player could
    // walk enemy units away and train units from enemy buildings with the enemy's gold.
    void testOnlyTheOwnerGivesOrders() {
        const rts::core::model::Vector2D spot { 1200.0f, 800.0f };
        const rts::core::model::Vector2D playersHall { 200.0f, 200.0f };
        const auto barracks = rts::test::buildingId("barracks");
        const auto workerType = rts::test::unitId("worker");

        for (const int alliance : { 1, 2 }) {
            const auto hashAfter = [&](const std::function<void(NeighborBase&)>& input) {
                NeighborBase base(alliance);
                input(base);
                base.sim.tick(SimHarness::secondsToTicks(1.0f));
                return base.sim.worldHash();
            };
            const auto untouched = hashAfter([](NeighborBase&) {});
            const auto expectIgnored = [&](const std::string& order, const bool byHall,
                                           const command::LogicCommand& cmd) {
                const auto hash = hashAfter([&](NeighborBase& base) {
                    const rts::core::model::IGameElement& target =
                        byHall ? static_cast<const rts::core::model::IGameElement&>(*base.hall) : *base.worker;
                    base.sim.select(target.entityId());
                    expect(target.state().selected, "anyone's units and buildings can be selected to look at");
                    base.sim.send(cmd);
                });
                expect(hash == untouched, std::string(alliance == 1 ? "an ally" : "an enemy") +
                       (byHall ? "'s Town Hall" : "'s worker") + " takes no order from the player: " + order);
            };

            expectIgnored("move", false, command::MoveCommand(spot));
            expectIgnored("queued move", false, command::MoveCommand(spot, true));
            expectIgnored("right-click on the ground", false, command::AttackCommand(spot));
            expectIgnored("right-click on a building", false, command::AttackCommand(playersHall));
            expectIgnored("queued right-click", false, command::AttackCommand(playersHall, true));
            expectIgnored("attack-move", false, command::AttackMoveCommand(-1, spot));
            expectIgnored("patrol", false, command::PatrolCommand(-1, {}, spot));
            expectIgnored("gather", false, command::GatherCommand(NeighborBase::kGold));
            expectIgnored("stop", false, command::StopCommand(-1));
            expectIgnored("hold", false, command::HoldPositionCommand(-1));
            expectIgnored("build", false, command::BuildCommand(barracks, spot));
            expectIgnored("train", true, command::TrainUnitCommand(-1, workerType));
            expectIgnored("cancel", true, command::CancelProductionCommand(-1));
            expectIgnored("rally", true, command::MoveCommand(spot));
            expectIgnored("right-click rally", true, command::AttackCommand(spot));
        }
    }

    // Selected along with an enemy, the player's own follow as if the enemy were not there.
    void testMixedSelectionOrdersTheOwnPart() {
        using rts::core::model::ActionType;
        {
            // An enemy selected first used to decide who the foes are, so its own hall was a friend.
            NeighborBase base(2);
            base.selectBoth(*base.worker, *base.ownWorker);
            base.sim.send(command::AttackCommand(base.hall->getPosition(), false, base.hall->entityId()));
            expect(base.ownWorker->getAction() == ActionType::Attack, "the player's unit attacks the enemy hall");
            expect(base.worker->getAction() == ActionType::Move, "the enemy unit goes on with what it was doing");
        }
        {
            NeighborBase base(2);
            base.selectBoth(*base.worker, *base.ownWorker);
            base.sim.send(command::BuildCommand(rts::test::buildingId("barracks"), { 700.0f, 600.0f }));
            const auto lock = base.sim.world().acquireReadLock();
            expect(base.sim.buildings(1, BuildingType::Barracks).size() == 1 &&
                   base.sim.buildings(2, BuildingType::Barracks).empty(), "the player's worker builds");
        }
        {
            NeighborBase base(2);
            base.selectBoth(*base.hall, *base.ownHall);
            base.sim.send(command::TrainUnitCommand(-1, rts::test::unitId("worker")));
            const auto lock = base.sim.world().acquireReadLock();
            expect(base.ownHall->trainQueueSize() == 1 && base.hall->trainQueueSize() == 1,
                   "the player's Town Hall trains");
            expect(base.sim.economy(1).gold < 1000 && base.sim.economy(2).gold == 1000, "and the player pays");
        }
    }

    // One computer player in a corner of the four-player map: a town hall, three workers, one
    // gold and one vein of mana close by. The same again is 1972 px away.
    struct AiBase {
        using Type = ResourceNode::ResourceType;
        static constexpr int kPlayer = 3;

        SimHarness sim { testMap("sim_ffa4.json") };
        rts::core::model::Vector2D home { sim.buildings(kPlayer, BuildingType::TownHall).front()->getPosition() };

        bool isAtHome(const ResourceNode& node) const { return node.getPosition().distanceTo(home) < 640.0f; }

        void useUp(const std::function<bool(const ResourceNode&)>& which) {
            const auto lock = sim.world().acquireWriteLock();
            for (const auto& node : sim.all<ResourceNode>(which)) {
                node->setRemaining(0);
            }
        }

        // Lets its workers get the mana of its own vein.
        void openVein() {
            const auto lock = sim.world().acquireWriteLock();
            for (const auto& node : sim.resources(Type::Mana)) {
                if (!isAtHome(*node)) continue;
                sim.world().addElement(std::make_shared<rts::core::model::Building>(
                    rts::test::buildingId("refinery"), node->getPosition(), kPlayer));
            }
        }

        int countAt(const Type type, const bool atHome) const {
            const auto workers = sim.units(kPlayer, rts::UnitType::Worker);
            int count = 0;
            for (const auto& node : sim.resources(type)) {
                if (isAtHome(*node) == atHome) {
                    count += static_cast<int>(std::ranges::count_if(workers, [&](const auto& w) { return gathersAt(*w, *node); }));
                }
            }
            return count;
        }

        // How far any worker got from the town hall in that time.
        float farthestWithin(const float seconds) {
            float farthest = 0.0f;
            for (int t = 0; t < SimHarness::secondsToTicks(seconds); ++t) {
                sim.tick();
                for (const auto& worker : sim.units(kPlayer, rts::UnitType::Worker)) {
                    farthest = std::max(farthest, worker->getPosition().distanceTo(home));
                }
            }
            return farthest;
        }
    };

    // Design doc 14, bug AM: with three workers at its gold, a computer player sent the next one
    // to the gold of somebody else, however far.
    void testAiWorkersStayAtHome() {
        using Type = AiBase::Type;
        AiBase full;
        const float farthest = full.farthestWithin(75.0f);
        expect(farthest < 640.0f, "the workers of the computer stay at home (" + std::to_string(farthest) + " px away)");
        const int working = full.countAt(Type::Gold, true) + full.countAt(Type::Mana, true);
        expect(working == 6, "all six at work there (" + std::to_string(working) + ")");

        // Close to their gold, but not to their town hall.
        AiBase tempting;
        std::shared_ptr<ResourceNode> outside;
        {
            const auto lock = tempting.sim.world().acquireWriteLock();
            outside = std::make_shared<ResourceNode>(rts::core::model::Vector2D { 1240.0f, 2652.0f }, Type::Gold, 5000);
            tempting.sim.world().addElement(outside);
            for (int i = 0; i < 3; ++i) {
                auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                worker->setPosition({ 560.0f + 50.0f * static_cast<float>(i), 2540.0f });
                worker->setTeamId(AiBase::kPlayer);
                tempting.sim.world().addElement(worker);
            }
        }
        tempting.sim.tick(SimHarness::secondsToTicks(20.0f));
        // The others are building by now.
        expect(tempting.countAt(Type::Gold, true) >= 3 && tempting.countAt(Type::Gold, false) == 0,
               "nor for a gold just outside (" + std::to_string(tempting.countAt(Type::Gold, true)) + " at home, " +
               std::to_string(tempting.countAt(Type::Gold, false)) + " outside)");
    }

    void testAiWorkersShareTheMana() {
        using Type = AiBase::Type;
        AiBase game;
        game.openVein();
        {
            const auto lock = game.sim.world().acquireWriteLock();
            for (int i = 0; i < 3; ++i) {
                auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                worker->setPosition({ 560.0f + 50.0f * static_cast<float>(i), 2440.0f });
                worker->setTeamId(AiBase::kPlayer);
                game.sim.world().addElement(worker);
            }
        }
        game.sim.tick(SimHarness::secondsToTicks(4.0f));
        expect(game.countAt(Type::Mana, true) == 2 && game.countAt(Type::Gold, true) == 4,
               "a third of them fetches mana, and the others mine gold (" +
               std::to_string(game.countAt(Type::Mana, true)) + " and " +
               std::to_string(game.countAt(Type::Gold, true)) + ")");
    }

    // A base without gold, like the one of the computer on tiled_skirmish.
    void testAiWorkersLeaveAnEmptyBase() {
        using Type = AiBase::Type;
        AiBase game;
        game.useUp([&](const ResourceNode& node) { return node.type() == Type::Gold && game.isAtHome(node); });
        game.sim.tick(SimHarness::secondsToTicks(4.0f));
        expect(game.countAt(Type::Gold, false) == 3, "with no gold left at home they look for it elsewhere (" +
               std::to_string(game.countAt(Type::Gold, false)) + ", " + std::to_string(game.countAt(Type::Mana, true)) + " at the mana)");

        AiBase goldless;
        goldless.openVein();
        goldless.useUp([](const ResourceNode& node) { return node.type() == Type::Gold; });
        goldless.sim.tick(SimHarness::secondsToTicks(4.0f));
        expect(goldless.countAt(Type::Mana, true) == 3, "and all fetch mana when there is none at all");
    }

    // 4 AI players, saved mid-match (AI build orders and timers, queued paths,
    // training queues), loaded, and continued: must match the uninterrupted
    // match at every sample.
    void testFreeForAllSaveLoadContinuation() {
        using rts::core::model::PlayerController;
        const auto makeConfig = [](const std::string& saveDir) {
            rts::core::app::MatchConfig config;
            config.mapPath = testMap("sim_ffa4.json");
            config.recordReplay = false;
            config.saveDirectory = saveDir;
            for (int id = 1; id <= 4; ++id) {
                config.players.push_back(slot(id, id, PlayerController::Ai));
            }
            return config;
        };
        // 45s in: every AI has trained, gathered and is building; 30s after the
        // load is long enough for divergence to show (kept short for CTest time).
        const int before = SimHarness::secondsToTicks(45.0f);
        const int after = SimHarness::secondsToTicks(30.0f);

        std::vector<std::uint64_t> reference;
        {
            SimHarness sim(makeConfig(tempSaveDir("ffa_ref")));
            sim.tick(before);
            for (int t = 0; t < after; t += 300) {
                sim.tick(300);
                reference.push_back(sim.worldHash());
            }
        }

        const auto saveDir = tempSaveDir("ffa_continue");
        SimHarness sim(makeConfig(saveDir));
        sim.tick(before);
        sim.send(command::SaveGameCommand());
        sim.tick(SimHarness::secondsToTicks(5.0f));  // drift away, then load back
        sim.send(command::LoadGameCommand());
        int mismatches = 0;
        for (std::size_t i = 0; i < reference.size(); ++i) {
            sim.tick(300);
            if (sim.worldHash() != reference[i]) ++mismatches;
        }
        expect(mismatches == 0, "4-player FFA save/load continues identically (" +
               std::to_string(mismatches) + "/" + std::to_string(reference.size()) +
               " samples differ)");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_sim_scenarios] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    testEveryUnitShowsItsBlows();  // the old orcs have no pictures any more
    rts::test::loadOldRaces();

    testBuildingsUseTheirData();
    testGatherDeliversGold();
    testTrainWorker();
    testBuildBarracks();
    testRefusedBuildLeavesTheWorkerAlone();
    testIdleWorkersLetABuilderOut();
    testHousesRaiseTheSupplyUpToTheLimit();
    testUnfinishedBuildingsDoNotTrain();
    testBuildingsNeedNoSupply();
    testRefusalsForCost();
    testRefusalsForTraining();
    testRefusalsForWorkers();
    testFeedbackSerialsKeepRisingAfterALoad();
    testPauseHoldsTheMatch();
    testSurrenderIsADefeatAndReplays();
    testNoReplayOfALoadedMatch();
    testSavesTellHowTheyWent();
    testAttacksNameTheirVictim();
    testCombatToVictory();
    testProducedUnitsSettleAtRally();
    testRightClickSetsRallyPoint();
    testWorkersGatherAtRally();
    testRallyWithoutRoomToGather();
    testRallyGatherIsKept();
    testCrewSpreadsOverNearbyResources();
    testNearbyEndsAtTheSameDistanceEverywhere();
    testCrewWaitsForItsTurn();
    testWaitingWorkersMakeWay();
    testFriendsDoNotHoldUpWorkers();
    testWorkersDoNotHoldUpEachOther();
    testMinerKeepsItsPlace();
    testArmyCrossesTheWorkersWay();
    testBuilderWalksPastFriends();
    testWorkerGetsAwayFromTheEdge({ 120.0f, 736.0f }, { 40.0f, 720.0f }, { 512.0f, 512.0f });
    testWorkerGetsAwayFromTheEdge({ 120.0f, 754.0f }, { 50.0f, 702.0f }, { 512.0f, 672.0f });
    testSlotTakenWhileAway();
    testCrewLeavesAnEmptyMine();
    testCrewChangesTownHalls();
    testEveryWayToGatherSharesPlaces();
    testSaveKeepsTurns();
    testClicksCountOnThePicture();
    testTrainedUnitLeavesBuilding();
    testCrowdedMoveOrdersFinish();
    testChaseReachesWeaponRange();
    testWeaponRangeEndsAtFootprintEdge();
    testMeleeReachesBuilding();
    testAttackOrderGoesAroundABuilding();
    testAttackersWalkAroundTerrain();
    testUnreachableTargetEndsAtTheShore();
    testAttackMoveIgnoresEnemyAcrossTheLake();
    testAttackerWalksAroundObstacles();
    testGroupPassesALakeCorner();
    testFarMoveOrders();
    testMoveOntoBuildingEndsOnTheNearSide();
    testShutInUnitsFollowTheirOrder();
    testLastInAFullDeadEndStops();
    testFriendInAPassDoesNotEndTheOrder();
    testUnitsWalkAroundStandingFriends();
    testMoveNextToAFriendLeavesItAlone();
    testGroupDoesNotWalkAroundItself();
    testIdleUnitsMakeWayForAFriend();
    testUnitsOnHoldStandTheirGround();
    testUnitsOnHoldAttackLikeOnOrder();
    testUnitAtAWallReachesItsTarget();
    testUnitsNoticeEnemiesAtTheSameDistance();
    testBlowsShowWhenTheyLand();
    testArchersShootTheWayTheyLook();
    testShadowsLieUnderTheFeet();
    testArrowsFlyAtTheHeightOfTheBow();
    testHitFrameOutsideTheSheetIsIgnored();
    testUnitsGoAfterAFarShooter();
    testUnitsLeaveSomeShootersAlone();
    testSaveLoadKeepsTheShooterOfAnArrow();
    testUnitsCarryOnWhenHitInMelee();
    testUnitsWalkAroundEnemiesThatFight();
    testPinnedUnitFightsAndMovesOn();
    testUnitsStrikeBackWhenFreeToFight();
    testStoppedUnitsStillFight();
    testGroupsPassEachOtherOnABridge();
    testUnitsMeetingAtTheirGoalStop();
    testSaveLoadKeepsUnitsMakingWay();
    testSwayingUnitsSettle();
    testBigGroupComesToRest();
    testSaveLoadKeepsJammedMove();
    testFarAttackOrderGoesAroundABuilding();
    testSaveLoadKeepsAttackRoute();
    testAttackMoveNoticesLargeBuilding();
    testWorkersWalkAroundObstacles();
    testUnitsWalkAtTheirSpeed();
    testUnitsNextToStructuresFollowOrders();
    testUnitsLeaveGapsBetweenBuildings();
    testCrowdsStayOutOfStructures();
    testIdleWorkersLeaveTheirTownHall();
    testQueuedOrdersWaitForThePath();
    testQueuedOrdersWaitForTheRestOfTheWay();
    testPatrolEndsForTheNextOrder();
    testArrivedUnitsGoOnAtOnce();
    testWorkersAvoidNewBuildingOnRoute();
    testWorkersLeaveOutOfReachGoldAlone();
    testWorkersUseTheDropOffNearestOnFoot();
    testBuildOrdersNeedAWayThere();
    testWorkersOnLargeTiles();
    testSaveLoadKeepsWorkRoute();
    testPushedIdleWorkersStay();
    testLoadingLeavesNoCorpsesInTheWay();
    testDeterministicReplayOfScenario();
    testSaveLoadRestoresWorldHash();
    testReplayPlaybackMatchesRecording();
    testReplayKeepsPortraitSelection();
    testSelectArmyTakesAllOfIt();
    testReplayKeepsArmySelection();
    testIdleWorkers();
    testWorkersWaitingForAWayAreNotIdle();
    testSaveKeepsWaitingOrders();
    testFourPlayerFreeForAll();
    testAiWorkersStayAtHome();
    testAiWorkersShareTheMana();
    testAiWorkersLeaveAnEmptyBase();
    testAlliances();
    testOnlyTheOwnerGivesOrders();
    testMixedSelectionOrdersTheOwnPart();
    testSaveLoadContinuation();
    testFreeForAllSaveLoadContinuation();

    if (g_failures != 0) {
        std::cerr << "[rts_sim_scenarios] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_sim_scenarios] all scenarios passed\n";
    return 0;
}
