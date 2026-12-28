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

    // The barracks train a lookout first, the town hall a digger, which works like a worker.
    constexpr const char* kUnits = R"({ "units": [
        { "id": "lookout", "displayName": "Lookout", "maxHp": 135, "attackDamage": 17, "attackRange": 96,
          "moveSpeed": 105, "buildTimeSeconds": 2, "goldCost": 90, "manaCost": 15, "foodCost": 3 },
        { "id": "digger", "displayName": "Digger", "maxHp": 60, "attackDamage": 3, "buildTimeSeconds": 2,
          "canGather": true, "canBuild": true, "autoAcquiresTargets": false, "countsAsArmy": false,
          "goldCost": 40, "foodCost": 1 },
        { "id": "bomber", "maxHp": 50, "attackDamage": 40, "attackRange": 250, "attackCooldown": 1,
          "weaponType": "normal", "splash": { "inner": 40, "mid": 70, "outer": 100 } },
        { "id": "inside_out", "maxHp": 50, "splash": { "inner": 40, "mid": 30, "outer": 100 } } ] })";
    constexpr const char* kBuildings = R"({ "buildings": [
        { "id": "barracks", "produces": ["lookout", "nobody", "warrior"] },
        { "id": "town_hall", "produces": ["digger", "worker"] } ] })";
    constexpr const char* kMap = R"({ "width": 64, "height": 64, "tileSize": 32,
        "startResources": { "player": { "gold": 1000, "mana": 1000 }, "enemy": { "gold": 1000, "mana": 1000 } },
        "buildings": [
            { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
            { "type": "barracks", "team": "player", "x": 640, "y": 256 },
            { "type": "town_hall", "team": "enemy", "x": 1700, "y": 1700 },
            { "type": "barracks", "team": "enemy", "x": 1300, "y": 1700 } ],
        "units": [
            { "type": "lookout", "team": "player", "x": 500, "y": 700 },
            { "type": "nobody", "team": "player", "x": 560, "y": 700 },
            { "type": "warrior", "team": "player", "x": 620, "y": 700 },
            { "type": "lookout", "team": "player", "x": 680, "y": 700 } ],
        "resources": [
            { "type": "gold", "x": 256, "y": 520 }, { "type": "gold", "x": 1700, "y": 1450 } ] })";
    constexpr const char* kTiledMap = R"(<?xml version="1.0" encoding="UTF-8"?>
