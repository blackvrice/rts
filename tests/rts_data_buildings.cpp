// tests/rts_data_buildings.cpp
//
// Buildings that only the data knows: no enum value, no line of code about them. They have to
// work like the town hall and the barracks on the map, as a site a worker puts up, as something
// other things need first, in saves and replays, for the computer and on the screen.
//
// A program of its own for the reason of rts_data_units.cpp: the registry never forgets.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "core/command/CommandRouterBase.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/MapData.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/game/OrderNotice.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::Building;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::world::RefusalReason;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_data_buildings] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    // units.json is read before buildings.json, so the pupil needs a building nobody knows yet.
    constexpr const char* kUnits = R"({ "units": [
        { "id": "pupil", "displayName": "Pupil", "buildTimeSeconds": 1, "goldCost": 20, "foodCost": 1,
          "requirements": ["guild", "nowhere"] } ] })";
    // A hut for supply, a spire that needs a guild listed after it, a post to deliver to, and the
    // hall and the tent of a people that has neither a town hall nor barracks.
    constexpr const char* kBuildings = R"({ "buildings": [
        { "id": "hut", "displayName": "Hut", "maxHp": 300, "footprintWidth": 2, "footprintHeight": 2,
          "buildTimeSeconds": 2, "goldCost": 30, "manaCost": 20, "providesSupply": 8 },
        { "id": "spire", "displayName": "Spire", "goldCost": 10, "requirements": ["guild"] },
        { "id": "guild", "displayName": "Guild", "maxHp": 640, "footprintWidth": 5, "footprintHeight": 3,
          "buildTimeSeconds": 1, "goldCost": 120, "produces": ["pupil"], "requirements": ["barracks", "nowhere"] },
        { "id": "post", "displayName": "Post", "isDropOff": true },
        { "id": "great_tent", "displayName": "Great Tent", "maxHp": 1200, "isMainBuilding": true,
          "isDropOff": true, "providesSupply": 12, "produces": ["worker"] },
        { "id": "war_tent", "displayName": "War Tent", "buildTimeSeconds": 2, "goldCost": 90,
          "produces": ["archer"], "requirements": ["great_tent"] },
        { "id": "barracks", "produces": ["pupil", "warrior"] } ] })";
    // Everybody is human here and can build all of it. Of the others only what is known stays.
    constexpr const char* kRaces = R"({ "races": [
        { "id": "human", "buildings": ["town_hall", "barracks", "hut", "spire", "guild", "post", "great_tent", "war_tent"] },
        { "id": "ghosts", "buildings": ["nowhere"] },
        { "id": "traders", "buildings": ["post", "nowhere"],
          "standIns": { "town_hall": "post", "barracks": "archer", "worker": "nobody" } } ] })";
    // The player has the usual base and a worker, the enemy the tent of the other people.
    constexpr const char* kMap = R"({ "width": 64, "height": 64, "tileSize": 32,
        "startResources": { "player": { "gold": 1000, "mana": 1000 }, "enemy": { "gold": 1000, "mana": 1000 } },
        "buildings": [
            { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
            { "type": "barracks", "team": "player", "x": 640, "y": 256 },
            { "type": "hut", "team": "player", "x": 960, "y": 256 },
            { "type": "nowhere", "team": "player", "x": 960, "y": 640 },
            { "type": "great_tent", "team": "enemy", "x": 1700, "y": 1700 } ],
        "units": [
            { "type": "worker", "team": "player", "x": 500, "y": 700 },
            { "type": "worker", "team": "enemy", "x": 1500, "y": 1700 } ],
        "resources": [
            { "type": "gold", "x": 256, "y": 520 }, { "type": "gold", "x": 1700, "y": 1450 } ] })";
    // Nothing to deliver to but a post beside the gold.
    constexpr const char* kPostMap = R"({ "width": 64, "height": 64, "tileSize": 32,
        "startResources": { "player": { "gold": 0, "mana": 0 } },
        "buildings": [
            { "type": "post", "team": "player", "x": 640, "y": 640 },
            { "type": "great_tent", "team": "enemy", "x": 1700, "y": 1700 } ],
        "units": [ { "type": "worker", "team": "player", "x": 640, "y": 800 } ],
        "resources": [ { "type": "gold", "x": 860, "y": 640 } ] })";
    constexpr const char* kTiledMap = R"(<?xml version="1.0" encoding="UTF-8"?>
