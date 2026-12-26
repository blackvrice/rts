// tests/rts_data_units.cpp
//
// Units that only the data knows: no enum value, no line of code about them. They have to work
// like the built-in ones on the map, in production, in saves and replays and on the screen.
//
// A program of its own because the registry never forgets a unit once it is loaded, and the
// other tests go through every unit there is.

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/command/CommandRouterBase.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/MapData.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::Building;
    using rts::core::model::BuildingType;
    using rts::core::model::Unit;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_data_units] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    // The barracks train a pikeman first, the town hall a digger, which works like a worker.
    constexpr const char* kUnits = R"({ "units": [
        { "id": "pikeman", "displayName": "Pikeman", "maxHp": 135, "attackDamage": 17, "attackRange": 96,
          "moveSpeed": 105, "buildTimeSeconds": 2, "goldCost": 90, "woodCost": 15, "foodCost": 3 },
        { "id": "digger", "displayName": "Digger", "maxHp": 60, "attackDamage": 3, "buildTimeSeconds": 2,
          "canGather": true, "canBuild": true, "autoAcquiresTargets": false, "countsAsArmy": false,
          "goldCost": 40, "foodCost": 1 } ] })";
    constexpr const char* kBuildings = R"({ "buildings": [
        { "id": "barracks", "produces": ["pikeman", "nobody", "warrior"] },
        { "id": "town_hall", "produces": ["digger", "worker"] } ] })";
    constexpr const char* kMap = R"({ "width": 64, "height": 64, "tileSize": 32,
        "startResources": { "player": { "gold": 1000, "wood": 1000 }, "enemy": { "gold": 1000, "wood": 1000 } },
        "buildings": [
            { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
            { "type": "barracks", "team": "player", "x": 640, "y": 256 },
            { "type": "town_hall", "team": "enemy", "x": 1700, "y": 1700 },
            { "type": "barracks", "team": "enemy", "x": 1300, "y": 1700 } ],
        "units": [
            { "type": "pikeman", "team": "player", "x": 500, "y": 700 },
            { "type": "nobody", "team": "player", "x": 560, "y": 700 },
            { "type": "warrior", "team": "player", "x": 620, "y": 700 },
            { "type": "pikeman", "team": "player", "x": 680, "y": 700 } ],
        "resources": [
            { "type": "gold", "x": 256, "y": 520 }, { "type": "gold", "x": 1700, "y": 1450 } ] })";
    constexpr const char* kTiledMap = R"(<?xml version="1.0" encoding="UTF-8"?>
<map version="1.10" orientation="orthogonal" renderorder="right-down" width="64" height="64" tilewidth="32" tileheight="32" infinite="0" nextlayerid="2" nextobjectid="2">
 <objectgroup id="1" name="objects">
  <object id="1" class="unit" x="400" y="300">
   <properties><property name="kind" value="pikeman"/><property name="team" value="player"/></properties>
   <point/>
  </object>
 </objectgroup>