<map version="1.10" orientation="orthogonal" renderorder="right-down" width="64" height="64" tilewidth="32" tileheight="32" infinite="0" nextlayerid="2" nextobjectid="2">
 <objectgroup id="1" name="objects">
  <object id="1" class="unit" x="400" y="300">
   <properties><property name="kind" value="lookout"/><property name="team" value="player"/></properties>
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
            const auto lookouts = sim.units(TeamId::Player, unitId("lookout"));
            expect(lookouts.size() == 2, "the map places the unit it names");
            expect(!lookouts.empty() && lookouts.front()->getMaxHp() == 135.0f &&
                   lookouts.front()->getAttackDamage() == 17.0f && lookouts.front()->displayName() == "Lookout",
                   "with the numbers and the name of its data");
            // A new unit used to start as a copy of the warrior.
            expect(!lookouts.empty() && lookouts.front()->getArmor() == 0.0f &&
                   lookouts.front()->getArmorType() == rts::core::data::ArmorType::Light,
                   "what its data leaves out is not the warrior's");
        }
        expect(count(sim, TeamId::Player, "warrior") == 1, "an unknown unit is left out, not turned into a warrior");
        sim.tick();
        const int warrior = rts::core::data::unitStaticDataFor(rts::UnitType::Warrior).foodCost;
        expect(sim.economy(TeamId::Player).foodUsed == 2 * 3 + warrior, "it takes as much supply as its data says (" +
               std::to_string(sim.economy(TeamId::Player).foodUsed) + ")");

        const auto tiled = rts::core::map::loadMap((g_dir / "map.tmx").string());
        expect(tiled.units.size() == 1 && tiled.units.front().type == unitId("lookout"), "a Tiled map places it too");
    }

    void testBarracksTrainIt() {
        SimHarness sim(matchConfig());
        sim.select(buildingOf(sim, BuildingType::Barracks));
        sim.send(command::TrainUnitCommand(-1, unitId("lookout")));
        sim.send(command::TrainUnitCommand(-1));  // the T key: the first unit of the building
        sim.send(command::TrainUnitCommand(-1, unitId("warrior")));
        sim.tick();
        {
            const auto& economy = sim.economy(TeamId::Player);
            const auto warrior = rts::core::data::unitStaticDataFor(rts::UnitType::Warrior).cost();
            expect(economy.gold == 1000 - 2 * 90 - warrior.gold && economy.mana == 1000 - 2 * 15 - warrior.mana,
                   "training costs its price");
            // Two lookouts and a warrior stand on the map, and as many are being made.
            expect(economy.foodUsed == 2 * (2 * 3 + warrior.food), "and its supply while it is made");
        }
        sim.send(command::CancelProductionCommand(-1));
        sim.send(command::CancelProductionCommand(-1));
        expect(sim.economy(TeamId::Player).gold == 1000 - 90 && sim.economy(TeamId::Player).mana == 1000 - 15,
               "a cancelled one is paid back");

        sim.tick(SimHarness::secondsToTicks(1.5f));
        expect(count(sim, TeamId::Player, "lookout") == 2, "it takes its own time");
        sim.tick(SimHarness::secondsToTicks(1.0f));
        expect(count(sim, TeamId::Player, "lookout") == 3 && count(sim, TeamId::Player, "warrior") == 1,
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
        sim.send(command::TrainUnitCommand(-1, unitId("lookout")));
        sim.send(command::TrainUnitCommand(-1, unitId("lookout")));
        sim.tick(SimHarness::secondsToTicks(1.0f));
        sim.send(command::SaveGameCommand());
        const auto saved = sim.worldHash();
        constexpr int kOn = 120;
        sim.tick(kOn);
        const auto later = sim.worldHash();
        expect(count(sim, TeamId::Player, "lookout") == 4, "both come out after the save");

        sim.send(command::LoadGameCommand());
        expect(sim.worldHash() == saved && count(sim, TeamId::Player, "lookout") == 2, "a load brings the units back");
        sim.tick(kOn);
        expect(sim.worldHash() == later && count(sim, TeamId::Player, "lookout") == 4, "and those in production");

        // The unit has left the data since: what is left of the match has no stand-in for it.
        const auto path = (g_dir / "quicksave.json").string();
        std::string text;
        {
            std::ifstream in(path);
            text.assign(std::istreambuf_iterator<char>(in), {});
        }
        for (std::size_t at = 0; (at = text.find("\"lookout\"", at)) != std::string::npos;) {
            text.replace(at, 9, "\"nobody\"");
        }
        std::ofstream(path) << text;
        sim.send(command::LoadGameCommand());
        expect(count(sim, TeamId::Player, "lookout") == 0 && count(sim, TeamId::Player, "warrior") == 1,
               "a saved unit the data no longer has is left out");
        sim.tick(kOn);
        expect(count(sim, TeamId::Player, "warrior") == 1, "also from the production queue");
    }

    void testReplaysTrainIt() {
        SimHarness sim(matchConfig(/*enemyAiPassive=*/false));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        sim.select(buildingOf(sim, BuildingType::Barracks));
        sim.send(command::TrainUnitCommand(-1, unitId("warrior")));
        sim.send(command::TrainUnitCommand(-1, unitId("lookout")));
        constexpr int kTicks = 450;
        sim.tick(kTicks);
        const auto recorded = sim.worldHash();
        const auto lookouts = count(sim, TeamId::Player, "lookout");
        sim.send(command::ToggleRecordCommand());  // stop and save
        expect(lookouts == 3, "the match has trained one");

        sim.send(command::PlayReplayCommand());
        sim.tick(kTicks);
        expect(sim.worldHash() == recorded && count(sim, TeamId::Player, "lookout") == 3, "the replay trains it again");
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
        expect(selectedAfter({ 500.0f, 700.0f }) == std::vector<std::string> { "lookout", "lookout" },
               "a double-click on a new unit selects its kind");
        expect(selectedAfter({ 620.0f, 700.0f }) == std::vector<std::string> { "warrior" },
               "one on a warrior selects warriors only");
    }

    // The computer trains all that its buildings list: workers up to six, and of the soldiers
    // the kind it has fewest of. Lookouts take mana and warriors do not, so with mana to spare
    // there may be two lookouts more.
    void testComputerTrainsIt() {
        SimHarness sim(matchConfig());
        sim.tick(SimHarness::secondsToTicks(60.0f));
        const auto lock = sim.world().acquireReadLock();
        const auto diggers = sim.units(TeamId::Enemy, unitId("digger"));
        const auto lookouts = sim.units(TeamId::Enemy, unitId("lookout"));
        const auto warriors = sim.units(TeamId::Enemy, rts::UnitType::Warrior);
        expect(diggers.size() == 6 && sim.units(TeamId::Enemy, rts::UnitType::Worker).empty(),
               "the computer trains its workers, and no built-in ones (" + std::to_string(diggers.size()) + ")");
        expect(!warriors.empty() && lookouts.size() >= warriors.size() && lookouts.size() <= warriors.size() + 3,
               "and all its soldiers in turn (" + std::to_string(lookouts.size()) + " lookouts, " +
               std::to_string(warriors.size()) + " warriors)");
        // 20 from the town hall are not enough for that.
        expect(!sim.buildings(TeamId::Enemy, rts::test::buildingId("house")).empty(), "for which it puts up a house");
        bool gathers = false;
        for (const auto& digger : diggers) {
            gathers = gathers || digger->getAction() == rts::core::model::ActionType::Gather;
        }
        expect(gathers, "its new workers go to work");
    }

    // `splash` in units.json. Only the marine of the code had one, and nothing could change it.
    void testSplashComesFromTheData() {
        SimHarness sim(matchConfig());
        std::vector<std::shared_ptr<Unit>> row;  // the target, and enemies 60 and 90 and 110 px beside it
        std::shared_ptr<Unit> friendBeside;
        {
            const auto lock = sim.world().acquireWriteLock();
            const auto add = [&sim](const char* id, const int team, const float x, const float y) {
                auto unit = std::make_shared<Unit>(unitId(id));
                unit->setPosition({ x, y });
                unit->setTeamId(team);
                sim.world().addElement(unit);
                return unit;
            };
            for (const float y : { 1000.0f, 1060.0f, 910.0f, 1110.0f }) row.push_back(add("digger", TeamId::Enemy, 1000.0f, y));
            friendBeside = add("digger", TeamId::Player, 1060.0f, 1000.0f);
            add("bomber", TeamId::Player, 800.0f, 1000.0f)->attack(row.front().get());
        }
        sim.tickUntil([&row] { return row.front()->getHp() < row.front()->getMaxHp(); }, SimHarness::secondsToTicks(3.0f));
        const auto lost = [](const Unit& unit) { return unit.getMaxHp() - unit.getHp(); };
        expect(lost(*row[0]) == 40.0f && lost(*row[1]) == 20.0f && lost(*row[2]) == 10.0f && lost(*row[3]) == 0.0f,
               "all of it within inner, half within mid, a quarter within outer (" + std::to_string(lost(*row[0])) + ", " +
               std::to_string(lost(*row[1])) + ", " + std::to_string(lost(*row[2])) + ", " + std::to_string(lost(*row[3])) + ")");
        expect(lost(*friendBeside) == 0.0f, "friends are not hurt");
        expect(!rts::core::data::DataRegistry::global().unit(unitId("inside_out")),
               "zones that do not grow outwards are an error, not a unit");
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
        expect(option.unit == unitId("lookout") && option.label == "Lookout" && !option.locked,
               "the first one is for the new unit, under its own name");

        uiRouter.dispatch(command::TrainMenuSelectCommand(option.unit));
        command::LogicCommandPtr sent;
        while (logicBus.tryPop(sent)) logicRouter.dispatch(*sent);
        expect(barracks->trainQueueSize() == 1 && barracks->trainQueueAt(0) == unitId("lookout"), "a click trains it");
        const auto queue = shown().trainQueue;
        expect(queue.size() == 1 && queue.front().label == "Lookout", "and shows it in the queue");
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
        expect(drawn("lookout") == std::pair { 1, 0 }, "a unit without art is drawn as a disc");
        expect(drawn("warrior") == std::pair { 0, 1 }, "one with art is not");
    }
}

int main() {
    auto& registry = rts::core::data::DataRegistry::global();
    if (!registry.loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_data_units] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    rts::test::loadOldHumans();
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
    testSplashComesFromTheData();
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
