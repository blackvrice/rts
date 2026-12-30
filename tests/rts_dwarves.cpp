// tests/rts_dwarves.cpp
//
// The dwarves (docs/19 chapter 3.4, ADR-0027): machines that change their equipment and that somebody
// has to repair, what units do once they stand still, fire, and bombs that give a warning.

#include <array>
#include <map>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "core/model/Flight.hpp"
#include "core/model/Projectile.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/ConversionSystem.hpp"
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
            std::cerr << "[rts_dwarves] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    const rts::core::data::UnitStaticData& kind(const char* id) { return registry().unitOrDefault(unitId(id)); }

    rts::core::app::MatchConfig match() {
        // A wall across the lower part of the map, for those that shall not reach through it.
        json wall = json::array();
        for (int y = 90; y < 110; ++y) wall.push_back(json::array({ 100, y }));
        const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 1000 }, { "mana", 1000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "type", "archery" }, { "team", "player" }, { "x", 800 }, { "y", 320 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() }, { "blockedTiles", wall } };
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "dwarves.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        config.races[TeamId::Player] = rts::core::type::TypeId::intern("dwarf");
        return config;
    }

    // The player's hall and foundry, with every building that something asks for, and whatever a test puts there.
    struct Scene {
        explicit Scene(const bool allBuildings = true) : sim(match()) {
            if (!allBuildings) return;
            float x = 200.0f;
            for (const char* id : { "dwarf_gate_guard", "dwarf_rune_forge", "dwarf_boiler_house", "dwarf_engineering_lab" }) {
                building(id, { x, 2200.0f }, TeamId::Player);
                x += 200.0f;
            }
        }

        std::shared_ptr<Unit> unit(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Unit>(unitId(id));
            made->setPosition(at);
            made->setTeamId(team);
            sim.world().addElement(made);
            return made;
        }
        std::shared_ptr<Building> building(const char* id, const Vector2D& at, const int team) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Building>(buildingId(id), at, team);
            sim.world().addElement(made);
            return made;
        }
        // One that stands there and takes what comes: it can neither walk nor win.
        std::shared_ptr<Unit> victim(const char* id, const Vector2D& at) {
            auto made = unit(id, at, TeamId::Enemy);
            change([&] { made->holdPosition(); });
            return made;
        }
        void change(const std::function<void()>& what) {
            const auto lock = sim.world().acquireWriteLock();
            what();
        }
        bool within(const float seconds, const std::function<bool()>& what) {
            return sim.tickUntil(what, SimHarness::secondsToTicks(seconds));
        }
        void wait(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }

        SimHarness sim;
    };

    using Reason = rts::core::world::RefusalReason;
    namespace queries = rts::core::manager::queries;

    std::shared_ptr<Building> foundryOf(Scene& scene) { return scene.sim.buildings(TeamId::Player, buildingId("dwarf_foundry")).front(); }
    int gold(Scene& scene) { return scene.sim.economy(TeamId::Player).gold; }
    int mana(Scene& scene) { return scene.sim.economy(TeamId::Player).mana; }

    void train(Scene& scene, const Building& at, const char* id) {
        scene.sim.select(at.entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId(id)));
    }
    Reason refusal(Scene& scene, const Building& at, const char* id) {
        const auto lock = scene.sim.world().acquireReadLock();
        return queries::trainRefusal(scene.sim.world(), at, unitId(id)).reason;
    }
    void rightClick(Scene& scene, const Unit& unit, const Vector2D& at) {
        scene.sim.select(unit.entityId());
        scene.sim.send(command::AttackCommand(at, false));
    }

    // docs/19: other equipment on the same machine, which stays the machine it is.
    void testRefit() {
        Scene scene;
        const auto bay = scene.building("dwarf_refit_bay", { 1000.0f, 1000.0f }, TeamId::Player);
        const auto machine = scene.unit("dwarf_chassis", { 1120.0f, 1000.0f });
        scene.change([&] { machine->setHp(100.0f); });
        scene.sim.tick();
        const int food = scene.sim.economy(TeamId::Player).foodUsed;
        train(scene, *bay, "dwarf_flamer");
        expect(gold(scene) == 960 && mana(scene) == 965, "a flame thrower costs 40 gold and 35 mana");
        expect(scene.within(12.0f, [&] { return machine->typeId() == unitId("dwarf_flamer"); }), "8 seconds later the chassis has it");
        expect(machine->getHp() == 100.0f, "with the HP it had");
        expect(scene.sim.economy(TeamId::Player).foodUsed == food, "and takes no more food");

        expect(refusal(scene, *bay, "dwarf_flamer") == Reason::NothingToRefit, "it does not get what it has");
        train(scene, *bay, "dwarf_flak");
        expect(gold(scene) == 925 && mana(scene) == 920, "the next equipment costs its whole price again");
        expect(!scene.within(7.5f, [&] { return machine->typeId() != unitId("dwarf_flamer"); }) &&
               scene.within(4.0f, [&] { return machine->typeId() == unitId("dwarf_flak"); }), "and its whole time");

        // A chassis comes before a machine that would lose its equipment.
        const auto bare = scene.unit("dwarf_chassis", { 1000.0f, 1300.0f });
        train(scene, *bay, "dwarf_howitzer");
        expect(bare->isConverting() && !machine->isConverting(), "the bare chassis goes first");
        scene.change([&] { rts::core::manager::ConversionSystem::cancel(scene.sim.world(), *bare); });
        expect(gold(scene) == 925 && mana(scene) == 920 && bare->typeId() == unitId("dwarf_chassis"), "called off, the price comes back");
    }

    // A base as the computer builds it. The machine stands against a wall when it is done, and
    // every cell around it is in the clearance of some building. It used to stay there for good.
    void testComesOutOfACrowdedBase() {
        Scene scene;
        const auto bay = scene.building("dwarf_refit_bay", { 1000.0f, 1000.0f }, TeamId::Player);
        const std::pair<const char*, Vector2D> around[] {
            { "dwarf_mountain_gate", { 992.0f, 1072.0f } }, { "dwarf_engineering_lab", { 1040.0f, 992.0f } },
            { "dwarf_rune_forge", { 1072.0f, 992.0f } }, { "dwarf_miner_lodge", { 1072.0f, 1024.0f } },
            { "dwarf_miner_lodge", { 1072.0f, 1056.0f } }, { "dwarf_gate_guard", { 1064.0f, 1096.0f } },
            { "dwarf_boiler_house", { 920.0f, 1016.0f } }, { "dwarf_airship_dock", { 920.0f, 1112.0f } },
        };
        for (const auto& [id, at] : around) scene.building(id, at, TeamId::Player);
        const auto machine = scene.unit("dwarf_chassis", { 1300.0f, 1000.0f });
        train(scene, *bay, "dwarf_flamer");
        expect(scene.within(20.0f, [&] { return machine->typeId() == unitId("dwarf_flamer"); }), "it gets to the bay");
        scene.sim.select(machine->entityId());
        scene.sim.send(command::MoveCommand({ 1400.0f, 1000.0f }));
        expect(scene.within(15.0f, [&] { return machine->getPosition().x > 1350.0f; }), "and comes out again, not at " +
               std::to_string(machine->getPosition().x));
    }

    // One order repairs both, and whoever is mended in a building goes there while builders fix it.
    void testRepairsBuildingsAndMachines() {
        Scene scene;
        const auto foundry = scene.building("dwarf_foundry", { 1000.0f, 1000.0f }, TeamId::Player);
        const auto machine = scene.unit("dwarf_chassis", { 1300.0f, 1000.0f });
        const auto golem = scene.unit("dwarf_rune_golem", { 1000.0f, 1200.0f });
        const auto miner = scene.unit("dwarf_miner", { 1160.0f, 1000.0f });
        scene.change([&] { foundry->setHp(300.0f); machine->setHp(80.0f); golem->setHp(100.0f); });
        scene.sim.select(miner->entityId());
        scene.sim.send(command::RepairCommand(foundry->getPosition()));
        scene.sim.send(command::RepairCommand(machine->getPosition(), true));
        expect(scene.within(5.0f, [&] { return foundry->getHp() > 300.0f; }), "a miner repairs a building");
        expect(machine->getHp() == 80.0f, "and the machine waits for its turn");
        scene.change([&] { foundry->setHp(foundry->getMaxHp() - 1.0f); });
        expect(scene.within(8.0f, [&] { return machine->getHp() > 80.0f; }), "then it repairs the machine");

        scene.change([&] { foundry->setHp(300.0f); });
        const auto at = golem->getPosition();
        scene.sim.send(command::SelectCommand(at, at, true));
        scene.sim.send(command::AttackCommand(foundry->getPosition()));
        expect(scene.within(10.0f, [&] { return foundry->getHp() > 300.0f && golem->getHp() > 100.0f; }),
               "a right click has the building repaired and the golem mended there");
    }

    // Several bays share the orders as barracks do, though a refit is in no queue of theirs.
    void testBaysShareTheOrders() {
        Scene scene;
        const auto first = scene.building("dwarf_refit_bay", { 1000.0f, 1000.0f }, TeamId::Player);
        const auto second = scene.building("dwarf_refit_bay", { 1400.0f, 1000.0f }, TeamId::Player);
        for (int i = 0; i < 4; ++i) scene.unit("dwarf_chassis", { 1000.0f + 100.0f * static_cast<float>(i), 1300.0f });
        scene.sim.select(first->entityId());
        scene.sim.send(command::SelectCommand(second->getPosition(), second->getPosition(), true));
        const auto loads = [&] {
            const auto lock = scene.sim.world().acquireReadLock();
            return std::to_string(queries::conversionsAt(scene.sim.world(), *first).size()) + " " +
                   std::to_string(queries::conversionsAt(scene.sim.world(), *second).size()) + "; ";
        };
        std::string steps;
        for (int i = 0; i < 4; ++i) {
            scene.sim.send(command::TrainUnitCommand(-1, unitId("dwarf_flamer")));
            steps += loads();
        }
        expect(steps == "1 0; 1 1; 2 1; 2 2; ", "each order goes to the bay with the least to do: " + steps);
        steps.clear();
        for (int i = 0; i < 4; ++i) {
            scene.sim.send(command::CancelProductionCommand(-1));
            steps += loads();
        }
        expect(steps == "2 1; 1 1; 1 0; 0 0; ", "cancelling goes the same way back: " + steps);
        expect(gold(scene) == 1000 && mana(scene) == 1000, "and the price comes back");
    }

    // docs/19 line 512: the bay falls in the middle of it.
    void testRefitBayFalls() {
        Scene scene;
        const auto bay = scene.building("dwarf_refit_bay", { 1000.0f, 1000.0f }, TeamId::Player);
        const auto machine = scene.unit("dwarf_chassis", { 1120.0f, 1000.0f });
        scene.change([&] { machine->setHp(90.0f); });
        train(scene, *bay, "dwarf_flamer");
        scene.wait(4.0f);
        expect(machine->isConverting() && machine->conversion()->training, "it is worked on");
        scene.change([&] { bay->takeDamage(100000.0f, nullptr); });
        scene.wait(0.2f);
        expect(machine->typeId() == unitId("dwarf_chassis") && !machine->isConverting() && machine->getHp() == 90.0f, "it stays a chassis");
        expect(gold(scene) == 1000 && mana(scene) == 1000, "and the price comes back");
    }

    // docs/20 stage 5: never both at once.
    void testNoRepairWhileRefitting() {
        Scene scene;
        const auto bay = scene.building("dwarf_refit_bay", { 1000.0f, 1000.0f }, TeamId::Player);
        const auto machine = scene.unit("dwarf_chassis", { 1120.0f, 1000.0f });
        const auto fitter = scene.unit("dwarf_fitter", { 1180.0f, 1000.0f });
        scene.change([&] { machine->setHp(80.0f); });
        expect(scene.within(3.0f, [&] { return machine->getHp() > 80.0f; }), "a fitter repairs it by itself");
        train(scene, *bay, "dwarf_flamer");
        scene.wait(0.2f);
        const float hp = machine->getHp();
        expect(machine->isConverting(), "a machine under repair can go to the bay");
        scene.wait(5.0f);
        expect(machine->isConverting() && machine->getHp() == hp && !fitter->isHealing(), "but nobody repairs it there");
        expect(scene.within(12.0f, [&] { return machine->typeId() == unitId("dwarf_flamer") && machine->getHp() > hp; }), "only afterwards");
    }

    void testRepair() {
        {
            Scene scene;  // 8 HP a second, 1 gold for 5 HP and 1 mana for 10
            const auto machine = scene.unit("dwarf_chassis", { 1000.0f, 1000.0f });
            scene.unit("dwarf_fitter", { 1060.0f, 1000.0f });
            scene.change([&] { machine->setHp(100.0f); });
            expect(scene.within(12.0f, [&] { return machine->getHp() == machine->getMaxHp(); }), "68 HP in 9 swings");
            expect(gold(scene) == 1000 - 13 && mana(scene) == 1000 - 6, "for 13 gold and 6 mana, not " +
                   std::to_string(1000 - gold(scene)) + " and " + std::to_string(1000 - mana(scene)));
        }
        {
            Scene scene;  // a miner does it when told to, and stops there
            const auto machine = scene.unit("dwarf_chassis", { 1000.0f, 1000.0f });
            const auto miner = scene.unit("dwarf_miner", { 1100.0f, 1000.0f });
            scene.change([&] { machine->setHp(150.0f); });
            scene.wait(3.0f);
            expect(machine->getHp() == 150.0f, "miners do not do it by themselves");
            rightClick(scene, *miner, machine->getPosition());
            expect(miner->isHealing(), "a right click sends it");
            expect(scene.within(8.0f, [&] { return machine->getHp() == machine->getMaxHp(); }), "and it repairs");
            scene.wait(1.5f);
            expect(miner->isWaitingForOrders(), "then it waits");
        }
        {
            Scene scene;  // two at most
            const auto machine = scene.unit("dwarf_chassis", { 1000.0f, 1000.0f });
            for (const float y : { 940.0f, 980.0f, 1020.0f, 1060.0f }) scene.unit("dwarf_fitter", { 1060.0f, y });
            scene.change([&] { machine->setHp(20.0f); });
            scene.wait(5.0f);
            expect(machine->getHp() >= 20.0f + 48.0f && machine->getHp() <= 20.0f + 80.0f, "four fitters repair no faster than two");
        }
        {
            Scene scene;  // machines only, and no machine is healed like flesh
            const auto fitter = scene.unit("dwarf_fitter", { 1000.0f, 1000.0f });
            const auto miner = scene.unit("dwarf_miner", { 1050.0f, 1000.0f });
            const auto golem = scene.unit("dwarf_rune_golem", { 1000.0f, 1060.0f });
            const auto machine = scene.unit("dwarf_chassis", { 1060.0f, 1060.0f });
            const auto medic = scene.unit("human_medic", { 1000.0f, 940.0f });
            scene.change([&] { for (const auto& one : { miner, golem, machine }) one->setHp(20.0f); });
            expect(!fitter->canHealTarget(miner.get()) && !fitter->canHealTarget(golem.get()) && fitter->canHealTarget(machine.get()),
                   "a fitter works on machines, not on dwarves or golems");
            expect(medic->canHealTarget(miner.get()) && !medic->canHealTarget(golem.get()) && !medic->canHealTarget(machine.get()),
                   "a healer heals neither machines nor golems");
        }
        {
            Scene scene;  // no gold, no repair
            const auto machine = scene.unit("dwarf_chassis", { 1000.0f, 1000.0f });
            scene.unit("dwarf_fitter", { 1060.0f, 1000.0f });
            scene.change([&] {
                machine->setHp(100.0f);
                auto have = scene.sim.world().playerResources(TeamId::Player);
                have.gold = 0;
                scene.sim.world().setPlayerResources(TeamId::Player, have);
            });
            scene.wait(6.0f);
            expect(machine->getHp() < 105.0f, "without gold nothing is repaired");
        }
    }

    // Flying machines only beside a dock, and only by fitters.
    void testRepairAtTheDock() {
        Scene scene;
        const auto hawk = scene.unit("dwarf_clockhawk", { 1000.0f, 1000.0f });
        const auto fitter = scene.unit("dwarf_fitter", { 1050.0f, 1000.0f });
        const auto miner = scene.unit("dwarf_miner", { 1000.0f, 1060.0f });
        scene.change([&] { hawk->setHp(30.0f); });
        scene.wait(3.0f);
        expect(hawk->getHp() == 30.0f, "not in the open");
        scene.sim.select(fitter->entityId());
        scene.sim.send(command::RepairCommand({ hawk->getPosition().x, hawk->getPosition().y - rts::core::model::kFlyingAltitude }));
        scene.sim.tick();
        const auto& refusals = rts::core::world::refusalEvents(scene.sim.world());
        expect(!refusals.empty() && refusals.back().refusal.reason == Reason::NeedsDock,
               "and the player hears why");
        const auto dock = scene.building("dwarf_airship_dock", { 1140.0f, 1000.0f }, TeamId::Player);
        scene.wait(0.2f);
        expect(!miner->canHealTarget(hawk.get()), "miners cannot do it there either");
        expect(scene.within(8.0f, [&] { return hawk->getHp() == hawk->getMaxHp(); }), "a fitter can, at the dock");
        scene.change([&] { hawk->setHp(30.0f); dock->takeDamage(100000.0f, nullptr); });
        scene.wait(3.0f);
        expect(hawk->getHp() <= 38.0f, "and no longer once it has fallen");
    }

    void testGolemAtTheFoundry() {
        Scene scene;
        const auto foundry = foundryOf(scene);
        const auto golem = scene.unit("dwarf_rune_golem", { 940.0f, 320.0f });
        scene.change([&] { golem->setHp(200.0f); });
        rightClick(scene, *golem, foundry->getPosition());
        expect(golem->isRestoring(), "a right click sends it into the foundry");
        scene.wait(1.5f);
        train(scene, *foundry, "dwarf_chassis");
        expect(scene.within(12.0f, [&] { return golem->getHp() == golem->getMaxHp(); }), "65 HP at 10 a second");
        scene.wait(0.2f);
        expect(!golem->isConverting() && golem->typeId() == unitId("dwarf_rune_golem"), "it comes out as it was");
        expect(gold(scene) == 1000 - 100 - 13, "for 13 gold");
        expect(scene.sim.units(TeamId::Player, unitId("dwarf_chassis")).empty() && foundry->trainProgress() < 0.1f,
               "and the chassis had to wait for its place");
        rightClick(scene, *golem, foundry->getPosition());
        expect(!golem->isConverting(), "one that is well only walks there");
    }

    void testLodgeSendsMiners() {
        Scene scene;
        const auto lodge = scene.building("dwarf_miner_lodge", { 1000.0f, 1000.0f }, TeamId::Player);
        const auto machine = scene.unit("dwarf_chassis", { 1150.0f, 1000.0f });
        const auto miner = scene.unit("dwarf_miner", { 1000.0f, 1120.0f });
        scene.change([&] { machine->setHp(100.0f); });
        scene.wait(3.0f);
        expect(machine->getHp() == 100.0f && !lodge->isAutoRepairing(), "at first the lodge sends nobody");
        scene.sim.select(lodge->entityId());
        scene.sim.send(command::AutoRepairCommand(true));
        expect(scene.within(20.0f, [&] { return machine->getHp() == machine->getMaxHp(); }), "turned on, it sends the miner");
        scene.sim.send(command::AutoRepairCommand(false));
        scene.wait(2.0f);
        scene.change([&] { machine->setHp(100.0f); });
        scene.wait(3.0f);
        expect(machine->getHp() == 100.0f && miner->isWaitingForOrders(), "and off again it does not");
    }

    // 2.5 seconds to set itself up, and it cannot break that off.
    void testHowitzer() {
        Scene scene;
        const auto gun = scene.unit("dwarf_howitzer", { 1000.0f, 1000.0f });
        scene.change([&] { gun->moveTo({ 1010.0f, 1000.0f }); });
        scene.wait(0.5f);
        const auto wall = scene.building("human_quarters", { 1300.0f, 1000.0f }, TeamId::Enemy);
        const auto bay = scene.building("dwarf_refit_bay", { 1000.0f, 1400.0f }, TeamId::Player);
        expect(scene.within(2.0f, [&] { return gun->isSettling(); }), "it sets itself up");
        const auto at = gun->getPosition();
        scene.sim.select(gun->entityId());
        scene.sim.send(command::MoveCommand({ 700.0f, 1000.0f }));
        expect(refusal(scene, *bay, "dwarf_flamer") == Reason::NothingToRefit, "and gets no other equipment meanwhile");
        scene.wait(1.0f);
        expect(gun->getPosition().distanceTo(at) < 1.0f, "an order to go has to wait");
        expect(scene.within(5.0f, [&] { return gun->getPosition().distanceTo(at) > 20.0f; }), "then it goes");
        expect(wall->getHp() == wall->getMaxHp(), "without a shot");

        const auto near = scene.victim("human_recruit", { gun->getPosition().x + 100.0f, gun->getPosition().y });
        expect(!gun->canAttackTarget(near.get()), "it does not reach what stands at its feet");
    }

    void testBulwarkStandsFirm() {
        Scene scene;
        const auto bulwark = scene.unit("dwarf_bulwark", { 1000.0f, 1000.0f });
        const auto stun = [&] {
            scene.change([&] {
                bulwark->takeHit(1.0f, rts::core::data::WeaponType::Normal, bulwark->getPosition(), TeamId::Enemy,
                                 { .kind = unitId("monster_boar"), .special = true }, nullptr);
            });
        };
        stun();
        expect(bulwark->isStunned(), "at first it is stunned like any other");
        scene.wait(3.0f);
        stun();
        expect(!bulwark->isStunned() && bulwark->isSteady(), "after two seconds nothing stuns it");
        const auto at = bulwark->getPosition();
        for (int i = 0; i < 6; ++i) scene.unit("dwarf_bulwark", { 990.0f, 994.0f + 2.0f * static_cast<float>(i) });
        scene.wait(1.0f);
        expect(bulwark->getPosition().distanceTo(at) < 1.0f, "or pushes it aside");
    }

    void testSurveyorSeesFar() {
        Scene scene;
        const auto surveyor = scene.unit("dwarf_surveyor", { 1000.0f, 1000.0f });
        expect(surveyor->getSightRange() == 9.0f, "it sees as far as others");
        scene.wait(2.1f);
        expect(surveyor->getSightRange() == 13.0f, "and farther after two seconds");
        scene.change([&] { surveyor->moveTo({ 1400.0f, 1000.0f }); });
        scene.wait(0.3f);
        expect(surveyor->getSightRange() == 9.0f, "until it walks");
    }

    void testFire() {
        Scene scene;
        const auto flamer = scene.unit("dwarf_flamer", { 1000.0f, 1000.0f });
        const auto first = scene.victim("human_shield", { 1120.0f, 1000.0f });
        const auto behind = scene.victim("human_glider", { 1125.0f, 1020.0f });
        const auto beside = scene.victim("human_shield", { 1165.0f, 1030.0f });
        const auto away = scene.victim("human_shield", { 1165.0f, 1130.0f });
        scene.change([&] { flamer->attack(first.get()); });
        expect(scene.within(3.0f, [&] { return first->isBurning() && beside->isBurning(); }), "it sets fire to all in the strip");
        expect(!away->isBurning() && !behind->isBurning(), "but not to others, nor to flyers");
        scene.change([&] { flamer->takeDamage(100000.0f, nullptr); });
        scene.wait(0.5f);
        const float hp = first->getHp();
        scene.wait(3.0f);
        expect(!first->isBurning() && hp - first->getHp() >= 6.0f && hp - first->getHp() <= 9.0f, "3 HP a second, for 3 seconds");

        // A troll closes its wounds, but not while it burns.
        const auto troll = scene.unit("monster_troll", { 1500.0f, 1500.0f }, TeamId::Enemy);
        scene.change([&] { troll->setHp(100.0f); troll->burn({ .perSecond = 0.001f, .seconds = 9.0f }); });
        scene.wait(8.0f);
        expect(troll->getHp() <= 100.0f, "a burning troll does not recover");
        scene.wait(8.0f);
        expect(troll->getHp() > 100.0f, "afterwards it does");
        scene.change([&] { flamer->burn({}); troll->burn({ .perSecond = 100000.0f, .seconds = 3.0f }); });
        scene.wait(1.5f);
        expect(troll->getAction() == ActionType::Dead, "fire kills");
    }

    void testStarChaser() {
        Scene scene;
        const auto flak = scene.unit("dwarf_flak", { 1000.0f, 1000.0f });
        const auto hawk = scene.victim("human_glider", { 1200.0f, 1000.0f });
        const auto other = scene.victim("human_glider", { 1230.0f, 1000.0f });
        const auto below = scene.victim("human_shield", { 1200.0f, 1010.0f });
        expect(!flak->canAttackTarget(below.get()) && flak->canAttackTarget(hawk.get()), "it reaches only flyers");
        expect(scene.within(3.0f, [&] { return hawk->getHp() < hawk->getMaxHp() && other->getHp() < other->getMaxHp(); }), "its splinters hit both");
        expect(below->getHp() == below->getMaxHp(), "and nobody below");
    }

    // The bomb lies there for a second, so whoever sees it can leave.
    void testBomb() {
        Scene scene;
        const auto ship = scene.unit("dwarf_zeppelin", { 1000.0f, 1000.0f });
        const auto stays = scene.victim("human_shield", { 1100.0f, 1000.0f });
        const auto leaves = scene.unit("human_courier", { 1130.0f, 1000.0f }, TeamId::Enemy);
        scene.change([&] { leaves->holdPosition(); ship->attack(stays.get()); });
        const auto bombs = [&]() -> bool { return !scene.sim.world().projectiles().empty() && !scene.sim.world().projectiles().front()->expired(); };
        expect(scene.within(4.0f, bombs), "it drops one");
        scene.change([&] { leaves->moveTo({ 1600.0f, 1000.0f }); });
        scene.wait(0.8f);
        expect(stays->getHp() == stays->getMaxHp(), "nothing happens for most of a second");
        scene.wait(0.4f);
        expect(stays->getHp() < stays->getMaxHp(), "then it goes off");
        expect(leaves->getHp() == leaves->getMaxHp(), "and does nothing to who has left");
    }

    // The most different things at once, and saved in the middle of each of them.
    // How a shield takes a shot and whom it goes on to depend on where it came from (docs/03, H3).
    void testShotsAreHashedWithTheirOrigin() {
        const auto hashWithShotFrom = [](const Vector2D& origin) {
            Scene scene(false);
            const auto target = scene.unit("dwarf_chassis", { 1000.0f, 1000.0f }, TeamId::Enemy);
            scene.change([&] {
                scene.sim.world().restoreProjectile({ 900.0f, 1000.0f }, target.get(), target->getPosition(), target->movementDomain(),
                    0.0f, 10.0f, TeamId::Player, {}, 400.0f, rts::core::data::WeaponType::Normal, {}, {}, origin);
            });
            const auto lock = scene.sim.world().acquireReadLock();
            return scene.sim.world().worldHash();
        };
        const auto fromTheWest = hashWithShotFrom({ 700.0f, 1000.0f });
        expect(fromTheWest == hashWithShotFrom({ 700.0f, 1000.0f }), "the same shot has the same hash");
        expect(fromTheWest != hashWithShotFrom({ 900.0f, 700.0f }), "a shot from elsewhere has another");
    }

    void testSavesGoOnTheSame() {
        const auto play = [](const int savedAt) {
            Scene scene;
            const auto bay = scene.building("dwarf_refit_bay", { 700.0f, 1000.0f }, TeamId::Player);
            const auto lodge = scene.building("dwarf_miner_lodge", { 900.0f, 800.0f }, TeamId::Player);
            scene.building("dwarf_airship_dock", { 700.0f, 1300.0f }, TeamId::Player);
            const char* folk[] = { "miner", "surveyor", "bulwark", "musketeer", "fitter", "chassis", "rune_golem", "flamer", "flak", "howitzer", "clockhawk", "zeppelin", "miner", "chassis" };
            const char* guard[] = { "recruit", "javelineer", "shield", "pike", "arbalest", "knight", "mage", "skyguard", "glider", "trebuchet", "courier", "shield" };
            for (int i = 0; i < 14; ++i) {
                const auto unit = scene.unit((std::string("dwarf_") + folk[i]).c_str(), { 1000.0f, 900.0f + 45.0f * static_cast<float>(i) });
                scene.change([&] { unit->setHp(unit->getHp() * 0.7f); });
            }
            for (int i = 0; i < 12; ++i) scene.unit((std::string("human_") + guard[i]).c_str(), { 1600.0f, 900.0f + 60.0f * static_cast<float>(i) }, TeamId::Enemy);
            scene.sim.select(lodge->entityId());
            scene.sim.send(command::AutoRepairCommand(true));
            for (int tick = 0; tick < 700; ++tick) {
                if (tick == 5) {
                    scene.sim.select(scene.sim.buildings(TeamId::Player, buildingId("dwarf_refit_bay")).front()->entityId());
                    scene.sim.send(command::TrainUnitCommand(-1, unitId("dwarf_howitzer")));
                    const auto golem = scene.sim.units(TeamId::Player, unitId("dwarf_rune_golem")).front();
                    scene.sim.select(golem->entityId());
                    scene.sim.send(command::AttackCommand({ 800.0f, 320.0f }, false));
                }
                if (tick == 100) {
                    scene.sim.send(command::SelectArmyCommand());
                    scene.sim.send(command::AttackMoveCommand(-1, { 1600.0f, 1230.0f }));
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
        for (const int at : { 20, 50, 90, 130, 160, 190, 215, 230, 245, 260, 275, 300, 330, 400, 550 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_dwarves";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_dwarves] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testRefit();
    testComesOutOfACrowdedBase();
    testRepairsBuildingsAndMachines();
    testBaysShareTheOrders();
    testRefitBayFalls();
    testNoRepairWhileRefitting();
    testRepair();
    testRepairAtTheDock();
    testGolemAtTheFoundry();
    testLodgeSendsMiners();
    testHowitzer();
    testBulwarkStandsFirm();
    testSurveyorSeesFar();
    testFire();
    testStarChaser();
    testBomb();
    testShotsAreHashedWithTheirOrigin();
    testSavesGoOnTheSame();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_dwarves] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_dwarves] all checks passed\n";
    return 0;
}
