// tests/rts_air.cpp
//
// Units that fly (docs/17 step 3, ADR-0017): they go straight over everything, push nobody on
// the ground, and only some weapons reach them. With the shipped data.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/Flight.hpp"
#include "core/model/Projectile.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::data::MovementDomain;
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    using UnitPtr = std::shared_ptr<Unit>;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_air] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    const rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }

    std::filesystem::path g_dir;  // the maps, the saves and the replays

    rts::core::app::MatchConfig matchConfig(const char* map = "empty.json", const bool passive = true) {
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / map).string();
        config.enemyAiPassive = passive;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    struct Field {
        SimHarness sim { matchConfig() };

        UnitPtr add(const char* id, const float x, const float y, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto unit = std::make_shared<Unit>(unitId(id));
            unit->setPosition({ x, y });
            unit->setTeamId(team);
            sim.world().addElement(unit);
            return unit;
        }

        std::shared_ptr<Building> build(const char* id, const float x, const float y, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto building = std::make_shared<Building>(buildingId(id), Vector2D { x, y }, team);
            sim.world().addElement(building);
            return building;
        }

        void order(const std::function<void()>& give) {
            const auto lock = sim.world().acquireWriteLock();
            give();
        }

        void select(const std::vector<UnitPtr>& units) {
            for (std::size_t i = 0; i < units.size(); ++i) {
                const auto at = rts::core::model::shownPosition(*units[i]);
                sim.send(command::SelectCommand(at, at, i > 0));
            }
        }

        void run(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }
        bool until(const std::function<bool()>& happened, const float seconds) {
            return sim.tickUntil(happened, SimHarness::secondsToTicks(seconds));
        }
    };

    float distance(const Vector2D& a, const Vector2D& b) { return std::hypot(a.x - b.x, a.y - b.y); }
    float lost(const Unit& unit) { return unit.getMaxHp() - unit.getHp(); }

    // Water across the whole map, a building and a row of soldiers are all in the way.
    void testFliesStraightOverEverything() {
        for (const auto* id : { "pegasus", "orc_vulture" }) {
            Field field { SimHarness(matchConfig("river.json")) };
            field.build("barracks", 1100, 1008);
            std::vector<UnitPtr> row;
            for (int i = 0; i < 5; ++i) row.push_back(field.add("warrior", 900, 880.0f + 64.0f * static_cast<float>(i)));
            const auto flyer = field.add(id, 700, 1008);
            const auto walker = field.add("cavalry", 700, 1300);
            const Vector2D goal { 1700.0f, 1008.0f };
            field.select({ flyer });
            field.sim.send(command::MoveCommand(goal));
            field.select({ walker });
            field.sim.send(command::MoveCommand({ goal.x, 1300.0f }));

            const float seconds = 1000.0f / registry().unitOrDefault(unitId(id)).moveSpeed;
            float aside = 0.0f;
            const bool there = field.until([&] {
                aside = std::max(aside, std::abs(flyer->getPosition().y - goal.y));
                return distance(flyer->getPosition(), goal) < 12.0f;
            }, seconds + 0.5f);
            expect(there && aside < 1.0f, std::string(id) + " flies straight there in " + std::to_string(seconds) +
                   " s (" + std::to_string(distance(flyer->getPosition(), goal)) + " px left, " +
                   std::to_string(aside) + " px aside)");
            field.run(8.0f);
            expect(walker->getPosition().x < 1312.0f, "a horseman stays on this side of the river (x " +
                   std::to_string(walker->getPosition().x) + ")");
            for (int i = 0; i < 5; ++i) {
                expect(row[i]->getPosition().x == 900.0f && row[i]->getPosition().y == 880.0f + 64.0f * static_cast<float>(i),
                       "and nobody below is pushed aside");
            }
        }
    }

    void testStaysOnTheMap() {
        Field field;
        const auto flyer = field.add("pegasus", 300, 1000);
        field.order([&] { flyer->moveTo({ -400.0f, 1000.0f }); });
        field.run(6.0f);
        expect(flyer->getPosition().x >= 0.0f && flyer->getPosition().x < 200.0f,
               "the edge of the map stops a flyer (x " + std::to_string(flyer->getPosition().x) + ")");
    }

    // They come out of one spot, and then hover side by side. Soldiers below take no part in it.
    void testHoverApart() {
        Field field;
        std::vector<UnitPtr> flock;
        for (int i = 0; i < 6; ++i) flock.push_back(field.add("pegasus", 1000.0f + static_cast<float>(i), 1000.0f));
        const auto soldier = field.add("warrior", 1000, 1000);
        field.run(4.0f);
        float closest = 1000.0f;
        for (std::size_t i = 0; i < flock.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                closest = std::min(closest, distance(flock[i]->getPosition(), flock[j]->getPosition()));
            }
        }
        expect(closest >= 1.8f * flock.front()->getCollisionRadius(), "flyers hover next to each other (" +
               std::to_string(closest) + " px)");
        expect(soldier->getPosition().x == 1000.0f && soldier->getPosition().y == 1000.0f, "and above whoever stands there");

        // Once apart they hang still.
        const auto before = flock.front()->getPosition();
        field.run(3.0f);
        expect(distance(before, flock.front()->getPosition()) < 2.0f, "without drifting on");
    }

    // Each layer lines up around the target by itself, as if the other one were not there.
    void testBothLayersReachTheSameGoal() {
        // How far from the goal the last soldier and the last flyer end up.
        const auto farthest = [](const bool soldiers, const bool flyers) {
            Field field;
            std::vector<UnitPtr> all;
            for (int i = 0; i < 6; ++i) {
                const float y = 800.0f + 64.0f * static_cast<float>(i);
                if (soldiers) all.push_back(field.add("warrior", 700, y));
                if (flyers) all.push_back(field.add("pegasus", 600, y));
            }
            field.select(all);
            const Vector2D goal { 1300.0f, 1000.0f };
            field.sim.send(command::MoveCommand(goal));
            field.run(12.0f);
            std::pair result { 0.0f, 0.0f };
            for (const auto& unit : all) {
                auto& far = unit->isFlying() ? result.second : result.first;
                far = std::max(far, distance(unit->getPosition(), goal));
            }
            return result;
        };
        const auto [soldier, flyer] = farthest(true, true);
        const float soldierAlone = farthest(true, false).first, flyerAlone = farthest(false, true).second;
        expect(std::abs(soldier - soldierAlone) < 4.0f && std::abs(flyer - flyerAlone) < 4.0f,
               "both stand as near as without the others: soldiers " + std::to_string(soldier) + " px (alone " +
               std::to_string(soldierAlone) + "), flyers " + std::to_string(flyer) + " px (alone " +
               std::to_string(flyerAlone) + ")");
    }

    // docs/17: whoever fights hand to hand and whoever breaks walls does not reach them.
    void testWhoReachesAFlyer() {
        Field field;
        const std::set<std::string> cannot {
            "worker", "warrior", "pikeman", "cavalry", "knight", "catapult",
            "orc_worker", "orc_warrior", "orc_banner", "orc_wolf", "orc_champion", "orc_berserker", "orc_ram",
            "monster_burrower", "monster_herder", "monster_wolf", "monster_boar", "monster_spider", "monster_basalt",
            "monster_troll", "monster_ogre", "monster_wyvern",
            "fae_keeper", "fae_fire", "fae_earth", "fae_cinder", "fae_magma", "fae_silt",
            "dwarf_miner", "dwarf_bulwark", "dwarf_chassis", "dwarf_rune_golem", "dwarf_flamer",
            "dwarf_howitzer", "dwarf_zeppelin",
            "fae_pollen", "undead_digger", "undead_cart", "undead_bones", "undead_ghoul", "undead_giant", "undead_ossuary", "undead_duelist",
            "demon_scribe", "demon_chain", "demon_lancer", "demon_maw", "demon_ashray", "demon_wolfkin", "demon_bearkin"
        };
        const auto flyer = field.add("pegasus", 1000, 1000, TeamId::Enemy);
        const auto soldier = field.add("warrior", 1000, 1000, TeamId::Enemy);
        std::set<std::string> found;
        const auto check = [&](const rts::core::type::TypeId id) {
            Unit unit(id);
            unit.setTeamId(TeamId::Player);
            if (!unit.canAttackTarget(flyer.get())) found.insert(std::string(id.str()));
            // The star chaser and the clockwork hawk are for flyers only. The fitter keeps its distance.
            // The cart and those who heal fight nobody.
            if (id.str() == "undead_cart" || id.str() == "human_medic" || id.str() == "fae_pollen") return;
            if (id.str() == "dwarf_flak" || id.str() == "dwarf_clockhawk") return;
            expect(unit.canAttackTarget(soldier.get()), std::string(id.str()) + " reaches what is on the ground");
        };
        for (const auto& race : registry().races()) {
            for (const auto building : race.buildings) {
                std::ranges::for_each(registry().buildingOrDefault(building).produces, check);
            }
        }
        std::ranges::for_each(registry().fusions(), check);
        std::string names;
        for (const auto& id : found) names += " " + id;
        expect(found == cannot, "these cannot hit a flyer:" + names);
    }

    // A warrior stands below and can only watch, the archer shoots.
    void testSwordsLeaveFlyersAlone() {
        Field field;
        const auto flyer = field.add("orc_vulture", 1000, 1000, TeamId::Enemy);
        const auto warrior = field.add("warrior", 1040, 1000);
        field.order([&] { flyer->attack(warrior.get()); });
        field.run(4.0f);
        expect(lost(*flyer) == 0.0f && lost(*warrior) > 0.0f && warrior->getAction() != ActionType::Attack,
               "a warrior cannot hit back at a flyer");
        const auto archer = field.add("archer", 1200, 1000);
        expect(field.until([&] { return lost(*flyer) > 0.0f; }, 3.0f), "an archer shoots it down by itself");
        expect(archer->getAction() == ActionType::Attack, "and stays at it");
    }

    // One right click on a flyer with a mixed group: the bows shoot, the swords come along.
    void testOrderToAttackAFlyer() {
        Field field;
        const auto flyer = field.add("orc_vulture", 1400, 1000, TeamId::Enemy);
        const auto warrior = field.add("warrior", 800, 1000), archer = field.add("archer", 800, 1100);
        field.order([&] { flyer->holdPosition(); });
        field.select({ warrior, archer });
        const auto shown = rts::core::model::shownPosition(*flyer);
        field.sim.send(command::AttackCommand(shown, false, flyer->entityId()));
        field.sim.tick();
        expect(archer->getAction() == ActionType::Attack && warrior->getAction() == ActionType::Move,
               "the archer attacks and the warrior walks");
        field.run(8.0f);
        expect(lost(*flyer) > 0.0f, "the flyer is hit");
        expect(distance(warrior->getPosition(), flyer->getPosition()) < 100.0f || flyer->getAction() == ActionType::Dead,
               "and the warrior waits below it");
    }

    // Fire bursts in the air or on the ground, never in both. The blast of the mage of the data
    // is smaller than the room units keep, so this one has the blast of a catapult.
    void testBlastsStayInTheirLayer() {
        for (const bool above : { true, false }) {
            Field field;
            auto data = registry().unitOrDefault(unitId("mage"));
            data.splash = registry().unitOrDefault(unitId("catapult")).splash;
            const auto mage = std::make_shared<Unit>(data);
            field.order([&] {
                mage->setPosition({ 1000.0f, 1000.0f });
                mage->setTeamId(TeamId::Player);
                field.sim.world().addElement(mage);
            });
            const auto flyer = field.add("orc_vulture", 1200, 1000, TeamId::Enemy);
            const auto nextFlyer = field.add("orc_vulture", 1230, 1000, TeamId::Enemy);
            const auto soldier = field.add("orc_warrior", 1200, 1000, TeamId::Enemy);
            const auto nextSoldier = field.add("orc_warrior", 1230, 1000, TeamId::Enemy);
            field.order([&] {
                for (const auto& unit : { flyer, nextFlyer, soldier, nextSoldier }) unit->holdPosition();
                mage->attack(above ? flyer.get() : soldier.get());
            });
            field.until([&] { return lost(*flyer) > 0.0f || lost(*soldier) > 0.0f; }, 5.0f);
            const auto hurt = [&](const UnitPtr& one, const UnitPtr& other) { return lost(*one) > 0.0f && lost(*other) > 0.0f; };
            const auto well = [&](const UnitPtr& one, const UnitPtr& other) { return lost(*one) + lost(*other) == 0.0f; };
            expect(above ? hurt(flyer, nextFlyer) && well(soldier, nextSoldier)
                         : hurt(soldier, nextSoldier) && well(flyer, nextFlyer),
                   above ? "fire in the air burns flyers only" : "fire on the ground burns soldiers only");
        }
    }

    // What the player sees is what the player clicks: the picture above, not the shade below.
    void testClicksGoToThePicture() {
        Field field;
        const auto flyer = field.add("pegasus", 1000, 1000);
        const auto shown = rts::core::model::shownPosition(*flyer);
        expect(shown.y == 1000.0f - rts::core::model::kFlyingAltitude, "the picture is above the place");
        // Only a selected unit follows the order to move.
        const auto selected = [&] {
            field.order([&] { flyer->stop(); });
            field.sim.send(command::MoveCommand({ 1500.0f, 1000.0f }));
            field.sim.tick();
            const bool moves = flyer->getAction() == ActionType::Move;
            field.order([&] {
                flyer->stop();
                flyer->setPosition({ 1000.0f, 1000.0f });
            });
            return moves;
        };
        const auto drag = [&](const Vector2D& from, const Vector2D& to) {
            field.sim.send(command::ClearSelectionCommand());
            field.sim.send(command::SelectCommand(from, to));
            return selected();
        };
        expect(drag(shown, shown), "a click on the picture selects it");
        expect(!drag({ 1000.0f, 1030.0f }, { 1000.0f, 1030.0f }), "a click below its shade does not");
        expect(drag({ 960.0f, 900.0f }, { 1040.0f, 970.0f }), "a box around the picture selects it");
        expect(!drag({ 960.0f, 980.0f }, { 1040.0f, 1060.0f }), "a box around its shade does not");
    }

    // A flyer is in nobody's way on the ground.
    void testTakesNoGround() {
        Field field;
        const auto flyer = field.add("pegasus", 1008, 1008);
        const auto worker = field.add("worker", 1200, 1008);
        field.sim.tick();
        {
            const auto lock = field.sim.world().acquireReadLock();
            const auto cell = field.sim.world().gridTransform().worldToGrid(flyer->getPosition());
            expect(!field.sim.world().isUnitCellOccupied(cell.x, cell.y), "the place below a flyer is free");
        }
        field.select({ worker });
        field.sim.send(command::BuildCommand(buildingId("barracks"), { 1008.0f, 1008.0f }));
        const auto lock = field.sim.world().acquireReadLock();
        expect(field.sim.buildings(TeamId::Player, buildingId("barracks")).size() == 1, "a building goes up below it");
    }

    // Two buildings with water up to their walls. The machine waits inside, the flyer does not.
    void testComesOutAboveTheBuilding() {
        for (const auto* id : { "aviary", "workshop" }) {
            Field field { SimHarness(matchConfig("island.json")) };
            field.sim.tick();  // counts the supply
            std::shared_ptr<Building> building;
            {
                const auto lock = field.sim.world().acquireReadLock();
                building = field.sim.buildings(TeamId::Player, buildingId(id)).front();
            }
            field.sim.send(command::SelectEntityCommand(building->entityId().index, building->entityId().generation));
            const auto unit = registry().buildingOrDefault(buildingId(id)).produces.front();
            field.sim.send(command::TrainUnitCommand(-1, unit));
            expect(building->trainQueueSize() == 1, std::string(unit.str()) + " is in training");
            field.run(registry().unitOrDefault(unit).buildTimeSeconds + 1.0f);
            const auto lock = field.sim.world().acquireReadLock();
            const auto count = field.sim.units(TeamId::Player, unit).size();
            expect(building->trainQueueSize() == 0 && count == (std::string(id) == "aviary" ? 1u : 0u),
                   std::string(unit.str()) + " leaves its island: " + std::to_string(count));
        }
    }

    // Flyers against archers, slingers and a mage, and soldiers below them.
    std::vector<UnitPtr> battle(Field& field) {
        std::vector<UnitPtr> units;
        constexpr const char* kWest[] = { "pegasus", "archer", "pegasus", "mage", "warrior", "ballista" };
        constexpr const char* kEast[] = { "orc_vulture", "orc_slinger", "orc_vulture", "orc_shaman", "orc_warrior", "orc_vulture" };
        for (int i = 0; i < 6; ++i) {
            const float y = 900.0f + 64.0f * static_cast<float>(i);
            units.push_back(field.add(kWest[i], 800.0f, y));
            units.push_back(field.add(kEast[i], 1300.0f, y, TeamId::Enemy));
        }
        field.order([&] {
            for (const auto& unit : units) {
                unit->attackMove({ unit->getTeamId() == TeamId::Player ? 1300.0f : 800.0f, unit->getPosition().y });
            }
        });
        return units;
    }

    void testSavedInTheMiddle() {
        int shotsAtFlyers = 0;
        for (const float seconds : { 2.0f, 3.5f, 5.3f, 7.0f }) {
            Field field;
            const auto units = battle(field);
            field.run(seconds);
            // Then the first tick with a shot on its way up.
            const auto flying = [&] {
                return std::ranges::any_of(field.sim.world().projectiles(), [](const auto& shot) {
                    return !shot->expired() && shot->targetLayer() == MovementDomain::Air;
                });
            };
            shotsAtFlyers += field.until(flying, 3.0f) ? 1 : 0;
            field.sim.send(command::SaveGameCommand());
            const auto saved = field.sim.worldHash();
            Field loaded;
            loaded.sim.send(command::LoadGameCommand());
            expect(loaded.sim.worldHash() == saved, "a save with shots at flyers comes back the same");
            bool same = true;
            for (int i = 0; i < 450 && same; ++i) {
                field.sim.tick();
                loaded.sim.tick();
                same = field.sim.worldHash() == loaded.sim.worldHash();
            }
            expect(same, "and goes on the same way (saved after " + std::to_string(seconds) + " s)");
        }
        expect(shotsAtFlyers >= 3, "shots were in the air when it was saved (" + std::to_string(shotsAtFlyers) + " of 4)");
    }

    // Where a blast will burst is part of the state, or two matches could part unnoticed.
    void testLayerOfAShotIsHashed() {
        const auto hashWith = [](const MovementDomain layer) {
            Field field;
            field.order([&] {
                field.sim.world().restoreProjectile({ 900.0f, 1000.0f }, nullptr, { 1000.0f, 1000.0f }, layer, 0.0f, 10.0f,
                                                    TeamId::Player, {}, 300.0f, {}, {}, "", { 900.0f, 1000.0f });
            });
            return field.sim.worldHash();
        };
        expect(hashWith(MovementDomain::Ground) == hashWith(MovementDomain::Ground) &&
               hashWith(MovementDomain::Ground) != hashWith(MovementDomain::Air), "the hash knows the layer of a shot");
    }

    void testReplayed() {
        constexpr int kTicks = 600;
        SimHarness sim(matchConfig("armies.json"));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        std::vector<rts::core::ecs::EntityId> own;
        {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.all<Unit>()) {
                if (unit->getTeamId() == TeamId::Player) own.push_back(unit->entityId());
            }
        }
        for (const auto id : own) {
            sim.select(id);
            sim.send(command::AttackMoveCommand(-1, { 1400.0f, 1000.0f }));
        }
        sim.tick(kTicks);
        const auto recorded = sim.worldHash();
        sim.send(command::ToggleRecordCommand());  // stop and save

        SimHarness viewer(matchConfig());
        viewer.send(command::PlayReplayCommand());
        viewer.tick(kTicks);
        expect(viewer.worldHash() == recorded, "a replay ends where the match did");
    }

    // The computer with barracks and an archery range. Against soldiers they take turns; against
    // flyers the range trains archers without a break, and the barracks only spend what is left.
    void testComputerAnswersFlyers() {
        const auto answer = [](const bool flyers) {
            SimHarness sim(matchConfig("computer.json"));
            {
                const auto lock = sim.world().acquireWriteLock();
                for (int i = 0; i < 6; ++i) {
                    auto unit = std::make_shared<Unit>(unitId(flyers ? "orc_vulture" : "orc_warrior"));
                    unit->setPosition({ 300.0f + 64.0f * static_cast<float>(i), 400.0f });
                    unit->setTeamId(TeamId::Player);
                    sim.world().addElement(unit);
                }
            }
            sim.tick(SimHarness::secondsToTicks(45.0f));
            const auto lock = sim.world().acquireReadLock();
            int can = 0, cannot = 0;
            for (const auto& unit : sim.all<Unit>()) {
                if (unit->getTeamId() != TeamId::Enemy || !registry().unitOrDefault(unit->typeId()).countsAsArmy) continue;
                ++(unit->attacksAir() ? can : cannot);
            }
            return std::pair { can, cannot };
        };
        const auto [can, cannot] = answer(true);
        const auto [usualCan, usualCannot] = answer(false);
        expect(can >= 3 && can > usualCan + 1 && cannot < usualCannot,
               "against flyers the computer trains " + std::to_string(can) + " who can hit them and " +
               std::to_string(cannot) + " others, usually " + std::to_string(usualCan) + " and " +
               std::to_string(usualCannot));
    }

    // A flyer attacks the computer's town hall. The archer goes there, the warrior does not run
    // around below it.
    void testComputerDefendsWithWhoCanHelp() {
        Field field { SimHarness(matchConfig("empty.json", false)) };
        field.add("archer", 2000, 400, TeamId::Enemy);
        const auto warrior = field.add("warrior", 2000, 460, TeamId::Enemy);
        field.run(8.0f);  // both walk to where the computer gathers its army
        const auto flyer = field.add("orc_vulture", 2300, 60);
        const auto start = warrior->getPosition();
        field.order([&] { flyer->holdPosition(); });
        expect(field.until([&] { return lost(*flyer) > 0.0f; }, 15.0f), "the archer defends the town hall");
        expect(distance(warrior->getPosition(), start) < 40.0f, "the warrior is of no use there and stays");
    }

    // The picture hangs above its shade, in front of whoever stands on the ground, and a shot
    // from below climbs up to it.
    void testDrawnInTheAir() {
        namespace render = rts::core::render;
        Field field;
        const auto flyer = field.add("monster_harpy", 1300, 1000, TeamId::Enemy);
        const auto soldier = field.add("monster_herder", 1300, 1060, TeamId::Enemy);
        const auto archer = field.add("archer", 1000, 1000);
        field.order([&] {
            flyer->holdPosition();
            soldier->holdPosition();
            archer->attack(flyer.get());
        });
        field.until([&] { return !field.sim.world().projectiles().empty(); }, 5.0f);
        const auto lock = field.sim.world().acquireReadLock();
        struct Picture { float bottom {}, shade {}; int order {}; };
        const auto draw = [](const UnitPtr& unit) {
            rts::core::viewmodel::UnitViewModel view(unit);
            view.update({ .tick = 1, .tickAlpha = 1.0f });
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            Picture picture;
            for (const auto& item : queue.commands()) {
                if (const auto* sprite = std::get_if<render::DrawSprite>(&item.data)) {
                    picture.bottom = sprite->y;
                    picture.order = item.zOrder;
                }
                if (const auto* shadow = std::get_if<render::DrawShadow>(&item.data)) picture.shade = shadow->feet.y;
            }
            return picture;
        };
        const auto above = draw(flyer), below = draw(soldier);
        expect(above.shade == 1000.0f && below.shade == 1060.0f, "both have their shade on the ground");
        expect(above.order > below.order, "a flyer is drawn in front of a soldier who stands nearer");

        const auto& shots = field.sim.world().projectiles();
        expect(!shots.empty(), "the archer has shot");
        if (shots.empty()) return;
        rts::core::viewmodel::ProjectileViewModel view(shots.front());
        view.update({ .tick = 1, .tickAlpha = 1.0f });
        render::RenderQueue queue;
        view.buildRenderCommands(queue);
        const auto* arrow = queue.commands().empty() ? nullptr : std::get_if<render::DrawSprite>(&queue.commands().front().data);
        expect(arrow && arrow->rotation < -5.0f && arrow->rotation > -40.0f,
               "the arrow points up to the flyer (" + std::to_string(arrow ? arrow->rotation : 0.0f) + " degrees)");
    }

    // docs/adr/0018: flyers fight from a distance. The knight stops short of its victim, and the
    // spear of its picture drops from the knight to the ground.
    void testKnightThrowsItsSpear() {
        namespace render = rts::core::render;
        Field field;
        const auto knight = field.add("pegasus", 1000, 1000);
        const auto soldier = field.add("orc_warrior", 1500, 1000, TeamId::Enemy);
        field.order([&] {
            soldier->holdPosition();
            knight->attack(soldier.get());
        });
        expect(field.until([&] { return !field.sim.world().projectiles().empty(); }, 6.0f), "the knight throws");
        {
            const auto lock = field.sim.world().acquireReadLock();
            const auto& shots = field.sim.world().projectiles();
            if (shots.empty()) return;
            rts::core::viewmodel::ProjectileViewModel view(shots.front());
            view.update({ .tick = 1, .tickAlpha = 1.0f });
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            const auto* spear = queue.commands().empty() ? nullptr : std::get_if<render::DrawSprite>(&queue.commands().front().data);
            const auto* picture = registry().sprite("unit.pegasus.blue.projectile");
            expect(spear && picture && spear->texturePath == picture->texture && spear->w == picture->displayW,
                   "what flies is the spear of the data");
            expect(spear && spear->rotation > 5.0f && spear->rotation < 40.0f, "and it points down to the ground (" +
                   std::to_string(spear ? spear->rotation : 0.0f) + " degrees)");
            // 56 px of altitude and 62 px to the raised hand. The horse's chest is at 100.
            const float height = spear ? shots.front()->position().y - spear->y - spear->h * 0.5f : 0.0f;
            expect(height > 105.0f && height < 119.0f, "it leaves the hand, not the horse (" + std::to_string(height) + " px up)");
            const auto& effects = rts::core::world::activeEffects(field.sim.world());
            expect(std::none_of(effects.begin(), effects.end(), [](const auto& effect) {
                return effect.type == rts::core::world::EffectType::AttackFlash;
            }), "a spear is thrown without fire");
        }
        field.until([&] { return lost(*soldier) > 0.0f; }, 2.0f);
        const float apart = distance(knight->getPosition(), soldier->getPosition());
        expect(lost(*soldier) > 0.0f && apart > 150.0f, "it hits from " + std::to_string(apart) + " px away");
        for (const auto* id : { "pegasus", "orc_vulture" }) {
            expect(registry().unitOrDefault(unitId(id)).attackRange >= 120.0f, std::string(id) + " does not fight hand to hand");
        }
    }

    // One clock moves every picture, so a flock beat its wings like one bird.
    void testWingsBeatOutOfStep() {
        namespace render = rts::core::render;
        Field field;
        std::vector<UnitPtr> flock;
        for (int i = 0; i < 4; ++i) flock.push_back(field.add("pegasus", 1000.0f + 80.0f * static_cast<float>(i), 1000.0f));
        const auto soldier = field.add("warrior", 1000, 1200);
        field.sim.tick();
        const auto lock = field.sim.world().acquireReadLock();
        // How many frames ahead of the clock a unit is drawn.
        const auto ahead = [](const UnitPtr& unit) {
            rts::core::viewmodel::UnitViewModel view(unit);
            view.update({ .tick = 1, .tickAlpha = 1.0f });
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            for (const auto& item : queue.commands()) {
                if (const auto* sprite = std::get_if<render::DrawSprite>(&item.data)) {
                    return sprite->clockOffset * sprite->framesPerSecond;
                }
            }
            return -1.0f;
        };
        for (std::size_t i = 1; i < flock.size(); ++i) {
            const float apart = std::abs(ahead(flock[i]) - ahead(flock[i - 1]));
            expect(apart >= 1.0f && apart <= 7.0f, "neighbours are " + std::to_string(apart) + " of 8 frames apart");
        }
        expect(ahead(soldier) == 0.0f, "soldiers march in step");
    }

    // The panel says so before a player finds out in a fight.
    void testPanelTellsWhoCannotHitFlyers() {
        namespace render = rts::core::render;
        for (const auto* id : { "warrior", "archer", "fae_lantern", "fae_pollen" }) {
            const bool armed = !std::string(id).starts_with("fae_");
            command::LogicCommandBus logicBus;
            command::LogicCommandRouter logicRouter;
            rts::core::world::GameWorld world;
            rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, matchConfig());
            command::UICommandRouter uiRouter;
            render::RenderQueue renderQueue;
            rts::core::manager::CameraManager camera;
            camera.setViewportSize({ 1280.0f, 720.0f });
            rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
            const auto unit = std::make_shared<Unit>(unitId(id));
            {
                const auto lock = world.acquireWriteLock();
                unit->setPosition({ 1000.0f, 1000.0f });
                unit->setTeamId(TeamId::Player);
                world.addElement(unit);
            }
            logicRouter.dispatch(command::SelectEntityCommand(unit->entityId().index, unit->entityId().generation));
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            bool shown = false;
            for (const auto& item : renderQueue.commands()) {
                const auto* panel = std::get_if<render::UpdateHudSelection>(&item.data);
                shown = shown || (panel && panel->hasCombatStats && panel->armed == armed &&
                                   panel->attackRange > 0.0f && panel->groundOnly == (std::string(id) == "warrior"));
            }
            expect(shown, "the panel knows whether the " + std::string(id) + " has a weapon and reaches flyers");
        }
    }
}

