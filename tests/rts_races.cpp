// tests/rts_races.cpp
//
// Humans and monsters, with the shipped data: who can build and train what and how strong it is, what
// a map gives to a player of another race, how the computer plays them, and that the race survives
// saves, replays, restarts and the lobby.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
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
    TypeId monster() { return TypeId::intern("monster"); }
    TypeId fae() { return TypeId::intern("fae"); }

    std::filesystem::path g_dir;  // maps and saves of the tests

    // One of everything that maps place, and no barracks for the enemy.
    constexpr const char* kMap = R"({ "width": 64, "height": 64, "tileSize": 32,
        "startResources": { "player": { "gold": 2000, "mana": 1000 }, "enemy": { "gold": 1000, "mana": 1000 } },
        "buildings": [
            { "type": "town_hall", "team": "player", "x": 256, "y": 256 },
            { "type": "barracks", "team": "player", "x": 640, "y": 256 },
            { "type": "house", "team": "player", "x": 900, "y": 256 },
            { "type": "archery", "team": "player", "x": 640, "y": 480 },
            { "type": "monastery", "team": "player", "x": 900, "y": 480 },
            { "type": "workshop", "team": "player", "x": 1160, "y": 256 },
            { "type": "house", "team": "player", "x": 1160, "y": 480 },
            { "type": "house", "team": "player", "x": 1160, "y": 700 },
            { "type": "aviary", "team": "player", "x": 1400, "y": 256 },
            { "type": "house", "team": "player", "x": 1400, "y": 480 },
            { "type": "town_hall", "team": "enemy", "x": 1700, "y": 1700 } ],
        "units": [
            { "type": "worker", "team": "player", "x": 500, "y": 700 },
            { "type": "warrior", "team": "player", "x": 560, "y": 700 },
            { "type": "archer", "team": "player", "x": 620, "y": 700 },
            { "type": "knight", "team": "player", "x": 680, "y": 700 },
            { "type": "mage", "team": "player", "x": 740, "y": 700 },
            { "type": "pikeman", "team": "player", "x": 800, "y": 700 },
            { "type": "cavalry", "team": "player", "x": 860, "y": 700 },
            { "type": "ballista", "team": "player", "x": 920, "y": 700 },
            { "type": "catapult", "team": "player", "x": 980, "y": 700 },
            { "type": "priest", "team": "player", "x": 1040, "y": 700 },
            { "type": "pegasus", "team": "player", "x": 1100, "y": 800 },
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

    // Peoples that share nothing, and each can go on from a worker and enough gold.
    void testRacesShareNothing() {
        std::set<std::string> taken;
        expect(registry().races().size() == 6 && registry().races().front().typeId == human() && registry().race(monster()) && registry().race(fae()),
               "there are humans, monsters, fairies and dwarves, humans first");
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
                for (const auto& anyOf : building.requirements) {
                    for (const auto needed : anyOf) {
                        expect(std::ranges::find(race.buildings, needed) != race.buildings.end(),
                               std::string(id.str()) + " needs only what its own race builds");
                    }
                }
            }
            expect(main && army && builder, race.displayName + " have a main building, an army and builders");
        }
    }

    void testMapsBringTheRaceItsOwn() {
        const std::string humans = "human_capital human_muster human_quarters human_drill_yard human_academy "
                                   "human_armory human_quarters human_quarters human_post human_quarters "
                                   "human_citizen human_recruit human_javelineer human_knight human_mage human_pike "
                                   "human_courier human_arbalest human_trebuchet human_medic human_skyguard ";
        const std::string monsters = "monster_den monster_hunting_ground monster_larder monster_beast_lair monster_mire monster_rock_nest "
                                 "monster_larder monster_larder monster_wind_cliff monster_larder monster_burrower monster_herder monster_netter monster_boar "
                                 "monster_spider monster_herder monster_wolf monster_venom monster_ogre monster_venom monster_harpy ";
        SimHarness plain(matchConfig());
        expect(belongings(plain, TeamId::Player) == humans && belongings(plain, TeamId::Enemy) == "human_capital human_citizen ",
               "without a choice everybody is human: " + belongings(plain, TeamId::Player));
        SimHarness sim(matchConfig(monster(), human()));
        expect(belongings(sim, TeamId::Player) == monsters, "a monster player gets monsters: " + belongings(sim, TeamId::Player));
        expect(belongings(sim, TeamId::Enemy) == "human_capital human_citizen ", "and the other side stays human");
        SimHarness against(matchConfig(human(), monster()));
        expect(belongings(against, TeamId::Player) == humans &&
               belongings(against, TeamId::Enemy) == "monster_den monster_burrower ", "the computer has a race of its own");
        // The same ground is taken, so a map plays the same for both.
        const auto lock = sim.world().acquireReadLock();
        const auto otherLock = plain.world().acquireReadLock();
        expect(sim.world().getElements().size() == plain.world().getElements().size() &&
               sim.buildings(TeamId::Player, buildingId("monster_hunting_ground")).front()->bodyHalfExtents().x ==
               plain.buildings(TeamId::Player, buildingId("human_muster")).front()->bodyHalfExtents().x,
               "the buildings are as large as the ones they stand in for");
        expect(plain.worldHash() != sim.worldHash(), "the hash tells the matches apart");
    }

    void testWorkersBuildTheirOwn() {
        SimHarness sim(matchConfig(monster(), human()));
        selectFirst<Unit>(sim, "monster_burrower");
        sim.send(command::BuildCommand(buildingId("human_muster"), kSite));
        expect(count(sim, TeamId::Player, "human_muster") == 0 && sim.economy(TeamId::Player).gold == 2000,
               "an order for the building of another race does nothing and costs nothing");
        sim.send(command::BuildCommand(buildingId("monster_hunting_ground"), kSite));
        const int left = 2000 - registry().buildingOrDefault(buildingId("monster_hunting_ground")).goldCost;
        expect(count(sim, TeamId::Player, "monster_hunting_ground") == 2 && sim.economy(TeamId::Player).gold == left,
               "monsters build a hunting ground");

        selectFirst<Building>(sim, "monster_hunting_ground");
        sim.send(command::TrainUnitCommand(-1, unitId("human_recruit")));
        sim.send(command::TrainUnitCommand(-1, unitId("monster_wolf")));
        expect(sim.economy(TeamId::Player).gold == left, "nobody trains a human there, or what another building trains");
    }

    // Each player starts with everything its race builds. Every unit in the lists can be bought
    // there, comes out after the time in the data, and takes the supply in the data.
    void testBuildingsTrainWhatTheyList() {
        for (const auto& race : registry().races()) {
            SimHarness sim(matchConfig(race.typeId));
            int recruits = 0;
            {
                const auto lock = sim.world().acquireWriteLock();
                float x = 500.0f;
                for (const auto building : race.buildings) {
                    // What the map does not have, and the units others are made of.
                    if (sim.buildings(TeamId::Player, building).empty()) {
                        sim.world().addElement(std::make_shared<Building>(building, Vector2D { x, 1100.0f }, TeamId::Player));
                        x += 200.0f;
                    }
                    for (const auto kind : registry().buildingOrDefault(building).produces) {
                        const auto base = registry().unitOrDefault(kind).convertsFrom;
                        if (!base.valid()) continue;
                        auto recruit = std::make_shared<Unit>(base);
                        recruit->setPosition({ 500.0f + 60.0f * static_cast<float>(recruits++), 800.0f });
                        recruit->setTeamId(TeamId::Player);
                        sim.world().addElement(recruit);
                    }
                }
            }
            const bool usesPacts = registry().usesPacts(race);
            sim.tick();  // counts the supply
            const int supply = sim.economy(TeamId::Player).foodUsed;
            int food = 0;
            float longest = 0.0f;
            std::vector<TypeId> ordered;
            const auto numberOf = [&sim](const TypeId id) {
                const auto lock = sim.world().acquireReadLock();
                return sim.units(TeamId::Player, id).size();
            };
            std::vector<std::size_t> before;
            for (const auto building : race.buildings) {
                float seconds = 0.0f;
                for (const auto unit : registry().buildingOrDefault(building).produces) {
                    before.push_back(numberOf(unit));
                    selectFirst<Building>(sim, std::string(building.str()).c_str());
                    sim.send(command::TrainUnitCommand(-1, unit));
                    ordered.push_back(unit);
                    food += registry().conversionCost(registry().unitOrDefault(unit)).food;
                    seconds += registry().unitOrDefault(unit).buildTimeSeconds;
                }
                longest = std::max(longest, seconds);
            }
            // docs/19 chapters 3.1 to 3.3. The fairies' six others come of two spirits each.
            const std::size_t kinds = race.typeId == monster() ? 12 : race.typeId == fae() ? 9 : race.typeId == TypeId::intern("dwarf") ? 12
                                    : race.typeId == TypeId::intern("undead") ? 11 : race.typeId == TypeId::intern("demon") ? 11 : 14;
            expect(ordered.size() == kinds, race.displayName + " have " +
                   std::to_string(ordered.size()) + " kinds of units");
            sim.tick(SimHarness::secondsToTicks(longest + (recruits > 0 ? 15.0f : usesPacts ? 4.0f : 1.0f)));  // some have to walk there, others wait for the throne
            for (std::size_t i = 0; i < ordered.size(); ++i) {
                const bool isBase = std::ranges::any_of(ordered, [&](const TypeId kind) {
                    return registry().unitOrDefault(kind).convertsFrom == ordered[i];
                });
                expect(numberOf(ordered[i]) + (isBase ? static_cast<std::size_t>(recruits) : 0u) ==
                           before[i] + static_cast<std::size_t>(registry().unitOrDefault(ordered[i]).unitsPerOrder),
                       std::string(ordered[i].str()) + " comes out");
            }
            expect(sim.economy(TeamId::Player).foodUsed == supply + food, race.displayName + " pay their supply");
        }
    }

    // docs/15 chapter 3.3: one hit point can add a blow, and that turns a fight around.
    // docs/17 chapters 2.3 and 2.4: arrows do little to a machine, and siege weapons little to
    // everything else.
    void testBlowsUntilTheFirstFalls() {
        const auto blows = [](const char* attacker, const char* victim) {
            const Unit striker(unitId(attacker));
            Unit struck(unitId(victim));
            int count = 0;
            while (struck.getAction() != rts::core::model::ActionType::Dead && count < 100) {
                struck.takeDamage(striker.getAttackDamage() * rts::core::data::damageMultiplier(
                    striker.getWeaponType(), struck.getArmorType()), nullptr);
                ++count;
            }
            return count;
        };
        const auto check = [&blows](const char* attacker, const char* victim, const int planned) {
            const int needed = blows(attacker, victim);
            expect(needed == planned, std::string(attacker) + " fells " + victim + " with " + std::to_string(needed) +
                   " blows, not the planned " + std::to_string(planned));
        };
        check("warrior", "warrior", 13);
        check("warrior", "orc_warrior", 19);
        check("orc_warrior", "warrior", 10);
        check("orc_warrior", "orc_warrior", 14);

        check("archer", "catapult", 21);
        check("warrior", "catapult", 16);
        check("catapult", "orc_ram", 2);
        check("catapult", "warrior", 3);
        check("pikeman", "orc_wolf", 11);
        check("pikeman", "orc_warrior", 15);

        check("archer", "orc_vulture", 13);
        check("orc_slinger", "pegasus", 7);
        check("pegasus", "orc_slinger", 5);
        check("pegasus", "orc_warrior", 12);
    }

    // A catapult takes down barracks from farther away than a tower will reach (300, docs/14
    // chapter 4.3), and its stone hits what stands next to the target. The ram has to walk up.
    void testSiegeBreaksBuildings() {
        for (const auto* machine : { "catapult", "orc_ram" }) {
            const bool thrown = std::string(machine) == "catapult";
            SimHarness sim(matchConfig());
            std::shared_ptr<Building> target;
            std::shared_ptr<Unit> attacker, beside, away;
            {
                const auto lock = sim.world().acquireWriteLock();
                const auto add = [&sim](const char* id, const int team, const Vector2D& at) {
                    auto unit = std::make_shared<Unit>(unitId(id));
                    unit->setPosition(at);
                    unit->setTeamId(team);
                    sim.world().addElement(unit);
                    return unit;
                };
                target = std::make_shared<Building>(buildingId("barracks"), Vector2D { 1500.0f, 1000.0f }, TeamId::Enemy);
                sim.world().addElement(target);
                attacker = add(machine, TeamId::Player, { 900.0f, 1000.0f });
                attacker->attack(target.get());
                // Out of sight of the catapult, and soldiers, whom the computer does not send to work.
                beside = add("warrior", TeamId::Enemy, { 1500.0f, 1500.0f });
                away = add("warrior", TeamId::Enemy, { 1560.0f, 1500.0f });
            }
            const float whole = target->getMaxHp();
            sim.tickUntil([&] { return target->getHp() < whole; }, SimHarness::secondsToTicks(20.0f));
            const float wall = target->getPosition().x - target->bodyHalfExtents().x.toFloat();
            const float gap = wall - attacker->getPosition().x;
            expect(thrown ? gap > 340.0f && gap <= 360.0f : gap <= 80.0f, std::string(machine) + " hits the barracks from " +
                   std::to_string(gap) + " px");
            expect(sim.tickUntil([&] { return target->getAction() == rts::core::model::ActionType::Dead; },
                                 SimHarness::secondsToTicks(40.0f)),
                   std::string(machine) + " brings them down within 40 seconds");

            if (!thrown) continue;
            {
                const auto lock = sim.world().acquireWriteLock();
                attacker->attack(beside.get());
            }
            sim.tickUntil([&] { return beside->getHp() < beside->getMaxHp(); }, SimHarness::secondsToTicks(20.0f));
            // 56 x 0.7, half of that 60 px away, and one less for the armor.
            const auto lost = [](const Unit& unit) { return unit.getMaxHp() - unit.getHp(); };
            expect(std::abs(lost(*beside) - 38.2f) < 0.1f && std::abs(lost(*away) - 18.6f) < 0.1f,
                   "the stone hurts the one it hits (" + std::to_string(lost(*beside)) + ") and the one beside it (" +
                   std::to_string(lost(*away)) + ")");
        }
    }

    // docs/15 chapter 4.1: what an army costs with its supply and its time in the barracks. The
    // price and the time of the recruit it is made of are part of it.
    float fullCost(const TypeId id) {
        const auto& unit = registry().unitOrDefault(id);
        const auto cost = registry().fullCost(unit);
        const float seconds = unit.buildTimeSeconds +
            (unit.convertsFrom.valid() ? registry().unitOrDefault(unit.convertsFrom).buildTimeSeconds : 0.0f);
        return (static_cast<float>(cost.gold + cost.mana + 5 * cost.food) + 0.8f * seconds) /
               static_cast<float>(unit.unitsPerOrder);
    }

    using Army = std::vector<std::pair<const char*, int>>;

    // Rows of nine as the battles of the plan were measured: melee in front, the kinds of one
    // line taking turns. `ahead` is the way to the enemy. How they stand decides a lot.
    std::vector<std::shared_ptr<Unit>> lineUp(SimHarness& sim, const int team, Army army, const float ahead) {
        std::vector<std::shared_ptr<Unit>> placed;
        float back = 250.0f;
        for (const bool ranged : { false, true }) {
            std::vector<TypeId> line;
            for (bool more = true; more;) {
                more = false;
                for (auto& [id, left] : army) {
                    if (left == 0 || (registry().unitOrDefault(unitId(id)).attackRange > 120.0f) != ranged) continue;
                    line.push_back(unitId(id));
                    more = --left > 0 || more;
                }
            }
            for (std::size_t first = 0; first < line.size(); first += 9, back += 64.0f) {
                const auto inRow = std::min<std::size_t>(9, line.size() - first);
                for (std::size_t i = 0; i < inRow; ++i) {
                    auto unit = std::make_shared<Unit>(line[first + i]);
                    const float y = 1280.0f + 64.0f * (static_cast<float>(i) - static_cast<float>(inRow - 1) / 2.0f);
                    unit->setPosition({ 1280.0f - ahead * back, y });
                    unit->setTeamId(team);
                    sim.world().addElement(unit);
                    placed.push_back(unit);
                }
            }
        }
        return placed;
    }

    // Late armies of the same cost, in two sizes and with the sides swapped. No race may win that
    // clearly: the plan allows 20 % on average (chapter 4.2). A single battle swings much more.
    void testLateArmiesAreEven() {
        const std::pair<Army, Army> battles[] = {
            { { { "human_recruit", 2 }, { "human_javelineer", 3 }, { "human_shield", 4 }, { "human_pike", 4 },
                { "human_arbalest", 4 }, { "human_courier", 1 }, { "human_knight", 3 }, { "human_alchemist", 1 },
                { "human_mage", 2 }, { "human_trebuchet", 1 }, { "human_skyguard", 1 } },
              { { "monster_herder", 4 }, { "monster_netter", 3 }, { "monster_wolf", 4 }, { "monster_boar", 2 },
                { "monster_venom", 4 }, { "monster_spider", 2 }, { "monster_troll", 2 }, { "monster_ogre", 1 },
                { "monster_harpy", 2 }, { "monster_wyvern", 1 } } },
            { { { "human_recruit", 2 }, { "human_javelineer", 4 }, { "human_shield", 5 }, { "human_pike", 5 },
                { "human_arbalest", 5 }, { "human_courier", 1 }, { "human_knight", 4 }, { "human_alchemist", 1 },
                { "human_mage", 3 }, { "human_trebuchet", 1 }, { "human_skyguard", 1 }, { "human_glider", 1 } },
              { { "monster_herder", 5 }, { "monster_netter", 4 }, { "monster_wolf", 4 }, { "monster_boar", 3 },
                { "monster_venom", 4 }, { "monster_spider", 4 }, { "monster_troll", 2 }, { "monster_ogre", 1 },
                { "monster_basalt", 1 }, { "monster_harpy", 3 }, { "monster_wyvern", 1 } } }
        };
        const auto costOf = [](const Army& army) {
            float cost = 0.0f;
            for (const auto& [id, number] : army) cost += fullCost(unitId(id)) * static_cast<float>(number);
            return cost;
        };
        const auto left = [](const std::vector<std::shared_ptr<Unit>>& army) {
            float now = 0.0f, whole = 0.0f;
            for (const auto& unit : army) {
                const float value = fullCost(unit->typeId());
                whole += value;
                if (unit->getAction() != rts::core::model::ActionType::Dead) now += value * unit->getHp() / unit->getMaxHp();
            }
            return now / whole;
        };
        const auto path = (g_dir / "field.json").string();
        std::ofstream(path) << R"({ "width": 160, "height": 160, "tileSize": 16, "resources": [], "units": [],
            "buildings": [ { "type": "town_hall", "team": "player", "x": 200, "y": 2300 },
                           { "type": "town_hall", "team": "enemy", "x": 2300, "y": 200 } ] })";
        float lead = 0.0f;
        for (const auto& [humans, monsters] : battles) {
            expect(std::abs(costOf(humans) / costOf(monsters) - 1.0f) < 0.06f, "the two armies cost the same (" +
                   std::to_string(costOf(humans)) + " and " + std::to_string(costOf(monsters)) + ")");
            for (const bool swapped : { false, true }) {
                auto config = matchConfig();
                config.mapPath = path;
                SimHarness sim(config);
                std::vector<std::shared_ptr<Unit>> west, east;
                {
                    const auto lock = sim.world().acquireWriteLock();
                    west = lineUp(sim, TeamId::Player, swapped ? monsters : humans, 1.0f);
                    east = lineUp(sim, TeamId::Enemy, swapped ? humans : monsters, -1.0f);
                    for (const auto& unit : west) unit->attackMove({ 1530.0f, unit->getPosition().y });
                    for (const auto& unit : east) unit->attackMove({ 1030.0f, unit->getPosition().y });
                }
                // The last ones may walk past each other out of sight, so the time is limited.
                sim.tickUntil([&] { return left(west) == 0.0f || left(east) == 0.0f; },
                              SimHarness::secondsToTicks(60.0f));
                lead += (left(swapped ? east : west) - left(swapped ? west : east)) / 4.0f;
            }
        }
        std::cout << "[rts_races] late armies: humans lead by " << static_cast<int>(lead * 100.0f) << " %\n";
        expect(std::abs(lead) <= 0.2f, "neither race wins by much (" + std::to_string(lead) + ")");
    }

    // Every building goes up next to those it asks for, and not when one of them is missing.
    void testHigherBuildingsComeLater() {
        const auto path = (g_dir / "bare.json").string();
        std::ofstream(path) << R"({ "width": 64, "height": 64, "tileSize": 32, "resources": [],
            "startResources": { "player": { "gold": 2000, "mana": 1000 }, "enemy": { "gold": 0, "mana": 0 } },
            "buildings": [ { "start_role": "main_building", "team": "player", "x": 256, "y": 256 },
                           { "start_role": "main_building", "team": "enemy", "x": 1700, "y": 1700 } ],
            "units": [ { "start_role": "worker", "team": "player", "x": 500, "y": 700 } ] })";
        for (const auto& race : registry().races()) {
            for (const auto id : race.buildings) {
                const auto& data = registry().buildingOrDefault(id);
                if (data.isMainBuilding || data.extracts) continue;
                // Once with everything it asks for, then without one of them at a time.
                for (int without = -1; without < static_cast<int>(data.requirements.size()); ++without) {
                    const bool missesMain = without >= 0 && registry().buildingOrDefault(
                        data.requirements[static_cast<std::size_t>(without)].front()).isMainBuilding;
                    if (missesMain) continue;  // the match would be over
                    auto config = matchConfig(race.typeId);
                    config.mapPath = path;
                    SimHarness sim(config);
                    {
                        const auto lock = sim.world().acquireWriteLock();
                        float x = 900.0f;
                        for (int i = 0; i < static_cast<int>(data.requirements.size()); ++i) {
                            const auto needed = data.requirements[static_cast<std::size_t>(i)].front();
                            if (i == without || registry().buildingOrDefault(needed).isMainBuilding) continue;
                            sim.world().addElement(std::make_shared<Building>(needed, Vector2D { x, 1000.0f }, TeamId::Player));
                            x += 300.0f;
                        }
                    }
                    selectFirst<Unit>(sim, std::string(registry().workerOf(race).str()).c_str());
                    sim.send(command::BuildCommand(id, { 900.0f, 500.0f }));
                    const auto lock = sim.world().acquireReadLock();
                    expect(sim.buildings(TeamId::Player, id).empty() == (without >= 0),
                           std::string(id.str()) + (without >= 0 ? " waits for what it needs" : " goes up once that stands"));
                }
            }
        }
    }

    // The computer without barracks builds the one of its race, and its army comes from there or,
    // because the player has a flyer, from where those are trained who can hit it.
    void testComputerPlaysItsRace() {
        for (const bool monsters : { false, true }) {
            SimHarness sim(matchConfig(human(), monsters ? monster() : human()));
            sim.tick(SimHarness::secondsToTicks(50.0f));
            const auto has = belongings(sim, TeamId::Enemy);
            const bool ownArmy = has.find(monsters ? "monster_hunting_ground" : "human_muster") != std::string::npos &&
                                 (has.find(monsters ? "monster_herder" : "human_recruit") != std::string::npos ||
                                  has.find(monsters ? "monster_netter" : "human_javelineer") != std::string::npos);
            const bool foreign = monsters ? has.find("human_") != std::string::npos
                                      : has.find("monster_") != std::string::npos;
            expect(ownArmy && !foreign, "the computer raises an army of its race: " + has);
        }
    }

    // In a long match the computer raises houses in time and every building of its race, and
    // trains all of its kinds. It used to stop at the supply of its town hall with one kind.
    void testComputerReachesTheHigherUnits() {
        for (const auto& race : registry().races()) {
            const auto path = (g_dir / "rich.json").string();
            std::ofstream(path) << R"({ "width": 96, "height": 96, "tileSize": 32,
                "startResources": { "player": { "gold": 0, "mana": 0 }, "enemy": { "gold": 400, "mana": 300 } },
                "buildings": [ { "type": "town_hall", "team": "player", "x": 320, "y": 320 },
                               { "type": "town_hall", "team": "enemy", "x": 2304, "y": 2304 } ],
                "units": [ { "type": "worker", "team": "enemy", "x": 2080, "y": 2240 },
                           { "type": "worker", "team": "enemy", "x": 2080, "y": 2304 },
                           { "type": "worker", "team": "enemy", "x": 2080, "y": 2368 } ],
                "resources": [ { "type": "gold", "x": 2720, "y": 2112 }, { "type": "gold", "x": 2720, "y": 2240 },
                               { "type": "gold", "x": 2720, "y": 2368 }, { "type": "gold", "x": 2720, "y": 2496 },
                               { "type": "gold", "x": 2912, "y": 2176 }, { "type": "gold", "x": 2912, "y": 2304 },
                               { "type": "gold", "x": 2912, "y": 2432 }, { "type": "mana", "x": 2208, "y": 2624 },
                               { "type": "mana", "x": 2400, "y": 2624 } ] })";
            auto config = matchConfig({}, race.typeId);
            config.mapPath = path;  // passive, so that nobody dies and the match goes on
            SimHarness sim(config);
            std::vector<TypeId> missing;
            std::set<TypeId> trained;
            const auto hasAll = [&] {
                missing.clear();
                for (const auto building : race.buildings) {
                    const auto& data = registry().buildingOrDefault(building);
                    // An altar only turns spirits it has into others. The computer trains those it wants.
                    if (!data.isMainBuilding && data.attunes.kinds.empty() && sim.buildings(TeamId::Enemy, building).empty()) missing.push_back(building);
                    for (const auto unit : data.produces) {
                        // Against nobody in the air it has no use for those that reach only flyers.
                        const auto& kind = registry().unitOrDefault(unit);
                        if (kind.attacksAir && !kind.attacksGround) continue;
                        const auto units = sim.units(TeamId::Enemy, unit);
                        if (!units.empty()) trained.insert(unit);
                        if (!trained.contains(unit)) missing.push_back(unit);
                    }
                }
                return missing.empty();
            };
            bool all = false;
            for (int i = 0; i < 54 && !all; ++i) {  // nine minutes
                all = sim.tickUntil(hasAll, SimHarness::secondsToTicks(10.0f));
                // Nobody attacks here, so its army would fill the supply before the last kind has
                // its turn. Of what it has plenty of some fall now and then, as in a real match.
                if (sim.economy(TeamId::Enemy).foodUsed < 140) continue;
                for (const auto kind : trained) {
                    const auto units = sim.units(TeamId::Enemy, kind);
                    if (units.size() < 3 || !units.front()->countsAsArmy()) continue;
                    const auto lock = sim.world().acquireWriteLock();
                    units.front()->takeDamage(10000.0f, nullptr);  // more would not fit in a Fixed once it has armour research
                }
            }
            std::string names;
            for (const auto id : missing) names += " " + std::string(id.str());
            expect(all, "the computer gets to everything " + race.displayName + " have within 9 minutes, but not to" + names);
            expect(sim.economy(TeamId::Enemy).foodCapacity > 36, "with more than one house (" +
                   std::to_string(sim.economy(TeamId::Enemy).foodCapacity) + " supply)");
        }
    }

    // Two workers in six mine mana. When the gold piles up and the mana is gone a third one joins
    // them; it used to wait for ages for the mana of its machines with thousands of gold in hand.
    // With more mana than it can use all of them go for the gold.
    void testComputerMovesWorkersToWhatIsScarce() {
        const auto manaWorkers = [](const int gold, const int mana) {
            const auto path = (g_dir / "stock.json").string();
            std::ofstream(path) << R"({ "width": 128, "height": 128, "tileSize": 16,
                "startResources": { "player": { "gold": 0, "mana": 0 }, "enemy": { "gold": )" << gold << R"(, "mana": )" << mana << R"( } },
                "buildings": [ { "type": "town_hall", "team": "player", "x": 200, "y": 200 },
                               { "type": "town_hall", "team": "enemy", "x": 1500, "y": 1500 } ],
                "units": [ { "type": "worker", "team": "enemy", "x": 1400, "y": 1600 },
                           { "type": "worker", "team": "enemy", "x": 1430, "y": 1660 },
                           { "type": "worker", "team": "enemy", "x": 1460, "y": 1600 },
                           { "type": "worker", "team": "enemy", "x": 1490, "y": 1660 },
                           { "type": "worker", "team": "enemy", "x": 1520, "y": 1600 },
                           { "type": "worker", "team": "enemy", "x": 1550, "y": 1660 } ],
                "resources": [ { "type": "gold", "x": 1740, "y": 1400 }, { "type": "gold", "x": 1740, "y": 1500 },
                               { "type": "gold", "x": 1740, "y": 1600 }, { "type": "mana", "x": 1400, "y": 1760 },
                               { "type": "mana", "x": 1500, "y": 1760 } ] })";
            auto config = matchConfig();
            config.mapPath = path;
            SimHarness sim(config);
            {
                const auto lock = sim.world().acquireWriteLock();  // so that nobody has to build
                sim.world().addElement(std::make_shared<Building>(buildingId("human_refinery"), Vector2D { 1400.0f, 1760.0f }, TeamId::Enemy));
                sim.world().addElement(std::make_shared<Building>(buildingId("human_muster"), Vector2D { 1300.0f, 1400.0f }, TeamId::Enemy));
                sim.world().addElement(std::make_shared<Building>(buildingId("human_muster"), Vector2D { 1300.0f, 1200.0f }, TeamId::Enemy));
            }
            sim.tick(SimHarness::secondsToTicks(9.0f));
            const auto lock = sim.world().acquireReadLock();
            return sim.all<Unit>([](const Unit& u) {
                return u.getTeamId() == TeamId::Enemy && u.getAction() == rts::core::model::ActionType::Gather &&
                       u.targetGatherType() == rts::core::model::ResourceNode::ResourceType::Mana;
            }).size();
        };
        const auto even = manaWorkers(0, 0), rich = manaWorkers(5000, 0), flush = manaWorkers(0, 5000);
        expect(even == 2 && rich == 3 && flush == 0, "workers on mana: " + std::to_string(even) + " usually, " +
               std::to_string(rich) + " with much gold, " + std::to_string(flush) + " with much mana");
    }

    // The builder dies on the way. The site used to stay as it was, and with it the whole plan.
    void testComputerFinishesWhatItStarted() {
        SimHarness sim(matchConfig(human(), monster()));
        {
            const auto lock = sim.world().acquireWriteLock();
            auto second = std::make_shared<Unit>(unitId("monster_burrower"));
            second->setPosition({ 1560.0f, 1700.0f });
            second->setTeamId(TeamId::Enemy);
            sim.world().addElement(second);
        }
        std::shared_ptr<Unit> builder;
        const bool started = sim.tickUntil([&] {
            for (const auto& unit : sim.all<Unit>([](const Unit& u) {
                     return u.getTeamId() == TeamId::Enemy && u.getAction() == rts::core::model::ActionType::Build; })) {
                builder = unit;
            }
            return builder != nullptr;
        }, SimHarness::secondsToTicks(20.0f));
        expect(started, "the computer starts its first building");
        if (!started) return;
        {
            const auto lock = sim.world().acquireWriteLock();
            builder->takeDamage(1000.0f, nullptr);
        }
        expect(sim.tickUntil([&] {
            const auto barracks = sim.buildings(TeamId::Enemy, buildingId("monster_hunting_ground"));
            return !barracks.empty() && barracks.front()->isComplete();
        }, SimHarness::secondsToTicks(60.0f)), "another worker finishes it");
    }

    void testSavesKeepTheRace() {
        SimHarness sim(matchConfig(monster(), human()));
        sim.tick(30);
        sim.send(command::SaveGameCommand());
        const auto saved = sim.worldHash();

        // Loaded into a match of humans: from then on it is the monster match, also after a restart.
        SimHarness other(matchConfig());
        other.send(command::LoadGameCommand());
        expect(other.worldHash() == saved && other.world().player(TeamId::Player)->race == monster() &&
               other.world().player(TeamId::Enemy)->race == human(), "a save brings back the races");
        selectFirst<Unit>(other, "monster_burrower");
        other.send(command::BuildCommand(buildingId("monster_hunting_ground"), kSite));
        expect(count(other, TeamId::Player, "monster_hunting_ground") == 2, "and what they can build");
        other.send(command::SurrenderCommand());
        other.send(command::RestartCommand());
        expect(belongings(other, TeamId::Player).starts_with("monster_den "), "a restart keeps them");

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
        expect(belongings(other, TeamId::Player).starts_with("monster_den "), "and keeps what is standing there");
    }

    void testReplaysKeepTheRace() {
        constexpr int kTicks = 300;
        SimHarness sim(matchConfig(monster(), monster()));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        selectFirst<Unit>(sim, "monster_burrower");
        sim.send(command::BuildCommand(buildingId("monster_hunting_ground"), kSite));
        sim.tick(kTicks);
        const auto recorded = sim.worldHash();
        sim.send(command::ToggleRecordCommand());  // stop and save

        SimHarness viewer(matchConfig(human(), human()));
        viewer.send(command::PlayReplayCommand());
        viewer.tick(kTicks);
        expect(viewer.worldHash() == recorded && count(viewer, TeamId::Player, "monster_hunting_ground") == 2,
               "a replay brings its races along");

        // A replay from before there were races shows humans, whatever is chosen for the next match.
        const auto path = g_dir / "replay.json";
        nlohmann::json doc;
        std::ifstream(path) >> doc;
        doc["metadata"].erase("races");
        std::ofstream(path) << doc;
        SimHarness old(matchConfig(monster(), monster()));
        old.send(command::PlayReplayCommand());
        old.tick();
        expect(belongings(old, TeamId::Player).starts_with("human_capital ") &&
               belongings(old, TeamId::Enemy).starts_with("human_capital "), "an old replay stays one of humans");
    }

    // The worker's menu offers the buildings of the race, and the build hotkey knows them too.
    void testMenuShowsTheRace() {
        namespace render = rts::core::render;
        for (const bool monsters : { false, true }) {
            command::LogicCommandBus logicBus;
            command::LogicCommandRouter logicRouter;
            rts::core::world::GameWorld world;
            rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, matchConfig(monsters ? monster() : human()));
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
            expect(menu == (monsters ? "우두머리 굴, 먹이 저장굴, 사냥터, 결정 채굴굴, 야수 소굴, 늪 웅덩이, 바위 둥지, 바람 절벽, "
                                   "진화 둥지, 고대 용의 제단, "
                                 : "왕도, 숙영가, 징집소, 마정석 정제소, 연병장, 병기 공방, 역참, 왕립 대장간, "
                                   "왕립 학술원, 마법 연구탑, "),
                   "the menu is the race's: " + menu);

            // The second page is for what the race studies in, and each page fits on the command card.
            bool open = false, second = false;
            std::string studied;
            int first = 0;
            uiRouter.dispatch(command::KeyPressedCommand(rts::core::model::Key::V, rts::core::model::Scan::Unknown,
                                                         rts::core::model::KeyModifier::None));
            {
                const auto lock = world.acquireReadLock();
                ui.syncWithWorld();
                ui.render();
            }
            for (const auto& item : renderQueue.commands()) {
                const auto* s = std::get_if<render::UpdateHudSelection>(&item.data);
                if (!s) continue;
                open = s->buildMenuOpen;
                second = s->buildMenuResearch;
                studied.clear();
                first = 0;
                for (const auto& option : s->buildOptions) {
                    if (option.research) studied += option.label + ", ";
                    first += option.research ? 0 : 1;
                }
            }
            expect(open && second && studied == (monsters ? "진화 둥지, 고대 용의 제단, " : "왕립 대장간, 마법 연구탑, ") && first <= 8,
                   "the second page is for research: " + studied);

            // B opens the first page and V the second, and there every building has its key. A key held down
            // counts once, and B alone never brings back what was chosen before.
            const auto press = [&](const char letter, const bool repeated = false) {
                const auto key = static_cast<rts::core::model::Key>(static_cast<int>(rts::core::model::Key::A) + (letter - 'A'));
                uiRouter.dispatch(command::KeyPressedCommand(key, rts::core::model::Scan::Unknown,
                                                             rts::core::model::KeyModifier::None, repeated));
            };
            const auto ordered = [&](const std::string& keys) {
                logicBus.clear();
                for (const char key : keys) {
                    press(key);
                    press(key, true);
                }
                uiRouter.dispatch(command::MouseLeftPressedCommand(camera.worldToScreen(kSite)));
                uiRouter.dispatch(command::MouseLeftReleasedCommand(camera.worldToScreen(kSite)));
                command::LogicCommandPtr sent;
                std::string building;
                while (logicBus.tryPop(sent)) {
                    if (const auto* build = dynamic_cast<const command::BuildCommand*>(sent.get())) building += build->building().str();
                }
                uiRouter.dispatch(command::MouseRightPressedCommand({}));  // whatever is still armed goes away
                return building;
            };
            {
                const auto lock = world.acquireWriteLock();
                auto resources = world.playerResources(TeamId::Player);
                resources.gold = resources.mana = 5000;
                world.setPlayerResources(TeamId::Player, resources);
            }
            const auto gives = [&](const std::string& keys, const std::string& wanted) {
                uiRouter.dispatch(command::ShowBuildMenuCommand(false));
                const auto got = ordered(keys);
                expect(got == wanted, keys + " builds \"" + got + "\" instead of \"" + wanted + "\"");
            };
            gives("BB", monsters ? "monster_hunting_ground" : "human_muster");
            gives("BS", monsters ? "monster_larder" : "human_quarters");
            gives("B", "");
            gives("BZ", "");
            gives("BE", "");  // is on the other page
        }
    }

    // On each page of the build menu every building has a letter of its own.
    void testBuildingKeys() {
        const auto& registry = rts::core::data::DataRegistry::global();
        for (const auto& race : registry.races()) {
            for (const bool research : { false, true }) {
                std::string keys;
                for (const auto building : race.buildings) {
                    const auto& data = registry.buildingOrDefault(building);
                    if (data.isResearch != research) continue;
                    expect(data.hotkey.size() == 1 && keys.find(data.hotkey) == std::string::npos,
                           std::string(building.str()) + " has no key of its own: \"" + data.hotkey + "\"");
                    keys += data.hotkey;
                }
            }
        }
    }

    // Two buttons on the page that chooses the map, and the match that starts from there.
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
        click("게임 시작");
        expect(textAt("나: 인간").x > 0.0f && textAt("컴퓨터: 몬스터").x > 0.0f, "it starts with humans against monsters");
        click("나: 인간");
        click("컴퓨터: 몬스터");
        expect(textAt("나: 몬스터").x > 0.0f && textAt("컴퓨터: 요정족").x > 0.0f, "a click takes the next race");
        click("시작");
        command::LogicCommandPtr sent;
        expect(logicBus.tryPop(sent) && dynamic_cast<const command::SceneChangeCommand*>(sent.get()), "the match starts");
        config.mapPath = matchConfig().mapPath;  // a small one instead of the one that was chosen
        SimHarness sim(config);
        expect(belongings(sim, TeamId::Player).starts_with("monster_den ") &&
               belongings(sim, TeamId::Enemy).starts_with("fae_world_tree "), "with the races of the buttons");
        click("나: 몬스터");
        click("나: 요정족");
        click("나: 드워프");
        click("나: 언데드");
        click("나: 마족");
        expect(textAt("나: 인간").x > 0.0f, "after the last race comes the first one");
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
    testBuildingsTrainWhatTheyList();
    testLateArmiesAreEven();
    testHigherBuildingsComeLater();
    testComputerPlaysItsRace();
    testComputerReachesTheHigherUnits();
    testComputerMovesWorkersToWhatIsScarce();
    testComputerFinishesWhatItStarted();
    testSavesKeepTheRace();
    testReplaysKeepTheRace();
    testMenuShowsTheRace();
    testBuildingKeys();
    testLobbyChoosesTheRaces();
    // Rules measured with the peoples of before.
    rts::test::loadOldRaces();
    testBlowsUntilTheFirstFalls();
    testSiegeBreaksBuildings();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures != 0) {
        std::cerr << "[rts_races] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_races] all checks passed\n";
    return 0;
}
