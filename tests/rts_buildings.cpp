// tests/rts_buildings.cpp
//
// What workers do for buildings that stand already, and what buildings show: repairs and their
// price, finishing a site that its builder left, the colours of the bars and of a new site, fire, and
// what is drawn over what around a building.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "core/app/MatchConfig.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Projectile.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/SimClock.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/game/OrderNotice.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::BuildingType;
    using rts::core::model::ResourceNode;
    using rts::core::world::RefusalReason;
    using rts::test::SimHarness;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_buildings] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::string testMap(const char* name) {
        return (std::filesystem::path(RTS_TEST_DATA_DIR) / "maps" / name).string();
    }

    // Per-run temp folder, so tests never touch data/saves.
    std::string tempDir(const char* name) {
        const auto dir = std::filesystem::temp_directory_path() / ("rts_buildings_" + std::string(name));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        return dir.string();
    }

    bool gathersAt(const rts::core::model::Unit& worker, const ResourceNode& node) {
        return worker.getAction() == rts::core::model::ActionType::Gather &&
               worker.runtimeState().targetResourceId == node.entityId();
    }

    // sim_economy with a crew of player workers between the town hall (320, 320) and the only
    // gold (320, 640), all selected.
    class Crew {
    public:
        explicit Crew(const int size, rts::core::app::MatchConfig config = {}) : sim(prepared(std::move(config))) {
            {
                const auto lock = sim.world().acquireWriteLock();
                hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front();
                gold = sim.resources(ResourceNode::ResourceType::Gold).front();
                crew = sim.units(TeamId::Player, rts::UnitType::Worker);
                while (static_cast<int>(crew.size()) < size) {
                    auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
                    worker->setPosition({ 320.0f + 45.0f * static_cast<float>(crew.size()), 500.0f });
                    worker->setTeamId(TeamId::Player);
                    sim.world().addElement(worker);
                    crew.push_back(std::move(worker));
                }
            }
            sim.tick();
            selectAll();
        }
        void selectAll() {
            for (const auto& worker : crew) {
                const auto at = worker->getPosition();
                sim.send(command::SelectCommand(at, at, worker != crew.front()));
            }
        }
        int idle() const {
            return static_cast<int>(std::ranges::count_if(crew, [](const auto& worker) {
                return worker->getAction() == rts::core::model::ActionType::Idle;
            }));
        }

        // Mutable: reading the world under its lock is not const in the harness.
        mutable SimHarness sim;
        std::shared_ptr<rts::core::model::Building> hall;
        std::shared_ptr<ResourceNode> gold;
        std::vector<std::shared_ptr<rts::core::model::Unit>> crew;

    private:
        static rts::core::app::MatchConfig prepared(rts::core::app::MatchConfig config) {
            config.mapPath = testMap("sim_economy.json");
            config.enemyAiPassive = true;
            config.recordReplay = false;
            return config;
        }
    };

    std::vector<std::shared_ptr<rts::core::model::Unit>> addWarriors(
        SimHarness& sim, const std::vector<rts::core::model::Vector2D>& spots) {
        const auto lock = sim.world().acquireWriteLock();
        std::vector<std::shared_ptr<rts::core::model::Unit>> warriors;
        for (const auto& spot : spots) {
            warriors.push_back(std::make_shared<rts::core::model::Unit>(rts::UnitType::Warrior));
            warriors.back()->setPosition(spot);
            warriors.back()->setTeamId(TeamId::Player);
            sim.world().addElement(warriors.back());
        }
        return warriors;
    }

    // Design doc 14, 5.3 and 8.2: workers repair damaged buildings for a part of their price.
    // The player's town hall has lost half its health, and `crew` is selected.
    class RepairCrew : public Crew {
    public:
        explicit RepairCrew(const int size = 1, rts::core::app::MatchConfig config = {})
            : Crew(size, std::move(config)) {
            setHealth(0.5f);
            setGold(1000);
        }
        void setHealth(const float part) {
            const auto lock = sim.world().acquireWriteLock();
            hall->setHp(hall->getMaxHp() * part);
        }
        void setGold(const int gold, const int wood = 0) {
            const auto lock = sim.world().acquireWriteLock();
            auto resources = sim.economy(TeamId::Player);
            resources.gold = gold;
            resources.wood = wood;
            sim.world().setPlayerResources(TeamId::Player, resources);
        }
        int bank() const { return sim.economy(TeamId::Player).gold; }
        void repair(const bool append = false) { sim.send(command::RepairCommand(hall->getPosition(), append)); }
        void rightClick(const bool append = false) {
            sim.send(command::AttackCommand(hall->getPosition(), append, hall->entityId()));
        }
        bool isWhole() const { return hall->getHp() == hall->getMaxHp(); }
        // Ticks from the first point of health on; 0 when it does not get done.
        int ticksToRepair() {
            const float before = hall->getHp();
            int ticks = 0;
            const bool done = sim.tickUntil([&] {
                ticks += hall->getHp() > before ? 1 : 0;
                return isWhole();
            }, SimHarness::secondsToTicks(70.0f));
            return done ? ticks : 0;
        }
        std::vector<rts::core::world::RefusalEvent> refusals() const {
            const auto lock = sim.world().acquireReadLock();
            return rts::core::world::refusalEvents(sim.world());
        }
    };

    void testWorkersRepair() {
        for (const bool byKey : { true, false }) {
            const std::string how = byKey ? "R: " : "right-click: ";
            RepairCrew game;
            const rts::core::model::Vector2D away { 640.0f, 800.0f };
            game.sim.send(command::MoveCommand(away));  // still without a path when the repair replaces it
            game.sim.send(command::MoveCommand(away, true));
            byKey ? game.repair() : game.rightClick();
            game.sim.tick(5);
            expect(game.crew.front()->isWalkingToBuild() && game.hall->getHp() == 750.0f,
                   how + "the worker has to get there first");
            const int ticks = game.ticksToRepair();
            // Half of twice the 30 seconds it takes to build one.
            expect(std::abs(ticks - 900) <= 5, how + "half a town hall takes 30 seconds (" + std::to_string(ticks) + " ticks)");
            expect(game.bank() == 1000 - 70, how + "and half of 35% of its price (" + std::to_string(1000 - game.bank()) + ")");
            game.sim.tick(5);
            expect(game.idle() == 1 && game.refusals().empty(), how + "the worker is done then, with no older order left");
        }
        RepairCrew crew(3);
        crew.rightClick();
        const int ticks = crew.ticksToRepair();
        expect(ticks > 295 && ticks < 450, "three workers are faster (" + std::to_string(ticks) + " ticks)");
        expect(crew.bank() == 1000 - 70 && crew.idle() == 3, "but no dearer (" + std::to_string(1000 - crew.bank()) + ")");

        RepairCrew inSteps;
        for (int i = 0; i < 40 && !inSteps.isWhole(); ++i) {
            inSteps.repair();
            inSteps.sim.tick(37);
            inSteps.sim.send(command::StopCommand(-1));
            inSteps.sim.tick();
        }
        expect(inSteps.isWhole() && inSteps.bank() == 1000 - 70,
               "stopping in between does not change the price (" + std::to_string(1000 - inSteps.bank()) + ")");

        RepairCrew scratch;
        scratch.setHealth(0.999f);
        scratch.repair();
        expect(scratch.ticksToRepair() > 0 && scratch.bank() == 1000 - 1, "a scratch costs 1 gold");

        auto& registry = rts::core::data::DataRegistry::global();
        const auto dir = tempDir("data");
        std::ofstream(std::filesystem::path(dir) / "buildings.json")
            << R"({ "buildings": [ { "id": "town_hall", "goldCost": 400, "woodCost": 150 } ] })";
        registry.loadFromDirectory(dir);
        {
            RepairCrew both;
            both.setGold(1000, 1000);
            both.repair();
            expect(both.ticksToRepair() > 0 && both.bank() == 1000 - 70 &&
                   both.sim.economy(TeamId::Player).wood == 1000 - 27, "a building made of wood takes wood too");
        }
        expect(registry.loadFromDirectory(rts::core::data::DataRoot), "the real data loads again");
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    void testRepairsStopWithoutGold() {
        for (const int size : { 1, 3 }) {
            RepairCrew game(size);
            game.setGold(20);
            game.rightClick();
            expect(game.sim.tickUntil([&] { return game.idle() == size; }, 900) && game.bank() == 0,
                   "workers stop when the gold is gone");
            const float health = game.hall->getHp();
            // 20 of the 140 that a town hall costs from the ground up, and 70 were due.
            expect(health > 960.0f && health < 966.0f, "20 gold pay for a seventh (" + std::to_string(health) + ")");
            const auto told = game.refusals();
            expect(!told.empty() && told.back().playerId == TeamId::Player &&
                   told.back().refusal.reason == RefusalReason::RepairStopped &&
                   rts::core::manager::refusalText(told.back().refusal) == "수리를 멈췄습니다. 금이 50 부족합니다",
                   "and the player hears why");

            game.sim.send(command::MoveCommand({ 700.0f, 800.0f }));
            game.sim.tick(10);
            game.rightClick();
            game.sim.tick(10);
            const auto again = game.refusals();
            expect(again.size() == told.size() + 1 &&
                   again.back().refusal.reason == RefusalReason::NotEnoughResources &&
                   rts::core::manager::refusalText(again.back().refusal) == "금이 50 부족합니다",
                   "without any gold nobody starts");
            expect(std::ranges::all_of(game.crew, [](const auto& worker) {
                return worker->getAction() == rts::core::model::ActionType::Move;
            }), "and everybody carries on");
        }
        RepairCrew enough;
        enough.setGold(70);
        enough.repair();
        expect(enough.ticksToRepair() > 0 && enough.bank() == 0 && enough.refusals().empty(),
               "the exact price is enough");
    }

    // One order that has to be refused, for this reason and in these words, and that costs nothing.
    void expectRefusal(RepairCrew& game, const std::string& what, const command::LogicCommand& order,
                       const RefusalReason reason, const std::string& text) {
        const auto before = game.refusals().size();
        const int gold = game.bank();
        game.sim.send(order);
        const auto told = game.refusals();
        expect(told.size() == before + 1, what + ": " + std::to_string(told.size() - before) + " refusals for one order");
        if (told.size() != before + 1) return;
        const auto shown = rts::core::manager::refusalText(told.back().refusal);
        expect(told.back().refusal.reason == reason && told.back().playerId == TeamId::Player && shown == text,
               what + ": says \"" + shown + "\"");
        expect(game.bank() == gold && game.idle() == 1, what + ": a refused order costs nothing and moves nobody");
    }

    void testRefusedRepairs() {
        const std::string nothing = "여기에는 수리할 건물이 없습니다", outOfReach = "일꾼이 갈 수 없는 곳입니다";
        RepairCrew game;
        game.setHealth(1.0f);
        expectRefusal(game, "open ground", command::RepairCommand({ 640.0f, 640.0f }),
                      RefusalReason::NothingToRepair, nothing);
        expectRefusal(game, "nothing broken", command::RepairCommand(game.hall->getPosition()),
                      RefusalReason::NothingToRepair, nothing);

        const rts::core::model::Vector2D enemyAt { 640.0f, 960.0f }, islandAt { 960.0f, 640.0f };
        rts::core::ecs::EntityId island {};
        {
            const auto lock = game.sim.world().acquireWriteLock();
            // Water all around a free square, so that nobody can walk to the island.
            constexpr int kRadius = 5;
            const auto cell = game.sim.world().gridTransform().worldToGrid(islandAt);
            std::vector<rts::core::path::GridPos> water;
            for (int dy = -kRadius; dy <= kRadius; ++dy) {
                for (int dx = -kRadius; dx <= kRadius; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) == kRadius) water.push_back({ cell.x + dx, cell.y + dy });
                }
            }
            game.sim.world().blockTiles(water);
            const auto addDamaged = [&](const rts::core::model::Vector2D& at, const int team) {
                auto barracks = std::make_shared<rts::core::model::Building>(BuildingType::Barracks, at, team);
                barracks->setHp(100.0f);
                game.sim.world().addElement(barracks);
                return barracks->entityId();
            };
            addDamaged(enemyAt, TeamId::Enemy);
            island = addDamaged(islandAt, TeamId::Player);
        }
        game.sim.tick();
        expectRefusal(game, "an enemy's", command::RepairCommand(enemyAt), RefusalReason::NothingToRepair, nothing);
        expectRefusal(game, "behind water", command::RepairCommand(islandAt), RefusalReason::SiteOutOfReach, outOfReach);
        expectRefusal(game, "behind water, by right-click", command::AttackCommand(islandAt, false, island),
                      RefusalReason::SiteOutOfReach, outOfReach);
    }

    // Nothing sent a worker back to a site that its builder had left.
    void testWorkersFinishAnAbandonedSite() {
        for (const bool byKey : { true, false }) {
            const std::string how = byKey ? "R: " : "right-click: ";
            Crew game(2);
            const rts::core::model::Vector2D at { 640.0f, 640.0f };
            game.sim.select(game.crew.front()->entityId());
            game.sim.send(command::BuildCommand(static_cast<int>(BuildingType::Barracks), at));
            std::shared_ptr<rts::core::model::Building> site;
            {
                const auto lock = game.sim.world().acquireReadLock();
                site = game.sim.buildings(TeamId::Player, BuildingType::Barracks).front();
            }
            game.sim.tickUntil([&] { return site->buildProgress01() > 0.3f; }, 900);
            game.sim.send(command::MoveCommand({ 500.0f, 900.0f }));
            game.sim.tick(60);
            const auto progress = site->buildProgress01();
            const int gold = game.sim.economy(TeamId::Player).gold;
            game.selectAll();
            if (byKey) {
                game.sim.send(command::RepairCommand(at));
            } else {
                game.sim.send(command::AttackCommand(at, false, site->entityId()));
            }
            const bool done = game.sim.tickUntil([&] { return site->isComplete(); }, 900);
            expect(progress < 0.5f && done, how + "workers finish what another one began");
            expect(game.sim.economy(TeamId::Player).gold == gold, how + "which was paid for already");
            // Both at once: whoever is still there in the next tick would repair what hits it now.
            expect(game.idle() == 2, how + "and are done with it on the spot");
        }
    }

    void testRightClickOnOwnBuildings() {
        RepairCrew game;
        const auto warrior = addWarriors(game.sim, { { 700.0f, 700.0f } }).front();
        game.sim.tick();
        const auto at = warrior->getPosition();
        game.sim.send(command::SelectCommand(at, at, true));
        game.rightClick();
        game.sim.tick(SimHarness::secondsToTicks(6.0f));
        expect(game.crew.front()->getAction() == rts::core::model::ActionType::Build &&
               game.hall->getHp() > 750.0f, "the worker of a mixed group repairs");
        expect(warrior->getPosition().distanceTo(at) > 100.0f && warrior->isFreeToFight(),
               "and the warrior comes along");

        // R leaves the warrior alone.
        const auto post = warrior->getPosition();
        game.repair();
        game.sim.tick(30);
        expect(warrior->getPosition().distanceTo(post) < 1.0f, "R is for workers only");

        game.setHealth(1.0f);
        game.sim.tick(2);
        expect(game.idle() == 1, "a worker is done when somebody else has finished the repair");
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.crew.front()->setPosition({ 640.0f, 800.0f });
        }
        game.rightClick();
        game.sim.tick(5);
        expect(game.crew.front()->getAction() == rts::core::model::ActionType::Move,
               "workers just walk to a building that is fine");
    }

    void testQueuedRepairs() {
        RepairCrew game;
        const auto worker = game.crew.front();
        const rts::core::model::Vector2D first { 640.0f, 800.0f };
        game.setHealth(0.95f);
        game.sim.send(command::MoveCommand(first));
        game.rightClick(true);
        game.sim.send(command::AttackCommand(game.gold->getPosition(), true));
        bool visited = false;
        const bool repaired = game.sim.tickUntil([&] {
            visited = visited || worker->getPosition().distanceTo(first) < 20.0f;
            return game.isWhole();
        }, SimHarness::secondsToTicks(20.0f));
        expect(visited && repaired, "a repair given with Shift waits for the move before it");
        game.sim.tick(2);
        expect(gathersAt(*worker, *game.gold), "and the order behind it comes after it");

        // The other way to give it, and nothing left to do when it is its turn.
        game.setHealth(0.5f);
        game.sim.send(command::MoveCommand(first));
        game.repair(true);
        game.sim.send(command::AttackCommand(game.gold->getPosition(), true));
        game.setHealth(1.0f);
        const int gold = game.bank();
        expect(game.sim.tickUntil([&] { return gathersAt(*worker, *game.gold); }, SimHarness::secondsToTicks(10.0f)) &&
               game.bank() == gold && game.refusals().empty(), "a repair that is not needed any more is left out");
    }

    void testRepairedBuildingCanFall() {
        RepairCrew game;
        game.setHealth(0.1f);
        game.repair();
        game.sim.tickUntil([&] { return game.hall->getHp() > 160.0f; }, 600);
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.hall->takeDamage(5000.0f, nullptr);
        }
        const int gold = game.bank();
        game.sim.tick(3);
        expect(game.hall->getHp() == 0.0f && game.bank() == gold && game.idle() == 1,
               "nobody brings back a building that has fallen");
    }

    void testSaveAndReplayKeepRepairs() {
        const auto saveDir = tempDir("repair");
        rts::core::app::MatchConfig config;
        config.saveDirectory = saveDir;
        RepairCrew game(2, config);
        game.sim.send(command::MoveCommand({ 640.0f, 800.0f }));
        game.repair(true);
        game.rightClick(true);
        const int start = SimHarness::secondsToTicks(1.0f), rest = SimHarness::secondsToTicks(20.0f);
        game.sim.tick(start);
        game.sim.send(command::SaveGameCommand());
        game.sim.tick(rest);
        const auto uninterrupted = game.sim.worldHash();
        const float health = game.hall->getHp();
        game.sim.send(command::LoadGameCommand());
        game.sim.tick(SimHarness::secondsToTicks(8.0f));
        game.sim.send(command::SaveGameCommand());  // with the repair under way
        game.sim.send(command::LoadGameCommand());
        game.sim.tick(rest - SimHarness::secondsToTicks(8.0f));
        expect(health > 760.0f && game.sim.worldHash() == uninterrupted, "a loaded match goes on with its repairs");

        // A fresh match for the recording: the damage has to come out of the orders, so the site
        // of a barracks is left and finished.
        const rts::core::model::Vector2D at { 640.0f, 640.0f };
        game.sim.send(command::ToggleRecordCommand());
        game.sim.send(command::SelectCommand({ 0.0f, 0.0f }, { 1000.0f, 1000.0f }));
        game.sim.send(command::BuildCommand(static_cast<int>(BuildingType::Barracks), at));
        game.sim.tick(150);
        game.sim.send(command::StopCommand(-1));
        game.sim.tick(30);
        game.sim.send(command::MoveCommand({ 500.0f, 900.0f }));
        game.sim.send(command::RepairCommand(at, true));
        game.sim.tick(300);
        const auto recorded = game.sim.worldHash();
        {
            const auto lock = game.sim.world().acquireReadLock();
            const auto sites = game.sim.buildings(TeamId::Player, BuildingType::Barracks);
            expect(sites.size() == 1 && sites.front()->buildProgress01() > 0.3f, "the recorded worker went back to its site");
        }
        game.sim.send(command::ToggleRecordCommand());
        game.sim.send(command::PlayReplayCommand());
        game.sim.tick(480);
        expect(game.sim.worldHash() == recorded, "a replay has the repair orders");
        std::error_code ec;
        std::filesystem::remove_all(saveDir, ec);
    }

    void testAlliesRepairTheirOwn() {
        using rts::core::model::PlayerController;
        const auto slot = [](const int id, const int alliance, const PlayerController controller) {
            return rts::core::model::PlayerSlot {
                id, alliance, controller, rts::core::model::defaultPlayerColor(id), false };
        };
        SimHarness sim({ .mapPath = testMap("sim_alliances.json"), .recordReplay = false, .players = {
            slot(1, 1, PlayerController::Human), slot(2, 1, PlayerController::Human),
            slot(3, 2, PlayerController::Human), slot(4, 2, PlayerController::Human) } });
        std::shared_ptr<rts::core::model::Building> hall;
        auto worker = std::make_shared<rts::core::model::Unit>(rts::UnitType::Worker);
        {
            const auto lock = sim.world().acquireWriteLock();
            hall = sim.buildings(2, BuildingType::TownHall).front();
            hall->setHp(500.0f);
            const auto at = hall->getPosition();
            worker->setPosition({ at.x, at.y + 220.0f });
            worker->setTeamId(1);
            sim.world().addElement(worker);
        }
        sim.tick();
        sim.select(worker->entityId());
        sim.send(command::AttackCommand(hall->getPosition(), false, hall->entityId()));
        sim.tick(5);
        expect(worker->getAction() == rts::core::model::ActionType::Move, "a worker just walks to an ally's building");
        sim.tick(SimHarness::secondsToTicks(5.0f));
        sim.send(command::RepairCommand(hall->getPosition()));
        sim.tick(SimHarness::secondsToTicks(5.0f));
        expect(hall->getHp() == 500.0f, "workers leave the buildings of an ally to the ally");
    }

    // Rectangles take 0xRRGGBBAA. The bars were written as 0xAARRGGBB and all came out pink.
    void testColoursOfBuildings() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        const auto rects = [](const render::RenderQueue& queue) {
            std::vector<render::DrawRect> result;
            for (const auto& item : queue.commands()) {
                if (const auto* rect = std::get_if<render::DrawRect>(&item.data)) result.push_back(*rect);
            }
            return result;
        };
        // The colour that stands out: 'r', 'g', 'b', or 'y' for red and green together.
        const auto hue = [](const std::uint32_t c) {
            const int r = static_cast<int>(c >> 24), g = static_cast<int>(c >> 16 & 0xFF),
                      b = static_cast<int>(c >> 8 & 0xFF);
            if (r > 200 && g > 150 && b < 100) return 'y';
            return r > g && r > b ? 'r' : g > b ? 'g' : b > g ? 'b' : ' ';
        };
        const auto barsOf = [&](const std::shared_ptr<model::Building>& building) {
            render::RenderQueue queue;
            rts::core::viewmodel::BuildingViewModel(building).buildRenderCommands(queue);
            return rects(queue);
        };

        const auto barracks = std::make_shared<model::Building>(model::BuildingType::Barracks,
                                                                model::Vector2D { 400.0f, 400.0f }, 1);
        for (const auto& [share, colour] : { std::pair { 1.0f, 'g' }, { 0.4f, 'y' }, { 0.1f, 'r' } }) {
            barracks->setHp(barracks->getMaxHp() * share);
            const auto bars = barsOf(barracks);
            expect(bars.size() == 2 && (bars[0].color & 0xFF) == 0xFF && (bars[1].color & 0xFF) == 0xFF,
                   "a health bar and what is left of it are opaque");
            expect(bars.size() == 2 && hue(bars[0].color) == ' ' && hue(bars[1].color) == colour,
                   "a health bar goes from green over yellow to red on a grey ground");
        }

        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = (std::filesystem::path(rts::core::data::DataRoot) / "maps/portfolio.json").string();
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        logic.tick(rts::core::sim::kFixedDeltaSeconds);
        rts::core::ecs::EntityId workerId {};
        model::Vector2D hallAt {}, workerAt {};
        {
            const auto lock = world.acquireWriteLock();
            auto resources = world.playerResources(world.localPlayerId());
            resources.gold = 1000;
            world.setPlayerResources(world.localPlayerId(), resources);
            for (const auto& element : world.getElements()) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                const auto building = std::dynamic_pointer_cast<model::Building>(element);
                if (unit && unit->canBuild() && unit->getTeamId() == world.localPlayerId()) {
                    workerId = unit->entityId();
                    workerAt = unit->getPosition();
                } else if (building && building->isMainBuilding() && building->getTeamId() == world.localPlayerId()) {
                    hallAt = building->getPosition();
                }
            }
        }
        logicRouter.dispatch(command::SelectEntityCommand(workerId.index, workerId.generation));
        uiRouter.dispatch(command::BuildMenuSelectCommand(static_cast<int>(model::BuildingType::Barracks)));
        // The footprint under the cursor, the only rectangle that a view model did not draw.
        const auto ghostAt = [&](const model::Vector2D& at) {
            uiRouter.dispatch(command::MouseMoveCommand(at - camera.position()));
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            render::DrawRect ghost {};
            for (const auto& item : renderQueue.commands()) {
                const auto* rect = std::get_if<render::DrawRect>(&item.data);
                if (rect && item.zOrder == 50) ghost = *rect;
            }
            return ghost;
        };
        const auto isGhost = [&](const render::DrawRect& ghost, const char colour) {
            return hue(ghost.color) == colour && hue(ghost.border_color) == colour &&
                   (ghost.border_color & 0xFF) == 0xFF && (ghost.color & 0xFF) > 0 && (ghost.color & 0xFF) < 0x80;
        };
        expect(isGhost(ghostAt(hallAt), 'r'), "a taken site is red and see-through");
        bool green = false;
        for (float x = -480.0f; x <= 480.0f && !green; x += 96.0f) {
            for (float y = -480.0f; y <= 480.0f && !green; y += 96.0f) {
                green = isGhost(ghostAt({ workerAt.x + x, workerAt.y + y }), 'g');
            }
        }
        expect(green, "a free site is green and see-through");
    }

    // The renderer draws from first to last, and the game emitted flashes before the units and buildings
    // that they are on: a blow against a building could not be seen.
    void testWhatLiesOverWhat() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        {
            render::RenderQueue queue;
            for (int i = 0; i < 200; ++i) {
                queue.emplace(render::RenderLayer::World, i % 2, render::DrawCircle { .cx = static_cast<float>(i) });
            }
            queue.sort();
            float before = -1.0f;
            bool kept = queue.commands().size() == 200;
            for (std::size_t i = 0; i < queue.commands().size(); ++i) {
                const float x = std::get<render::DrawCircle>(queue.commands()[i].data).cx;
                if (i == 100) before = -1.0f;
                kept = kept && static_cast<int>(x) % 2 == (i < 100 ? 0 : 1) && x > before;
                before = x;
            }
            expect(kept, "what is at the same height keeps its order, or units that overlap would flicker");
        }

        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        world_ns::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = testMap("sim_economy.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        logic.tick(rts::core::sim::kFixedDeltaSeconds);  // the player's units look around

        // Everything at one place: a burning hall with a flag, a worker about to build on it, a shot,
        // a hit and what a siege shot leaves on the ground.
        std::shared_ptr<model::Building> hall;
        std::shared_ptr<model::Unit> worker;
        std::shared_ptr<ResourceNode> gold;
        {
            const auto lock = world.acquireWriteLock();
            for (const auto& element : world.getElements()) {
                const auto building = std::dynamic_pointer_cast<model::Building>(element);
                if (building && building->getTeamId() == world.localPlayerId()) hall = building;
                if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) worker = unit;
                const auto node = std::dynamic_pointer_cast<ResourceNode>(element);
                if (node && node->type() == ResourceNode::ResourceType::Gold) gold = node;
            }
        }
        expect(hall && worker && gold, "the map has a hall, a worker and gold");
        if (!hall || !worker || !gold) return;
        const auto at = hall->getPosition();
        logicRouter.dispatch(command::SelectEntityCommand(worker->entityId().index, worker->entityId().generation));
        uiRouter.dispatch(command::BuildMenuSelectCommand(static_cast<int>(BuildingType::Barracks)));
        uiRouter.dispatch(command::MouseMoveCommand(at - camera.position()));
        {
            const auto lock = world.acquireWriteLock();
            hall->setSelected(true);
            gold->setSelected(true);
            hall->setHp(hall->getMaxHp() * 0.2f);
            hall->setRally({ .point = at });
            worker->setPosition(at);
            world_ns::emitEffect(world, world_ns::EffectType::HitSpark, at, 34.0f, 0.3f);
            world_ns::emitEffect(world, world_ns::EffectType::ScorchDecal, at, 26.0f, 7.0f, 0x24160D66u);
            world.spawnProjectile(std::make_shared<model::Projectile>(
                at, hall.get(), 1.0f, TeamId::Enemy, rts::core::ecs::EntityId {}, 1.0f,
                rts::core::data::WeaponType::Normal, rts::core::data::SplashRadii {}, nullptr, "arrow.png"));
        }
        {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
        }

        const auto& commands = renderQueue.commands();
        // Where the matching commands of the world begin and end in the queue.
        struct Span { std::ptrdiff_t first { -1 }, last { -1 }; };
        const auto spanOf = [&](const auto& matches) {
            Span span;
            for (std::size_t i = 0; i < commands.size(); ++i) {
                if (commands[i].layer != render::RenderLayer::World || !matches(commands[i].data)) continue;
                if (span.first < 0) span.first = static_cast<std::ptrdiff_t>(i);
                span.last = static_cast<std::ptrdiff_t>(i);
            }
            return span;
        };
        const auto sprite = [&](const std::string& part) {
            return spanOf([&](const auto& data) {
                const auto* drawn = std::get_if<render::DrawSprite>(&data);
                return drawn && drawn->texturePath.find(part) != std::string::npos;
            });
        };
        const auto circle = [&](const float radius) {
            return spanOf([&](const auto& data) {
                const auto* drawn = std::get_if<render::DrawCircle>(&data);
                return drawn && drawn->radius == radius;
            });
        };
        const auto rect = [&](const bool ghost) {
            return spanOf([&](const auto& data) {
                const auto* drawn = std::get_if<render::DrawRect>(&data);
                return drawn && ((drawn->color & 0xFF) != 0xFF) == ghost;  // only the footprint is see-through
            });
        };
        const auto kind = [&]<typename T>(std::type_identity<T>) {
            return spanOf([](const auto& data) { return std::holds_alternative<T>(data); });
        };
        const std::pair<const char*, Span> fromTheGroundUp[] {
            { "the water", kind(std::type_identity<render::DrawTerrain> {}) },
            { "a scorch mark", circle(26.0f) },
            { "the ring of a building", circle(60.0f) },
            { "a building", sprite("Buildings/") },
            { "its fire", sprite("Particle FX/Fire_") },
            { "the ring of a unit", circle(34.0f) },
            { "a unit", sprite("Units/") },
            { "a shot", sprite("arrow.png") },
            { "the bars of a building", rect(false) },
            { "a new site", rect(true) },
            { "a hit", sprite("Particle FX/Explosion_01") },
            { "a rally flag", kind(std::type_identity<render::DrawFlag> {}) },
            { "the fog", kind(std::type_identity<render::DrawFog> {}) },
        };
        for (std::size_t i = 0; i < std::size(fromTheGroundUp); ++i) {
            const auto& [name, span] = fromTheGroundUp[i];
            expect(span.first >= 0, std::string(name) + " is drawn");
            if (i == 0) continue;
            const auto& [below, under] = fromTheGroundUp[i - 1];
            expect(under.last < span.first, std::string(name) + " lies over " + below);
        }
        expect(circle(38.0f).first >= 0 && circle(38.0f).last < sprite("Resources/").first,
               "the ring of a resource does not tint its picture");
    }

    // Loading or starting over replaces every building, resource and projectile. The old ones stayed on the
    // screen under the new ones, and still stood there after the new building had fallen.
    void testReplacedWorldLeavesNoPictures() {
        namespace render = rts::core::render;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = testMap("sim_economy.json");
        config.saveDirectory = tempDir("pictures");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        const auto pictures = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            return std::ranges::count_if(renderQueue.commands(), [](const auto& item) {
                return item.layer == render::RenderLayer::World && std::holds_alternative<render::DrawSprite>(item.data);
            });
        };

        const auto atStart = pictures();
        expect(atStart > 0, "there is something on the map");
        logicRouter.dispatch(command::SaveGameCommand());
        const auto shoot = [&] {
            const auto lock = world.acquireWriteLock();
            for (const auto& element : world.getElements()) {
                const auto hall = std::dynamic_pointer_cast<rts::core::model::Building>(element);
                if (!hall) continue;
                world.spawnProjectile(std::make_shared<rts::core::model::Projectile>(
                    hall->getPosition(), hall.get(), 1.0f, TeamId::Enemy, rts::core::ecs::EntityId {}, 1.0f,
                    rts::core::data::WeaponType::Normal, rts::core::data::SplashRadii {}, nullptr, "arrow.png"));
                return;
            }
        };
        shoot();
        expect(pictures() == atStart + 1, "a projectile is on the screen");
        logicRouter.dispatch(command::LoadGameCommand());
        expect(pictures() == atStart, "a loaded game shows nothing of the game before it");
        shoot();
        expect(pictures() == atStart + 1, "a projectile is on the screen again");
        logicRouter.dispatch(command::SurrenderCommand());
        logicRouter.dispatch(command::RestartCommand());
        expect(pictures() == atStart, "a new start shows nothing of the game before it");
        std::error_code ec;
        std::filesystem::remove_all(config.saveDirectory, ec);
    }

    // A building burns from half its health down and worse from a quarter, where its bar changes colour.
    void testDamagedBuildingsBurn() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        SimHarness sim(testMap("sim_economy.json"));
        const auto addBuilding = [&](const BuildingType type, const model::Vector2D& at) {
            const auto building = std::make_shared<model::Building>(type, at, TeamId::Player);
            const auto lock = sim.world().acquireWriteLock();
            sim.world().addElement(building);
            return building;
        };
        const auto barracks = addBuilding(BuildingType::Barracks, { 900.0f, 900.0f });
        const auto hall = addBuilding(BuildingType::TownHall, { 1100.0f, 900.0f });

        // The building itself comes first, then its fires, then the bars over them.
        struct Picture {
            render::DrawSprite building;
            std::vector<render::DrawSprite> flames;
        };
        const auto pictureOf = [](const std::shared_ptr<model::Building>& building) {
            render::RenderQueue queue;
            rts::core::viewmodel::BuildingViewModel(building).buildRenderCommands(queue);
            Picture picture {};
            bool barsBegan = false;
            for (const auto& item : queue.commands()) {
                barsBegan = barsBegan || std::holds_alternative<render::DrawRect>(item.data);
                const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
                if (!sprite) continue;
                expect(!barsBegan, "the bars lie over the picture and the fire");
                if (picture.building.texturePath.empty()) picture.building = *sprite;
                else picture.flames.push_back(*sprite);
            }
            return picture;
        };
        const auto burningAt = [&](const std::shared_ptr<model::Building>& building, const float share) {
            building->setHp(building->getMaxHp() * share);
            return pictureOf(building).flames.size();
        };

        for (const auto& building : { barracks, hall }) {
            expect(burningAt(building, 1.0f) == 0 && burningAt(building, 0.51f) == 0, "no fire above half the health");
            const auto some = burningAt(building, 0.5f), many = burningAt(building, 0.25f);
            expect(some > 0 && burningAt(building, 0.26f) == some, "the same fire from a half down to a quarter");
            expect(many > some && burningAt(building, 0.01f) == many, "a larger fire from a quarter down");

            const auto picture = pictureOf(building);
            const auto& box = picture.building;
            for (const auto& flame : picture.flames) {
                const float footX = flame.x + flame.w * 0.5f, footY = flame.y + flame.h;
                expect(footX > box.x && footX < box.x + box.w && footY > box.y + box.h * 0.5f && footY < box.y + box.h,
                       "a fire stands on the lower half of the picture, where every building has some wall");
                // One clip is a puff that goes out. Its twin is then in the middle of its own.
                const float clip = static_cast<float>(flame.frameCount) / flame.framesPerSecond;
                expect(std::ranges::count_if(picture.flames, [&](const render::DrawSprite& other) {
                           return other.x == flame.x && other.y == flame.y && other.texturePath == flame.texturePath &&
                                  std::abs(std::abs(other.clockOffset - flame.clockOffset) - clip * 0.5f) < 0.001f;
                       }) == 1, "every fire is two puffs, half a clip apart");
                expect(std::ranges::count_if(picture.flames, [&](const render::DrawSprite& other) {
                           return other.texturePath == flame.texturePath && other.clockOffset == flame.clockOffset;
                       }) == 1, "no two fires of a building flicker as one");
            }
            expect(burningAt(building, 0.6f) == 0, "a repaired building does not burn");
        }

        barracks->setHp(barracks->getMaxHp() * 0.4f);
        hall->setHp(hall->getMaxHp() * 0.4f);
        const auto left = pictureOf(barracks).flames, right = pictureOf(hall).flames;
        expect(!left.empty() && !right.empty() && left[0].clockOffset != right[0].clockOffset,
               "neighbours do not flicker as one");

        barracks->beginConstruction(20.0f, barracks->getMaxHp() * 0.1f);
        expect(pictureOf(barracks).flames.empty(), "a new site has little health but no fire");
        hall->takeDamage(hall->getMaxHp(), nullptr);
        expect(pictureOf(hall).flames.empty(), "a fallen building shows nothing");
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_buildings] FAIL: the game data does not load\n";
        return 1;
    }
    testWorkersRepair();
    testRepairsStopWithoutGold();
    testRefusedRepairs();
    testWorkersFinishAnAbandonedSite();
    testRightClickOnOwnBuildings();
    testQueuedRepairs();
    testRepairedBuildingCanFall();
    testSaveAndReplayKeepRepairs();
    testAlliesRepairTheirOwn();
    testColoursOfBuildings();
    testWhatLiesOverWhat();
    testReplacedWorldLeavesNoPictures();
    testDamagedBuildingsBurn();

    if (g_failures != 0) {
        std::cerr << "[rts_buildings] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_buildings] all checks passed\n";
    return 0;
}