int main() {
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string(rts::core::data::DataRoot));
    rts::test::loadOldRaces();
    g_dir = std::filesystem::temp_directory_path() / "rts_air";
    std::filesystem::create_directories(g_dir);
    // Two town halls far from the middle, where the tests place their units.
    const std::string halls = R"({ "width": 80, "height": 80, "tileSize": 32, "resources": [],
        "startResources": { "player": { "gold": 1000, "mana": 1000 }, "enemy": { "gold": 0, "mana": 0 } },
        "buildings": [ { "type": "town_hall", "team": "player", "x": 200, "y": 2300 },
                       { "type": "town_hall", "team": "enemy", "x": 2300, "y": 200 } ])";
    std::ofstream(g_dir / "empty.json") << halls << R"(, "units": [] })";
    std::string river, island;
    for (int i = 0; i < 80; ++i) river += (i ? ", " : "") + ("[ 41, " + std::to_string(i) + " ]");
    // Everything around the middle, so that the ring in which units look for a place is full.
    for (const int middle : { 25, 55 }) {
        for (int y = 20; y < 43; ++y) {
            for (int x = middle - 11; x < middle + 12; ++x) {
                if (std::max(std::abs(x - middle), std::abs(y - 31)) > 1) {
                    island += (island.empty() ? "" : ", ") + ("[ " + std::to_string(x) + ", " + std::to_string(y) + " ]");
                }
            }
        }
    }
    std::ofstream(g_dir / "river.json") << halls << R"(, "units": [], "blockedTiles": [ )" << river << " ] }";
    const std::string islands = halls.substr(0, halls.rfind(']')) + R"(,
        { "type": "aviary", "team": "player", "x": 816, "y": 1008 },
        { "type": "workshop", "team": "player", "x": 1776, "y": 1008 } ])";
    std::ofstream(g_dir / "island.json") << islands << R"(, "units": [], "blockedTiles": [ )" << island << " ] }";
    std::ofstream(g_dir / "armies.json") << halls << R"(, "units": [
        { "type": "pegasus", "team": "player", "x": 900, "y": 960 },
        { "type": "pegasus", "team": "player", "x": 900, "y": 1040 },
        { "type": "archer", "team": "player", "x": 820, "y": 1000 },
        { "type": "orc_vulture", "team": "enemy", "x": 1400, "y": 960 },
        { "type": "orc_slinger", "team": "enemy", "x": 1400, "y": 1040 } ] })";
    std::ofstream(g_dir / "computer.json") << R"({ "width": 80, "height": 80, "tileSize": 32, "resources": [], "units": [],
        "startResources": { "player": { "gold": 0, "mana": 0 }, "enemy": { "gold": 420, "mana": 420 } },
        "buildings": [ { "type": "town_hall", "team": "player", "x": 200, "y": 200 },
                       { "type": "town_hall", "team": "enemy", "x": 2300, "y": 2300 },
                       { "type": "barracks", "team": "enemy", "x": 1900, "y": 2300 },
                       { "type": "archery", "team": "enemy", "x": 2300, "y": 1900 },
                       { "type": "house", "team": "enemy", "x": 1900, "y": 1900 } ] })";

    testFliesStraightOverEverything();
    testStaysOnTheMap();
    testHoverApart();
    testBothLayersReachTheSameGoal();
    testWhoReachesAFlyer();
    testSwordsLeaveFlyersAlone();
    testOrderToAttackAFlyer();
    testBlastsStayInTheirLayer();
    testClicksGoToThePicture();
    testTakesNoGround();
    testComesOutAboveTheBuilding();
    testSavedInTheMiddle();
    testLayerOfAShotIsHashed();
    testReplayed();
    testComputerAnswersFlyers();
    testComputerDefendsWithWhoCanHelp();
    testDrawnInTheAir();
    testKnightThrowsItsSpear();
    testWingsBeatOutOfStep();
    testPanelTellsWhoCannotHitFlyers();

    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    if (g_failures == 0) {
        std::cout << "[rts_air] all checks passed\n";
        return 0;
    }
    std::cerr << "[rts_air] " << g_failures << " check(s) failed\n";
    return 1;
}