</map>)";

    std::filesystem::path g_dir;  // the changed data, the maps and the saves

    std::string writeFile(const std::string& name, const std::string& content) {
        const auto path = (g_dir / name).string();
        std::ofstream(path) << content;
        return path;
    }

    rts::core::app::MatchConfig matchConfig(const bool enemyAiPassive = true) {
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "map.json").string();
        config.enemyAiPassive = enemyAiPassive;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    rts::core::ecs::EntityId buildingOf(SimHarness& sim, const BuildingType type) {
        const auto lock = sim.world().acquireReadLock();
        return sim.buildings(TeamId::Player, type).front()->entityId();
    }

    std::size_t count(SimHarness& sim, const int team, const char* id) {
        const auto lock = sim.world().acquireReadLock();
        return sim.units(team, unitId(id)).size();
    }

    void testMapPlacesIt() {
        SimHarness sim(matchConfig());
        {
            const auto lock = sim.world().acquireReadLock();
            const auto pikemen = sim.units(TeamId::Player, unitId("pikeman"));
            expect(pikemen.size() == 2, "the map places the unit it names");
            expect(!pikemen.empty() && pikemen.front()->getMaxHp() == 135.0f &&
                   pikemen.front()->getAttackDamage() == 17.0f && pikemen.front()->displayName() == "Pikeman",
                   "with the numbers and the name of its data");
            // A new unit used to start as a copy of the warrior.
            expect(!pikemen.empty() && pikemen.front()->getArmor() == 0.0f &&
                   pikemen.front()->getArmorType() == rts::core::data::ArmorType::Light,
                   "what its data leaves out is not the warrior's");
        }
        expect(count(sim, TeamId::Player, "warrior") == 1, "an unknown unit is left out, not turned into a warrior");
        sim.tick();
        // Two pikemen and a warrior.
        expect(sim.economy(TeamId::Player).foodUsed == 7, "it takes as much supply as its data says (" +
               std::to_string(sim.economy(TeamId::Player).foodUsed) + ")");

        const auto tiled = rts::core::map::loadMap((g_dir / "map.tmx").string());
        expect(tiled.units.size() == 1 && tiled.units.front().type == unitId("pikeman"), "a Tiled map places it too");
    }

    void testBarracksTrainIt() {
        SimHarness sim(matchConfig());
        sim.select(buildingOf(sim, BuildingType::Barracks));
        sim.send(command::TrainUnitCommand(-1, unitId("pikeman")));
        sim.send(command::TrainUnitCommand(-1));  // the T key: the first unit of the building
        sim.send(command::TrainUnitCommand(-1, unitId("warrior")));
        sim.tick();
        {
            const auto& economy = sim.economy(TeamId::Player);
            const int warrior = rts::core::data::unitStaticDataFor(rts::UnitType::Warrior).goldCost;
            expect(economy.gold == 1000 - 2 * 90 - warrior && economy.wood == 1000 - 2 * 15, "training costs its price");
            expect(economy.foodUsed == 7 + 2 * 3 + 1, "and its supply while it is made");
        }
        sim.send(command::CancelProductionCommand(-1));
        sim.send(command::CancelProductionCommand(-1));
        expect(sim.economy(TeamId::Player).gold == 1000 - 90 && sim.economy(TeamId::Player).wood == 1000 - 15,
               "a cancelled one is paid back");

        sim.tick(SimHarness::secondsToTicks(1.5f));
        expect(count(sim, TeamId::Player, "pikeman") == 2, "it takes its own time");
        sim.tick(SimHarness::secondsToTicks(1.0f));
        expect(count(sim, TeamId::Player, "pikeman") == 3 && count(sim, TeamId::Player, "warrior") == 1,
               "the unit that comes out is the one that was ordered");

        const auto refusals = [&sim] {
            const auto lock = sim.world().acquireReadLock();
            return rts::core::world::refusalEvents(sim.world()).size();
        };
        const auto before = refusals();
        sim.send(command::TrainUnitCommand(-1, unitId("digger")));
        sim.send(command::TrainUnitCommand(-1, unitId("nobody")));
        expect(refusals() == before + 2, "units that are not trained there are refused");
    }

    // Halfway through one, with another waiting, saved and loaded: the match goes on the same.
    void testSavesKeepIt() {
        SimHarness sim(matchConfig());
        sim.select(buildingOf(sim, BuildingType::Barracks));
        sim.send(command::TrainUnitCommand(-1, unitId("pikeman")));
        sim.send(command::TrainUnitCommand(-1, unitId("pikeman")));
        sim.tick(SimHarness::secondsToTicks(1.0f));
        sim.send(command::SaveGameCommand());
        const auto saved = sim.worldHash();
        constexpr int kOn = 120;
        sim.tick(kOn);
        const auto later = sim.worldHash();
        expect(count(sim, TeamId::Player, "pikeman") == 4, "both come out after the save");

        sim.send(command::LoadGameCommand());
        expect(sim.worldHash() == saved && count(sim, TeamId::Player, "pikeman") == 2, "a load brings the units back");
        sim.tick(kOn);
        expect(sim.worldHash() == later && count(sim, TeamId::Player, "pikeman") == 4, "and those in production");

        // The unit has left the data since: what is left of the match has no stand-in for it.
        const auto path = (g_dir / "quicksave.json").string();
        std::string text;
        {
            std::ifstream in(path);
            text.assign(std::istreambuf_iterator<char>(in), {});
        }
        for (std::size_t at = 0; (at = text.find("\"pikeman\"", at)) != std::string::npos;) {
            text.replace(at, 9, "\"nobody\"");
        }
        std::ofstream(path) << text;
        sim.send(command::LoadGameCommand());
        expect(count(sim, TeamId::Player, "pikeman") == 0 && count(sim, TeamId::Player, "warrior") == 1,
               "a saved unit the data no longer has is left out");
        sim.tick(kOn);
        expect(count(sim, TeamId::Player, "warrior") == 1, "also from the production queue");
    }

    void testReplaysTrainIt() {
        SimHarness sim(matchConfig(/*enemyAiPassive=*/false));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        sim.select(buildingOf(sim, BuildingType::Barracks));
        sim.send(command::TrainUnitCommand(-1, unitId("warrior")));
        sim.send(command::TrainUnitCommand(-1, unitId("pikeman")));
        constexpr int kTicks = 450;
        sim.tick(kTicks);
        const auto recorded = sim.worldHash();
        const auto pikemen = count(sim, TeamId::Player, "pikeman");
        sim.send(command::ToggleRecordCommand());  // stop and save
        expect(pikemen == 3, "the match has trained one");

        sim.send(command::PlayReplayCommand());
        sim.tick(kTicks);
        expect(sim.worldHash() == recorded && count(sim, TeamId::Player, "pikeman") == 3, "the replay trains it again");
    }

    // A double-click takes all units of a kind. A new unit used to be of the warrior's.
    void testDoubleClickTellsItApart() {
        SimHarness sim(matchConfig());
        const auto selectedAfter = [&sim](const rts::core::model::Vector2D at) {
            sim.send(command::SelectCommand(at, at, /*additive=*/false, /*sameType=*/true));
            const auto lock = sim.world().acquireReadLock();
            std::vector<std::string> ids;
            for (const auto& unit : sim.all<Unit>([](const Unit& u) { return u.state().selected; })) {
                ids.emplace_back(unit->typeId().str());
            }
            return ids;
        };
        expect(selectedAfter({ 500.0f, 700.0f }) == std::vector<std::string> { "pikeman", "pikeman" },
               "a double-click on a new unit selects its kind");
        expect(selectedAfter({ 620.0f, 700.0f }) == std::vector<std::string> { "warrior" },
               "one on a warrior selects warriors only");
    }

    // The computer trains what comes first in its buildings.
    void testComputerTrainsIt() {
        SimHarness sim(matchConfig());
        sim.tick(SimHarness::secondsToTicks(30.0f));
        const auto lock = sim.world().acquireReadLock();
        const auto diggers = sim.units(TeamId::Enemy, unitId("digger"));
        const auto pikemen = sim.units(TeamId::Enemy, unitId("pikeman"));
        // One of each at a time, until the 20 of the town hall are full: 5 * 1 + 5 * 3.
        expect(diggers.size() == 5 && pikemen.size() == 5 && sim.economy(TeamId::Enemy).foodUsed == 20,
               "the computer trains its workers and its army (" + std::to_string(diggers.size()) + " and " +
               std::to_string(pikemen.size()) + ")");
        expect(sim.units(TeamId::Enemy, rts::UnitType::Worker).empty() &&
               sim.units(TeamId::Enemy, rts::UnitType::Warrior).empty(), "and no built-in units in their place");
        bool gathers = false;
        for (const auto& digger : diggers) {
            gathers = gathers || digger->getAction() == rts::core::model::ActionType::Gather;
        }
        expect(gathers, "its new workers go to work");
    }

    // The button of the barracks carries the unit all the way to the order.
    void testButtonsTrainIt() {
        namespace render = rts::core::render;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        rts::core::world::GameWorld world;
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, matchConfig());
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

        std::shared_ptr<Building> barracks;
        {
            const auto lock = world.acquireReadLock();
            for (const auto& element : world.getElements()) {
                const auto building = std::dynamic_pointer_cast<Building>(element);
                if (building && building->getTeamId() == TeamId::Player && !building->isMainBuilding()) barracks = building;
            }
        }
        logicRouter.dispatch(command::SelectEntityCommand(
            barracks->entityId().index, barracks->entityId().generation));
        const auto shown = [&] {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            render::UpdateHudSelection selection;
            for (const auto& item : renderQueue.commands()) {
                if (const auto* s = std::get_if<render::UpdateHudSelection>(&item.data)) selection = *s;
            }
            return selection;
        };

        const auto selection = shown();
        expect(selection.trainOptions.size() == 2, "the barracks have a button for every known unit they train");
        if (selection.trainOptions.empty()) return;
        const auto& option = selection.trainOptions.front();
        expect(option.unit == unitId("pikeman") && option.label == "Pikeman" && !option.locked,
               "the first one is for the new unit, under its own name");

        uiRouter.dispatch(command::TrainMenuSelectCommand(option.unit));
        command::LogicCommandPtr sent;
        while (logicBus.tryPop(sent)) logicRouter.dispatch(*sent);
        expect(barracks->trainQueueSize() == 1 && barracks->trainQueueAt(0) == unitId("pikeman"), "a click trains it");
        const auto queue = shown().trainQueue;
        expect(queue.size() == 1 && queue.front().label == "Pikeman", "and shows it in the queue");
    }

    // There is no picture for these units, and nothing on the screen would look like a bug of the game.
    void testItShowsWithoutArt() {
        namespace render = rts::core::render;
        const auto drawn = [](const char* id) {
            const auto unit = std::make_shared<Unit>(unitId(id));
            unit->setPosition({ 100.0f, 100.0f });
            rts::core::viewmodel::UnitViewModel view(unit);
            view.update({ .tick = 1, .tickAlpha = 0.5f });
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            std::pair<int, int> result { 0, 0 };  // discs, sprites
            for (const auto& item : queue.commands()) {
                result.first += std::holds_alternative<render::DrawCircle>(item.data);
                result.second += std::holds_alternative<render::DrawSprite>(item.data);
            }
            return result;
        };
        expect(drawn("pikeman") == std::pair { 1, 0 }, "a unit without art is drawn as a disc");
        expect(drawn("warrior") == std::pair { 0, 1 }, "one with art is not");
    }
}

int main() {
    auto& registry = rts::core::data::DataRegistry::global();
    if (!registry.loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_data_units] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    g_dir = std::filesystem::temp_directory_path() / "rts_data_units";
    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    std::filesystem::create_directories(g_dir, ec);
    writeFile("units.json", kUnits);
    writeFile("buildings.json", kBuildings);
    writeFile("map.json", kMap);
    writeFile("map.tmx", kTiledMap);
    registry.loadFromDirectory(g_dir.string());  // on top of the real data; the other files are missing

    testMapPlacesIt();
    testBarracksTrainIt();
    testSavesKeepIt();
    testReplaysTrainIt();
    testDoubleClickTellsItApart();
    testComputerTrainsIt();
    testButtonsTrainIt();
    testItShowsWithoutArt();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures != 0) {
        std::cerr << "[rts_data_units] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_data_units] all checks passed\n";
    return 0;
}
