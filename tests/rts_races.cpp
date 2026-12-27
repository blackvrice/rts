// tests/rts_races.cpp
//
// Humans and orcs, with the shipped data: who can build and train what, what a map gives to a
// player of another race, and that the race survives saves, replays, restarts and the lobby.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/app/SessionContext.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/lobby/LobbyUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::Building;
    using rts::core::model::IGameElement;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::type::TypeId;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_races] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    const rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    TypeId human() { return TypeId::intern("human"); }
    TypeId orc() { return TypeId::intern("orc"); }

    std::filesystem::path g_dir;  // maps and saves of the tests

    // One of everything that maps place, and no barracks for the enemy.
    constexpr const char* kMap = R"({ "width": 64, "height": 64, "tileSize": 32,
        "startResources": { "player": { "gold": 2000, "wood": 1000 }, "enemy": { "gold": 1000, "wood": 1000 } },
        "buildings": [
            { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
            { "type": "barracks", "team": "player", "x": 640, "y": 256 },
            { "type": "town_hall", "team": "enemy", "x": 1700, "y": 1700 } ],
        "units": [
            { "type": "worker", "team": "player", "x": 500, "y": 700 },
            { "type": "warrior", "team": "player", "x": 560, "y": 700 },
            { "type": "archer", "team": "player", "x": 620, "y": 700 },
            { "type": "marine", "team": "player", "x": 680, "y": 700 },
            { "type": "worker", "team": "enemy", "x": 1500, "y": 1700 } ],
        "resources": [ { "type": "gold", "x": 256, "y": 520 }, { "type": "gold", "x": 1700, "y": 1450 } ] })";
    const Vector2D kSite { 640.0f, 900.0f };

    rts::core::app::MatchConfig matchConfig(const TypeId player = {}, const TypeId computer = {}) {
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "map.json").string();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        if (player.valid()) config.races[TeamId::Player] = player;
        config.aiRace = computer;
        return config;
    }

    // "town_hall barracks worker ..." in the order the map placed them.
    std::string belongings(SimHarness& sim, const int team) {
        const auto lock = sim.world().acquireReadLock();
        std::string result;
        for (const auto& element : sim.world().getElements()) {
            const auto game = std::dynamic_pointer_cast<IGameElement>(element);
            if (!game || game->getTeamId() != team) continue;
            if (const auto* unit = dynamic_cast<const Unit*>(game.get())) result += std::string(unit->typeId().str()) + " ";
            if (const auto* b = dynamic_cast<const Building*>(game.get())) result += std::string(b->typeId().str()) + " ";
        }
        return result;
    }

    std::size_t count(SimHarness& sim, const int team, const char* building) {
        const auto lock = sim.world().acquireReadLock();
        return sim.buildings(team, buildingId(building)).size();
    }

    template <typename T>
    void selectFirst(SimHarness& sim, const char* id) {
        rts::core::ecs::EntityId found {};
        {
            const auto lock = sim.world().acquireReadLock();
            found = sim.all<T>([id](const T& e) {
                return e.getTeamId() == TeamId::Player && e.typeId() == TypeId::intern(id);
            }).front()->entityId();
        }
        sim.select(found);
    }

    // Two peoples that share nothing, and each can go on from a worker and enough gold.
    void testRacesShareNothing() {
        std::set<std::string> taken;
        expect(registry().races().size() == 2 && registry().races().front().typeId == human() && registry().race(orc()),
               "there are humans and orcs, humans first");
        for (const auto& race : registry().races()) {
            bool main = false, army = false, builder = false;
            for (const auto id : race.buildings) {
                const auto& building = registry().buildingOrDefault(id);
                expect(taken.insert("building " + std::string(id.str())).second,
                       std::string(id.str()) + " belongs to one race only");
                main = main || building.isMainBuilding;
                army = army || registry().producesArmy(building);
                for (const auto unit : building.produces) {
                    expect(taken.insert("unit " + std::string(unit.str())).second,
                           std::string(unit.str()) + " is trained by one race only");
                    builder = builder || registry().unitOrDefault(unit).canBuild;
                }
                for (const auto needed : building.requirements) {
                    expect(std::ranges::find(race.buildings, needed) != race.buildings.end(),
                           std::string(id.str()) + " needs only what its own race builds");
                }
            }
            expect(main && army && builder, race.displayName + " have a main building, an army and builders");
        }
    }

    void testMapsBringTheRaceItsOwn() {
        const std::string humans = "town_hall barracks worker warrior archer marine ";
        const std::string orcs = "orc_town_hall orc_barracks orc_worker orc_warrior orc_shaman orc_warrior ";
        SimHarness plain(matchConfig());
        expect(belongings(plain, TeamId::Player) == humans && belongings(plain, TeamId::Enemy) == "town_hall worker ",
               "without a choice everybody is human: " + belongings(plain, TeamId::Player));
        SimHarness sim(matchConfig(orc(), human()));
        expect(belongings(sim, TeamId::Player) == orcs, "an orc player gets orcs: " + belongings(sim, TeamId::Player));
        expect(belongings(sim, TeamId::Enemy) == "town_hall worker ", "and the other side stays human");
        SimHarness against(matchConfig(human(), orc()));
        expect(belongings(against, TeamId::Player) == humans &&
               belongings(against, TeamId::Enemy) == "orc_town_hall orc_worker ", "the computer has a race of its own");
        // The same ground is taken, so a map plays the same for both.
        const auto lock = sim.world().acquireReadLock();
        const auto otherLock = plain.world().acquireReadLock();
        expect(sim.world().getElements().size() == plain.world().getElements().size() &&
               sim.buildings(TeamId::Player, buildingId("orc_barracks")).front()->bodyHalfExtents().x ==
               plain.buildings(TeamId::Player, buildingId("barracks")).front()->bodyHalfExtents().x,
               "the buildings are as large as the ones they stand in for");
        expect(plain.worldHash() != sim.worldHash(), "the hash tells the matches apart");
    }

    void testWorkersBuildTheirOwn() {
        SimHarness sim(matchConfig(orc(), human()));
        selectFirst<Unit>(sim, "orc_worker");
        sim.send(command::BuildCommand(buildingId("barracks"), kSite));
        expect(count(sim, TeamId::Player, "barracks") == 0 && sim.economy(TeamId::Player).gold == 2000,
               "an order for the building of another race does nothing and costs nothing");
        sim.send(command::BuildCommand(buildingId("orc_barracks"), kSite));
        expect(count(sim, TeamId::Player, "orc_barracks") == 2 && sim.economy(TeamId::Player).gold == 1850,
               "orcs build an arena");

        selectFirst<Building>(sim, "orc_barracks");
        sim.send(command::TrainUnitCommand(-1, unitId("warrior")));
        expect(sim.economy(TeamId::Player).gold == 1850, "nobody trains a human there");
        sim.send(command::TrainUnitCommand(-1, unitId("orc_shaman")));
        sim.send(command::TrainUnitCommand(-1));
        sim.tick(SimHarness::secondsToTicks(20.0f));
        const auto lock = sim.world().acquireReadLock();
        expect(sim.units(TeamId::Player, unitId("orc_shaman")).size() == 2 &&
               sim.units(TeamId::Player, unitId("orc_warrior")).size() == 3, "it trains shamans and warriors");
    }

    // The computer without barracks builds the one of its race, and its army comes from there.
    void testComputerPlaysItsRace() {
        for (const bool orcs : { false, true }) {
            SimHarness sim(matchConfig(human(), orcs ? orc() : human()));
            sim.tick(SimHarness::secondsToTicks(50.0f));
            const auto has = belongings(sim, TeamId::Enemy);
            const bool ownArmy = has.find(orcs ? "orc_barracks" : " barracks") != std::string::npos &&
                                 has.find(orcs ? "orc_warrior" : " warrior") != std::string::npos;
            const bool foreign = orcs ? has.find(" warrior") != std::string::npos || has.find(" barracks") != std::string::npos
                                      : has.find("orc_") != std::string::npos;
            expect(ownArmy && !foreign, "the computer raises an army of its race: " + has);
        }
    }

    void testSavesKeepTheRace() {
        SimHarness sim(matchConfig(orc(), human()));
        sim.tick(30);
        sim.send(command::SaveGameCommand());
        const auto saved = sim.worldHash();

        // Loaded into a match of humans: from then on it is the orc match, also after a restart.
        SimHarness other(matchConfig());
        other.send(command::LoadGameCommand());
        expect(other.worldHash() == saved && other.world().player(TeamId::Player)->race == orc() &&
               other.world().player(TeamId::Enemy)->race == human(), "a save brings back the races");
        selectFirst<Unit>(other, "orc_worker");
        other.send(command::BuildCommand(buildingId("orc_barracks"), kSite));
        expect(count(other, TeamId::Player, "orc_barracks") == 2, "and what they can build");
        other.send(command::SurrenderCommand());
        other.send(command::RestartCommand());
        expect(belongings(other, TeamId::Player).starts_with("orc_town_hall "), "a restart keeps them");

        // A save from before there were races, and one whose race has left the data since.
        const auto path = g_dir / "quicksave.json";
        nlohmann::json doc;
        std::ifstream(path) >> doc;
        doc["slots"][0].erase("race");
        doc["slots"][1]["race"] = "nowhere";
        std::ofstream(path) << doc;
        other.send(command::LoadGameCommand());
        expect(other.world().player(TeamId::Player)->race == human() && other.world().player(TeamId::Enemy)->race == human(),
               "without a known race a saved player is human");
        expect(belongings(other, TeamId::Player).starts_with("orc_town_hall "), "and keeps what is standing there");
    }

    void testReplaysKeepTheRace() {
        constexpr int kTicks = 300;
        SimHarness sim(matchConfig(orc(), orc()));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        selectFirst<Unit>(sim, "orc_worker");
        sim.send(command::BuildCommand(buildingId("orc_barracks"), kSite));
        sim.tick(kTicks);
        const auto recorded = sim.worldHash();
        sim.send(command::ToggleRecordCommand());  // stop and save

        SimHarness viewer(matchConfig(human(), human()));
        viewer.send(command::PlayReplayCommand());
        viewer.tick(kTicks);
        expect(viewer.worldHash() == recorded && count(viewer, TeamId::Player, "orc_barracks") == 2,
               "a replay brings its races along");

        // A replay from before there were races shows humans, whatever is chosen for the next match.
        const auto path = g_dir / "replay.json";
        nlohmann::json doc;
        std::ifstream(path) >> doc;
        doc["metadata"].erase("races");
        std::ofstream(path) << doc;
        SimHarness old(matchConfig(orc(), orc()));
        old.send(command::PlayReplayCommand());
        old.tick();
        expect(belongings(old, TeamId::Player).starts_with("town_hall ") &&
               belongings(old, TeamId::Enemy).starts_with("town_hall "), "an old replay stays one of humans");
    }

    // The worker's menu offers the buildings of the race, and the build hotkey knows them too.
    void testMenuShowsTheRace() {
        namespace render = rts::core::render;
        for (const bool orcs : { false, true }) {
            command::LogicCommandBus logicBus;
            command::LogicCommandRouter logicRouter;
            rts::core::world::GameWorld world;
            rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, matchConfig(orcs ? orc() : human()));
            command::UICommandRouter uiRouter;
            render::RenderQueue renderQueue;
            rts::core::manager::CameraManager camera;
            camera.setViewportSize({ 1280.0f, 720.0f });
            rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);

            rts::core::ecs::EntityId worker {};
            {
                const auto lock = world.acquireReadLock();
                for (const auto& element : world.getElements()) {
                    const auto unit = std::dynamic_pointer_cast<Unit>(element);
                    if (unit && unit->getTeamId() == TeamId::Player && unit->canBuild()) worker = unit->entityId();
                }
            }
            logicRouter.dispatch(command::SelectEntityCommand(worker.index, worker.generation));
            std::string menu;
            {
                const auto lock = world.acquireReadLock();
                ui.syncWithWorld();
                ui.render();
                for (const auto& item : renderQueue.commands()) {
                    if (const auto* s = std::get_if<render::UpdateHudSelection>(&item.data)) {
                        menu.clear();
                        for (const auto& option : s->buildOptions) menu += option.label + ", ";
                    }
                }
            }
            expect(menu == (orcs ? "Chief Tent, Arena, " : "Town Hall, Barracks, "), "the menu is the race's: " + menu);

            logicBus.clear();
            uiRouter.dispatch(command::GameplayInputCommand(command::GameplayInputAction::Build));
            uiRouter.dispatch(command::MouseRightPressedCommand(camera.worldToScreen(kSite)));
            command::LogicCommandPtr sent;
            TypeId ordered;
            while (logicBus.tryPop(sent)) {
                if (const auto* build = dynamic_cast<const command::BuildCommand*>(sent.get())) ordered = build->building();
            }
            expect(ordered == buildingId(orcs ? "orc_barracks" : "barracks"),
                   "the build hotkey starts with the race's army building: " + std::string(ordered.str()));
        }
    }

    // Two buttons in the lobby, and the match that starts from there.
    void testLobbyChoosesTheRaces() {
        namespace render = rts::core::render;
        auto& config = rts::core::app::SessionContext::instance().matchConfig();
        config = matchConfig();
        command::LogicCommandBus logicBus;
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::LobbyUIManager lobby(uiRouter, logicBus, renderQueue, camera);

        // Where a text is drawn, to click there as a player would. {} when it is not on the screen.
        const auto textAt = [&](const std::string& text) {
            lobby.render();
            for (const auto& item : renderQueue.commands()) {
                const auto* drawn = std::get_if<render::DrawText>(&item.data);
                if (drawn && drawn->text == text) return drawn->pos;
            }
            return Vector2D {};
        };
        const auto click = [&](const std::string& text) {
            const auto at = textAt(text);
            expect(at.x > 0.0f, "the lobby shows " + text);
            uiRouter.dispatch(command::MouseLeftPressedCommand({ at.x + 2.0f, at.y + 2.0f }));
        };
        expect(textAt("YOU: Human").x > 0.0f && textAt("COMPUTER: Orc").x > 0.0f, "it starts with humans against orcs");
        click("YOU: Human");
        click("COMPUTER: Orc");
        expect(textAt("YOU: Orc").x > 0.0f && textAt("COMPUTER: Human").x > 0.0f, "a click takes the next race");
        click("START GAME");
        command::LogicCommandPtr sent;
        expect(logicBus.tryPop(sent) && dynamic_cast<const command::SceneChangeCommand*>(sent.get()), "the match starts");
        SimHarness sim(config);
        expect(belongings(sim, TeamId::Player).starts_with("orc_town_hall ") &&
               belongings(sim, TeamId::Enemy).starts_with("town_hall "), "with the races of the buttons");
        click("YOU: Orc");
        expect(textAt("YOU: Human").x > 0.0f, "after the last race comes the first one");
        config = {};
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_races] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    g_dir = std::filesystem::temp_directory_path() / "rts_races";
    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    std::filesystem::create_directories(g_dir, ec);
    std::ofstream(g_dir / "map.json") << kMap;

    testRacesShareNothing();
    testMapsBringTheRaceItsOwn();
    testWorkersBuildTheirOwn();
    testComputerPlaysItsRace();
    testSavesKeepTheRace();
    testReplaysKeepTheRace();
    testMenuShowsTheRace();
    testLobbyChoosesTheRaces();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures != 0) {
        std::cerr << "[rts_races] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_races] all checks passed\n";
    return 0;
}