<map version="1.10" orientation="orthogonal" renderorder="right-down" width="64" height="64" tilewidth="32" tileheight="32" infinite="0" nextlayerid="2" nextobjectid="2">
 <objectgroup id="1" name="objects">
  <object id="1" class="building" x="400" y="300">
   <properties><property name="kind" value="guild"/><property name="team" value="player"/></properties>
   <point/>
  </object>
 </objectgroup>
</map>)";

    const Vector2D kSite { 640.0f, 640.0f };

    std::filesystem::path g_dir;  // the changed data, the maps and the saves

    void writeFile(const std::string& name, const std::string& content) {
        std::ofstream(g_dir / name) << content;
    }

    rts::core::app::MatchConfig matchConfig(const char* map = "map.json") {
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / map).string();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    // What is left of the buildings of a kind, finished or not.
    std::vector<std::shared_ptr<Building>> built(SimHarness& sim, const int team, const char* id) {
        const auto lock = sim.world().acquireReadLock();
        return sim.buildings(team, buildingId(id));
    }

    // The computer puts up its own meanwhile, so only the player's count.
    std::size_t ownBuildings(SimHarness& sim) {
        const auto lock = sim.world().acquireReadLock();
        return sim.all<Building>([](const Building& b) { return b.getTeamId() == TeamId::Player; }).size();
    }

    void selectWorker(SimHarness& sim) {
        rts::core::ecs::EntityId worker {};
        {
            const auto lock = sim.world().acquireReadLock();
            worker = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
        }
        sim.select(worker);
    }

    // The refusal an order meets, or none.
    rts::core::world::OrderRefusal refusalOf(SimHarness& sim, const command::LogicCommand& order) {
        const auto lastSerial = [&sim] {
            const auto lock = sim.world().acquireReadLock();
            const auto& events = rts::core::world::refusalEvents(sim.world());
            return events.empty() ? 0 : events.back().serial;
        };
        const auto before = lastSerial();
        sim.send(order);
        if (lastSerial() == before) return {};
        const auto lock = sim.world().acquireReadLock();
        return rts::core::world::refusalEvents(sim.world()).back().refusal;
    }

    void testMapPlacesIt() {
        SimHarness sim(matchConfig());
        const auto huts = built(sim, TeamId::Player, "hut");
        expect(huts.size() == 1 && huts.front()->getMaxHp() == 300.0f && huts.front()->displayName() == "Hut" &&
               huts.front()->isComplete(), "the map places the building it names, with the numbers of its data");
        expect(built(sim, TeamId::Player, "barracks").size() == 1,
               "an unknown building is left out, not turned into barracks");
        {
            // 2 x 2 tiles around (960, 256): the barracks would take up 3 x 3.
            const auto lock = sim.world().acquireReadLock();
            expect(sim.world().isStructureCellOccupied(29, 7) && sim.world().isStructureCellOccupied(30, 8) &&
                   !sim.world().isStructureCellOccupied(28, 7) && !sim.world().isStructureCellOccupied(31, 8),
                   "it takes up as much ground as its data says");
        }
        sim.tick();
        expect(sim.economy(TeamId::Player).foodCapacity == 28 && sim.economy(TeamId::Enemy).foodCapacity == 12,
               "and gives its supply (" + std::to_string(sim.economy(TeamId::Player).foodCapacity) + ")");

        const auto tiled = rts::core::map::loadMap((g_dir / "map.tmx").string());
        expect(tiled.buildings.size() == 1 && tiled.buildings.front().type == buildingId("guild"),
               "a Tiled map places it too");
    }

    void testWorkerBuildsIt() {
        SimHarness sim(matchConfig());
        selectWorker(sim);
        sim.send(command::BuildCommand(buildingId("hut"), kSite));
        const auto huts = built(sim, TeamId::Player, "hut");
        expect(huts.size() == 2 && !huts.back()->isComplete(), "a worker starts the building that was ordered");
        expect(sim.economy(TeamId::Player).gold == 970 && sim.economy(TeamId::Player).mana == 980, "for its price");
        sim.tick(SimHarness::secondsToTicks(10.0f));
        expect(huts.back()->isComplete() && huts.back()->getHp() == 300.0f, "and finishes it");
        expect(sim.economy(TeamId::Player).foodCapacity == 36, "from then on it gives its supply");

        selectWorker(sim);
        sim.send(command::BuildCommand(buildingId("nowhere"), { 640.0f, 960.0f }));
        expect(ownBuildings(sim) == 4 && sim.economy(TeamId::Player).gold == 970,
               "an order for an unknown building puts up nothing and costs nothing");
    }

    // What needs a building goes by its id: the barracks do not stand in for the guild.
    void testPrerequisites() {
        SimHarness sim(matchConfig());
        const auto& registry = rts::core::data::DataRegistry::global();
        const auto needs = [](const char* id) {
            return std::vector<rts::core::data::AnyBuilding> { { buildingId(id) } };
        };
        expect(registry.unit(unitId("pupil"))->requirement.requiredBuildings == needs("guild") &&
               registry.building(buildingId("spire"))->requirements == needs("guild") &&
               registry.building(buildingId("guild"))->requirements == needs("barracks"),
               "a prerequisite may come later in the data; one that never comes is dropped");

        selectWorker(sim);
        const auto spire = refusalOf(sim, command::BuildCommand(buildingId("spire"), kSite));
        expect(spire.reason == RefusalReason::MissingBuilding && spire.missingBuilding == buildingId("guild"),
               "a building waits for the one it needs");
        expect(rts::core::manager::refusalText(spire) == "Guild부터 지어야 합니다",
               "the player reads which one: " + rts::core::manager::refusalText(spire));

        const auto barracks = built(sim, TeamId::Player, "barracks").front()->entityId();
        const command::TrainUnitCommand pupil(-1, unitId("pupil"));
        sim.select(barracks);
        expect(refusalOf(sim, pupil).missingBuilding == buildingId("guild"), "so does a unit");

        selectWorker(sim);
        sim.send(command::BuildCommand(buildingId("guild"), kSite));
        sim.select(barracks);
        expect(refusalOf(sim, pupil).missingBuilding == buildingId("guild"), "a site is not enough");
        sim.tick(SimHarness::secondsToTicks(10.0f));
        const auto guilds = built(sim, TeamId::Player, "guild");
        expect(guilds.size() == 1 && guilds.front()->isComplete(), "the guild is up");
        expect(!refusalOf(sim, pupil).refused(), "then the unit can be trained");
        selectWorker(sim);
        expect(!refusalOf(sim, command::BuildCommand(buildingId("spire"), { 640.0f, 960.0f })).refused(),
               "and the building be built");

        sim.select(guilds.front()->entityId());
        sim.send(command::TrainUnitCommand(-1));
        sim.tick(SimHarness::secondsToTicks(2.0f));
        const auto lock = sim.world().acquireReadLock();
        expect(sim.units(TeamId::Player, unitId("pupil")).size() == 2, "the new building trains what its data says");
    }

    void testWorkersDeliverToIt() {
        SimHarness sim(matchConfig("post.json"));
        selectWorker(sim);
        sim.send(command::GatherCommand(Vector2D { 860.0f, 640.0f }));
        sim.tick(SimHarness::secondsToTicks(20.0f));
        expect(sim.economy(TeamId::Player).gold > 0, "workers bring their load to a building that takes it");
    }

    // The site half done with its worker on it, saved and loaded: the match goes on the same.
    void testSavesKeepIt() {
        SimHarness sim(matchConfig());
        selectWorker(sim);
        sim.send(command::BuildCommand(buildingId("hut"), kSite));
        const auto site = built(sim, TeamId::Player, "hut").back();
        for (int i = 0; i < 300 && site->buildProgress01() < 0.5f; ++i) sim.tick();
        sim.send(command::SaveGameCommand());
        const auto saved = sim.worldHash();
        constexpr int kOn = 90;
        sim.tick(kOn);
        const auto later = sim.worldHash();
        expect(site->isComplete(), "the site is finished after the save");

        sim.send(command::LoadGameCommand());
        const auto huts = built(sim, TeamId::Player, "hut");
        expect(sim.worldHash() == saved && huts.size() == 2 && !huts.back()->isComplete(), "a load brings the site back");
        sim.tick(kOn);
        expect(sim.worldHash() == later && huts.back()->isComplete(), "and its worker finishes it again");

        // The building has left the data since: what is left of the match has no stand-in for it.
        const auto path = g_dir / "quicksave.json";
        std::string text;
        {
            std::ifstream in(path);
            text.assign(std::istreambuf_iterator<char>(in), {});
        }
        for (std::size_t at = 0; (at = text.find("\"hut\"", at)) != std::string::npos;) {
            text.replace(at, 5, "\"nowhere\"");
        }
        std::ofstream(path) << text;
        sim.send(command::LoadGameCommand());
        expect(built(sim, TeamId::Player, "barracks").size() == 1 && built(sim, TeamId::Player, "town_hall").size() == 1,
               "the rest of the save is there");
        expect(ownBuildings(sim) == 2, "a saved building the data no longer has is left out");
        sim.tick(kOn);
        const auto lock = sim.world().acquireReadLock();
        expect(sim.units(TeamId::Player, rts::UnitType::Worker).front()->getAction() == rts::core::model::ActionType::Idle,
               "and its worker stops");
        expect(sim.economy(TeamId::Player).foodCapacity == 20, "its supply is gone too");
    }

    void testReplaysBuildIt() {
        SimHarness sim(matchConfig());
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        selectWorker(sim);
        sim.send(command::BuildCommand(buildingId("hut"), kSite));
        constexpr int kTicks = 300;
        sim.tick(kTicks);
        const auto recorded = sim.worldHash();
        expect(built(sim, TeamId::Player, "hut").size() == 2, "the match has built one");
        sim.send(command::ToggleRecordCommand());  // stop and save

        sim.send(command::PlayReplayCommand());
        sim.tick(kTicks);
        expect(sim.worldHash() == recorded && built(sim, TeamId::Player, "hut").size() == 2, "the replay builds it again");
    }

    // The enemy has a hall of its own and may not build barracks without a town hall. It goes for
    // the building that trains an army and that it can have.
    void testComputerBuildsIt() {
        SimHarness sim(matchConfig());
        sim.tick(SimHarness::secondsToTicks(30.0f));
        const auto tents = built(sim, TeamId::Enemy, "war_tent");
        // the gold may have been enough for a second one
        expect(std::ranges::any_of(tents, [](const auto& tent) { return tent->isComplete(); }),
               "the computer builds where its army comes from");
        expect(built(sim, TeamId::Enemy, "barracks").empty(), "and no barracks, which it cannot have");
        const auto lock = sim.world().acquireReadLock();
        expect(!sim.units(TeamId::Enemy, rts::UnitType::Archer).empty(), "it trains its army there");
        expect(sim.units(TeamId::Enemy, rts::UnitType::Worker).size() > 1, "and workers in its own hall");
        expect(sim.world().gameResult() == rts::core::world::GameResult::InProgress,
               "a player whose main building is a new one has not lost");
    }

    // From the button in the worker's menu to the site on the map.
    void testMenuBuildsIt() {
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

        const auto select = [&](const auto& wanted) {
            rts::core::ecs::EntityId id {};
            {
                const auto lock = world.acquireReadLock();
                for (const auto& element : world.getElements()) {
                    const auto game = std::dynamic_pointer_cast<rts::core::model::IGameElement>(element);
                    if (game && game->getTeamId() == TeamId::Player && wanted(*game)) id = game->entityId();
                }
            }
            logicRouter.dispatch(command::SelectEntityCommand(id.index, id.generation));
        };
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
        const auto isHut = [](const auto& element) {
            const auto* building = dynamic_cast<const Building*>(&element);
            return building && building->typeId() == buildingId("hut");
        };

        select([](const auto& element) { return dynamic_cast<const Unit*>(&element) != nullptr; });
        std::string menu;
        for (const auto& option : shown().buildOptions) menu += option.label + (option.locked ? "- " : " ");
        expect(menu == "본진 병영 Hut Spire- Guild Post Great Tent War Tent- ",
               "the menu has every building of the race in its order and locks those that need another: " + menu);

        uiRouter.dispatch(command::BuildMenuSelectCommand(buildingId("hut")));
        logicBus.clear();
        const auto onScreen = camera.worldToScreen(kSite);
        uiRouter.dispatch(command::MouseRightPressedCommand(onScreen));
        command::LogicCommandPtr sent;
        while (logicBus.tryPop(sent)) logicRouter.dispatch(*sent);
        int huts = 0;
        {
            const auto lock = world.acquireReadLock();
            for (const auto& element : world.getElements()) {
                if (const auto building = std::dynamic_pointer_cast<Building>(element)) huts += isHut(*building);
            }
        }
        expect(huts == 2, "the button and a click on the ground build it");

        select(isHut);
        const auto selection = shown();
        expect(selection.portraits.size() == 1 && selection.portraits.front().kind == rts::core::render::HudSelectionKind::Building &&
               selection.primaryName == "Hut" && !selection.hasQueue, "selected it shows as what it is");
    }

    // A mistake in races.json costs what it names and nothing else.
    void testRacesTakeWhatIsKnown() {
        const auto& registry = rts::core::data::DataRegistry::global();
        const auto* traders = registry.race(rts::core::type::TypeId::intern("traders"));
        expect(!registry.race(rts::core::type::TypeId::intern("ghosts")), "a race that can build nothing is left out");
        expect(traders && traders->displayName == "traders" && traders->buildings == std::vector { buildingId("post") },
               "an unknown building is left out of the list");
        expect(traders && traders->standIns.size() == 1 && traders->standInFor(buildingId("town_hall")) == buildingId("post") &&
               traders->standInFor(buildingId("barracks")) == buildingId("barracks") &&
               traders->standInFor(unitId("worker")) == unitId("worker"),
               "only a building stands in for a building, and only one that exists");
    }

    // There is no picture for these buildings, and nothing on the screen would look like a bug of the game.
    void testItShowsWithoutArt() {
        namespace render = rts::core::render;
        SimHarness sim(matchConfig());
        const auto drawn = [&sim](const char* id) {
            const auto building = built(sim, TeamId::Player, id).front();
            rts::core::viewmodel::BuildingViewModel view(building);
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            std::string result;
            for (const auto& item : queue.commands()) {
                if (item.zOrder != 5 && item.zOrder != 10) continue;  // the ground without art, a picture; not the bars
                if (const auto* rect = std::get_if<render::DrawRect>(&item.data)) {
                    const auto red = rect->color >> 24, blue = rect->color >> 8 & 0xFFu, alpha = rect->color & 0xFFu;
                    result += blue > red && alpha == 0xFFu ? "blue rect " : "rect ";
                    result += std::to_string(static_cast<int>(rect->rect.right() - rect->rect.left())) + "x" +
                              std::to_string(static_cast<int>(rect->rect.bottom() - rect->rect.top()));
                } else if (std::holds_alternative<render::DrawSprite>(item.data)) {
                    result += "sprite";
                }
            }
            return result;
        };
        expect(drawn("hut") == "blue rect 64x64", "a building without art is drawn as the ground it takes up: " + drawn("hut"));
        expect(drawn("barracks") == "sprite", "one with art is not");
    }
}

int main() {
    auto& registry = rts::core::data::DataRegistry::global();
    if (!registry.loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_data_buildings] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    rts::test::loadOldRaces();
    g_dir = std::filesystem::temp_directory_path() / "rts_data_buildings";
    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    std::filesystem::create_directories(g_dir, ec);
    writeFile("units.json", kUnits);
    writeFile("buildings.json", kBuildings);
    writeFile("races.json", kRaces);
    writeFile("map.json", kMap);
    writeFile("post.json", kPostMap);
    writeFile("map.tmx", kTiledMap);
    registry.loadFromDirectory(g_dir.string());  // on top of the real data; the other files are missing

    testMapPlacesIt();
    testWorkerBuildsIt();
    testPrerequisites();
    testWorkersDeliverToIt();
    testSavesKeepIt();
    testReplaysBuildIt();
    testComputerBuildsIt();
    testMenuBuildsIt();
    testRacesTakeWhatIsKnown();
    testItShowsWithoutArt();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures != 0) {
        std::cerr << "[rts_data_buildings] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_data_buildings] all checks passed\n";
    return 0;
}
