// tests/rts_undead.cpp
//
// The undead (docs/19 chapter 3.5, ADR-0028): what those who fell leave, the carts that bring it home,
// soldiers that are raised for a moment, and those who drink from the ones they hit.

#include <cmath>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_undead] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    const rts::core::data::UnitStaticData& kind(const char* id) { return registry().unitOrDefault(unitId(id)); }

    rts::core::app::MatchConfig match(const char* race) {
        const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 1000 }, { "mana", 1000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() } };
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "undead.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        config.races[TeamId::Player] = rts::core::type::TypeId::intern(race);
        return config;
    }

    // Two halls far from each other and whatever a test puts between them.
    struct Scene {
        explicit Scene(const char* race = "undead") : sim(match(race)) {}

        std::shared_ptr<Unit> unit(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Unit>(unitId(id));
            made->setPosition(at);
            made->setTeamId(team);
            sim.world().addElement(made);
            return made;
        }
        std::shared_ptr<Building> building(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Building>(buildingId(id), at, team);
            sim.world().addElement(made);
            return made;
        }
        // One that stands there and takes what comes.
        std::shared_ptr<Unit> victim(const char* id, const Vector2D& at) {
            auto made = unit(id, at, TeamId::Enemy);
            change([&] { made->holdPosition(); });
            return made;
        }
        void change(const std::function<void()>& what) {
            const auto lock = sim.world().acquireWriteLock();
            what();
        }
        void kill(Unit& unit) { change([&] { unit.takeDamage(10000.0f, nullptr); }); }
        // Somebody falls there, and nobody is left standing.
        void body(const Vector2D& at) {
            kill(*unit("human_recruit", at, TeamId::Enemy));
            sim.tick();
        }
        bool within(const float seconds, const std::function<bool()>& what) {
            return sim.tickUntil(what, SimHarness::secondsToTicks(seconds));
        }
        void wait(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }
        std::size_t onTheGround() {
            const auto lock = sim.world().acquireReadLock();
            return sim.world().remains().size();
        }
        int stored() { return sim.economy(TeamId::Player).remains; }
        void store(const int count) {
            change([&] {
                auto resources = sim.world().playerResources(TeamId::Player);
                resources.remains = count;
                sim.world().setPlayerResources(TeamId::Player, resources);
            });
        }
        std::size_t echoes() { return sim.units(TeamId::Player, unitId("undead_echo")).size(); }

        SimHarness sim;
    };

    void testWhoLeavesRemains() {
        Scene scene;
        const auto falls = [&](const char* id) {
            const auto before = scene.onTheGround();
            scene.kill(*scene.unit(id, { 1200.0f, 1200.0f }, TeamId::Enemy));
            scene.sim.tick();
            return scene.onTheGround() > before;
        };
        for (const char* id : { "human_recruit", "fae_longbow", "dwarf_bulwark", "monster_wolf" }) {
            expect(falls(id), std::string(id) + " leaves remains");
        }
        for (const char* id : { "human_citizen", "human_trebuchet", "human_skyguard", "fae_fire", "fae_lantern", "dwarf_rune_golem",
                                "undead_bones", "undead_echo" }) {
            expect(!falls(id), std::string(id) + " leaves none");
        }
        scene.wait(registry().remainsRule().seconds - 1.0f);
        expect(scene.onTheGround() == 4, "they lie there for a while");
        scene.wait(2.0f);
        expect(scene.onTheGround() == 0, "and then they are gone");

        Scene others("human");
        others.body({ 1200.0f, 1200.0f });
        expect(others.onTheGround() == 0, "nobody leaves any where no race has a use for them");
    }

    void testCartCollects() {
        Scene scene;
        const auto cart = scene.unit("undead_cart", { 700.0f, 320.0f });
        for (int i = 0; i < 5; ++i) scene.body({ 900.0f + 40.0f * static_cast<float>(i), 320.0f });
        expect(scene.within(12.0f, [&] { return cart->grave().remains == 4; }), "a cart collects by itself until it is full");
        expect(scene.onTheGround() == 1, "it has no room for the fifth");
        expect(scene.within(15.0f, [&] { return scene.stored() == 4; }), "and brings them home");
        expect(cart->grave().remains == 0, "where it unloads");

        // Its player's orders come first.
        scene.body({ 900.0f, 320.0f });
        expect(scene.within(1.0f, [&] { return cart->grave().claim != 0; }), "it goes for the next one");
        scene.sim.select(cart->entityId());
        scene.sim.send(command::MoveCommand({ 700.0f, 900.0f }));
        scene.wait(1.0f);
        expect(cart->grave().claim == 0 && cart->getPosition().y > 340.0f, "it goes where it is sent instead");

        // Even when what it was after is gone in that very tick, whoever took it.
        for (const bool byItself : { false, true }) {
            Scene other;
            const auto sent = other.unit("undead_cart", { 700.0f, 320.0f });
            other.body({ 900.0f, 320.0f });
            expect(other.within(1.0f, [&] { return sent->grave().claim != 0; }), "it goes for them");
            const auto after = sent->grave().claim;
            other.sim.select(sent->entityId());
            other.sim.send(command::MoveCommand({ 700.0f, 900.0f }));
            other.change([&] {
                if (byItself) sent->setPosition({ 850.0f, 320.0f });
                else other.sim.world().takeRemains(after);
            });
            other.wait(1.0f);
            expect(sent->grave().remains == (byItself ? 1 : 0) && other.onTheGround() == 0, "they are gone");
            expect(sent->getPosition().y > 340.0f, "a cart keeps the order it got while its remains went away");
        }

        scene.store(10);
        scene.body(cart->getPosition());
        expect(scene.within(2.0f, [&] { return cart->grave().remains == 1; }), "it takes along what it passes");
        scene.change([&] { cart->setPosition({ 480.0f, 320.0f }); });
        scene.wait(3.0f);
        expect(scene.stored() == 10 && cart->grave().remains == 1, "there is no room for more than ten at home");
    }

    void testCartsShareAndTakeCare() {
        Scene scene;
        const auto near = scene.unit("undead_cart", { 1000.0f, 1000.0f });
        const auto far = scene.unit("undead_cart", { 1000.0f, 1100.0f });
        scene.body({ 1200.0f, 980.0f });
        scene.wait(0.5f);
        expect(near->grave().claim != 0 && far->grave().claim == 0, "only the nearer one goes for it");
        scene.wait(5.0f);
        expect(near->grave().remains + far->grave().remains + scene.stored() == 1, "and it is there once");

        // Soldiers stay where they fought, right on top of those who fell.
        Scene crowded;
        const auto carrier = crowded.unit("undead_cart", { 700.0f, 1000.0f });
        for (int i = 0; i < 9; ++i) {
            const auto soldier = crowded.unit("undead_giant", { 1000.0f + 60.0f * static_cast<float>(i % 3), 940.0f + 60.0f * static_cast<float>(i / 3) });
            crowded.change([&] { soldier->holdPosition(); });
        }
        crowded.body({ 1000.0f, 1000.0f });
        expect(crowded.within(8.0f, [&] { return carrier->grave().remains == 1; }), "it reaches under those who stand on it");

        Scene guarded;
        const auto cart = guarded.unit("undead_cart", { 1000.0f, 1000.0f });
        guarded.victim("human_recruit", { 1330.0f, 1000.0f });
        guarded.body({ 1250.0f, 1000.0f });
        guarded.wait(2.0f);
        expect(cart->grave().claim == 0 && cart->getPosition().x < 1010.0f, "it leaves alone what an enemy stands beside");

        guarded.kill(*cart);
        guarded.wait(0.2f);
        expect(guarded.onTheGround() == 1, "a cart is no body itself");
    }

    void testCantorRaises() {
        Scene scene;
        const auto cantor = scene.unit("undead_cantor", { 1000.0f, 1000.0f });
        scene.change([&] { cantor->holdPosition(); });
        for (int i = 0; i < 5; ++i) scene.body({ 1050.0f, 900.0f + 40.0f * static_cast<float>(i) });
        scene.wait(1.0f);
        expect(scene.echoes() == 0, "without a fight nobody is raised");

        // An enemy hall takes the blows for long enough.
        scene.building("human_quarters", { 1250.0f, 1000.0f }, TeamId::Enemy)->setHp(450.0f);
        scene.wait(0.5f);
        expect(scene.echoes() == 1 && scene.onTheGround() == 4, "in one it raises the nearest remains");
        const auto echo = scene.sim.units(TeamId::Player, unitId("undead_echo")).front();
        expect(echo->grave().summoner == cantor->entityId(), "and is known as the one who did");
        scene.wait(7.0f);
        expect(scene.echoes() == 1, "it has to rest");
        scene.wait(1.5f);
        expect(scene.echoes() == 2, "before the next one");
        scene.kill(*echo);
        scene.wait(0.2f);
        expect(scene.onTheGround() == 3, "a raised one leaves nothing");
        const auto lost = [&] {
            const auto lock = scene.sim.world().acquireReadLock();
            const auto& players = scene.sim.world().record().players;
            const auto own = players.find(TeamId::Player);
            return own == players.end() ? 0 : own->second.unitsLost;
        };
        expect(lost() == 0, "and is no loss");
        const auto second = scene.sim.units(TeamId::Player, unitId("undead_echo")).front();
        scene.wait(20.0f);
        expect(second->getAction() != ActionType::Dead, "it stays for a while");
        scene.wait(6.0f);
        expect(second->getAction() == ActionType::Dead, "and is gone after 25 seconds");
    }

    void testHowManyEchoes() {
        Scene scene;
        const auto wall = scene.building("human_capital", { 1300.0f, 1000.0f }, TeamId::Enemy);
        const auto ready = [&](Unit& cantor) {
            scene.change([&] {
                cantor.restSkill(0.0f);
                cantor.setRemains(1);
                cantor.setHp(1000.0f);
                wall->setHp(100000.0f);
            });
        };
        std::vector<std::shared_ptr<Unit>> cantors;
        for (int i = 0; i < 5; ++i) {
            cantors.push_back(scene.unit("undead_cantor", { 1000.0f, 880.0f + 60.0f * static_cast<float>(i) }));
            scene.change([&] { cantors.back()->holdPosition(); });
        }
        for (int i = 0; i < 5; ++i) {
            ready(*cantors.front());
            scene.wait(0.2f);
        }
        expect(scene.echoes() == 3, "one of them has three at a time");
        expect(cantors.front()->grave().remains == 1, "and keeps what it carries for later");
        for (int i = 0; i < 5; ++i) {
            for (const auto& cantor : cantors) ready(*cantor);
            scene.wait(0.2f);
        }
        expect(scene.echoes() == 12, "a player has twelve, not " + std::to_string(scene.echoes()));
        const auto food = scene.sim.economy(TeamId::Player);
        expect(food.foodUsed == 5 * kind("undead_cantor").foodCost && food.army == 5, "they take no supply and are no army");
    }

    void testStoredRemains() {
        Scene scene;
        scene.building("undead_dirge_chapel", { 320.0f, 700.0f });
        scene.building("undead_dirge_chapel", { 320.0f, 900.0f });
        scene.wait(23.0f);
        expect(scene.stored() == 0, "the chapel takes its time");
        scene.wait(2.0f);
        expect(scene.stored() == 1, "two of them bring no more than one");
        scene.wait(80.0f);
        expect(scene.stored() == 3, "it stops at three");

        const auto cantor = scene.unit("undead_cantor", { 480.0f, 320.0f });
        scene.wait(0.2f);
        expect(cantor->grave().remains == 1 && scene.stored() == 2, "a cantor at home takes one along");

        const auto setter = scene.building("undead_bone_setter", { 700.0f, 700.0f });
        scene.building("undead_bone_smeltery", { 900.0f, 700.0f });
        scene.sim.select(setter->entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId("undead_giant")));
        scene.wait(0.2f);
        expect(scene.stored() == 0 && setter->trainProgress() > 0.29f && setter->trainProgress() < 0.35f,
               "two of them make a giant faster");
        scene.store(4);
        scene.wait(0.2f);
        expect(scene.stored() == 4, "but only once");
        scene.sim.send(command::CancelProductionCommand(-1));
        scene.wait(0.1f);
        expect(scene.stored() == 6, "whoever calls it off gets them back");
    }

    void testDrain() {
        const auto gain = [](const char* attacker, const char* victim, const float hp) {
            Scene scene;
            const auto drinker = scene.unit(attacker, { 1000.0f, 1000.0f });
            const auto prey = scene.victim(victim, { 1060.0f, 1000.0f });
            scene.change([&] {
                drinker->setHp(hp);
                drinker->attack(prey.get());
            });
            const float before = prey->getHp();
            scene.within(5.0f, [&] { return prey->getHp() < before; });
            return drinker->getHp() - hp;
        };
        expect(gain("undead_duelist", "monster_burrower", 100.0f) == 0.0f, "there is nothing to get from a worker");
        expect(gain("undead_duelist", "human_trebuchet", 100.0f) == 0.0f, "nor from a machine");
        expect(gain("undead_duelist", "undead_bones", 100.0f) <= 0.0f, "nor from the dead");
        expect(gain("undead_duelist", "fae_water", 100.0f) == 0.0f, "nor from a spirit");
        expect(gain("undead_duelist", "human_recruit", 100.0f) > 0.0f, "a living soldier gives some HP back");
        expect(gain("undead_duelist", "human_recruit", 100.0f) <= 5.0f, "five at the most");
        expect(gain("undead_duelist", "human_recruit", 170.0f) <= 0.0f, "and never more than it can have");
        expect(gain("undead_nightcount", "human_recruit", 100.0f) == 5.0f, "a shot gives them back when it hits");
    }

    void testGhoulAndGiant() {
        Scene scene;
        const auto ghoul = scene.unit("undead_ghoul", { 1000.0f, 1000.0f });
        const float speed = ghoul->getMoveSpeed();
        scene.body({ 1100.0f, 1000.0f });
        scene.sim.tick();
        expect(std::abs(ghoul->getMoveSpeed() - speed * 1.12f) < 0.01f && scene.onTheGround() == 1, "remains make a ghoul faster");
        scene.change([&] { ghoul->setPosition({ 1500.0f, 1000.0f }); });
        scene.sim.tick();
        expect(ghoul->getMoveSpeed() == speed, "only those near it");

        const auto giant = scene.unit("undead_giant", { 1000.0f, 1500.0f });
        const float armor = giant->getArmor();
        scene.change([&] { giant->setHp(giant->getMaxHp() * 0.5f); });
        expect(giant->getArmor() == armor + 2.0f, "a giant gets harder at half its HP");
    }

    // A save made at any moment goes on like the match it was made from.
    void testSavesGoOnTheSame() {
        const auto play = [](const int savedAt) {
            Scene scene;
            scene.building("undead_dirge_chapel", { 320.0f, 700.0f });
            const auto setter = scene.building("undead_bone_setter", { 700.0f, 700.0f });
            for (const auto& [id, x, y] : { std::tuple { "undead_cart", 700.0f, 400.0f }, { "undead_cart", 760.0f, 400.0f },
                                            { "undead_cantor", 1000.0f, 1000.0f }, { "undead_cantor", 1000.0f, 1080.0f },
                                            { "undead_duelist", 1040.0f, 1000.0f }, { "undead_nightcount", 1000.0f, 1040.0f },
                                            { "undead_ghoul", 1040.0f, 1080.0f }, { "undead_giant", 1060.0f, 1040.0f } }) {
                scene.unit(id, { x, y });
            }
            for (int i = 0; i < 8; ++i) {
                scene.unit(i % 2 ? "human_recruit" : "human_javelineer", { 1300.0f + 30.0f * static_cast<float>(i % 4), 960.0f + 45.0f * static_cast<float>(i / 2) }, TeamId::Enemy);
            }
            scene.store(3);
            for (int tick = 0; tick < 900; ++tick) {
                if (tick == 10) {
                    scene.sim.select(setter->entityId());
                    scene.sim.send(command::TrainUnitCommand(-1, unitId("undead_ossuary")));
                }
                if (tick == savedAt) {
                    const auto before = scene.sim.worldHash();
                    scene.sim.send(command::SaveGameCommand());
                    scene.sim.send(command::LoadGameCommand());
                    expect(scene.sim.worldHash() == before, "loaded at tick " + std::to_string(savedAt) + ", the match is the saved one");
                }
                scene.sim.tick();
            }
            return scene.sim.worldHash();
        };
        const auto straight = play(-1);
        for (const int at : { 15, 60, 100, 140, 180, 220, 260, 300, 350, 400, 460, 520, 600, 700, 800 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_undead";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_undead] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testWhoLeavesRemains();
    testCartCollects();
    testCartsShareAndTakeCare();
    testCantorRaises();
    testHowManyEchoes();
    testStoredRemains();
    testDrain();
    testGhoulAndGiant();
    testSavesGoOnTheSame();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_undead] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_undead] all checks passed\n";
    return 0;
}
