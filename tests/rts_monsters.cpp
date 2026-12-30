// tests/rts_monsters.cpp
//
// The monsters (docs/19 chapter 3.2, ADR-0025): soldiers of different kinds that go for the same
// enemy hit harder, two wolves come of one order, and what stays with a unit after a blow: poison,
// slowness and a stun.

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

    bool near(const float a, const float b) { return std::abs(a - b) < 0.01f; }
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_monsters] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    const rts::core::data::UnitStaticData& kind(const char* id) { return registry().unitOrDefault(unitId(id)); }

    rts::core::app::MatchConfig match() {
        const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 1000 }, { "mana", 1000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "type", "archery" }, { "team", "player" }, { "x", 800 }, { "y", 320 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() }, { "blockedTiles", json::array() } };
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "monsters.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        config.races[TeamId::Player] = rts::core::type::TypeId::intern("monster");
        return config;
    }

    // The player's den and beast lair, and whatever a test puts there.
    struct Scene {
        Scene() : sim(match()) {}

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

    // A blow of this kind of unit without anybody there, and the HP it takes. The victim has no armor.
    float blow(Unit& victim, const char* id, const int team = TeamId::Player, const bool special = false) {
        const float before = victim.getHp();
        victim.takeHit(10.0f, rts::core::data::WeaponType::Normal, victim.getPosition(), team,
                       { .kind = unitId(id), .special = special }, nullptr);
        return before - victim.getHp();
    }

    // docs/19 chapter 6: different kinds only, once, and then five seconds of rest.
    void testDifferentKindsHuntTogether() {
        Scene scene;
        const auto prey = scene.victim("human_pike", { 1000.0f, 1000.0f });
        const auto hit = [&](const char* id, const int team = TeamId::Player) {
            float lost = 0.0f;
            scene.change([&] { prey->setHp(prey->getMaxHp()); lost = blow(*prey, id, team); });
            return lost;
        };
        const auto fresh = [&] { scene.wait(6.0f); };
        expect(hit("monster_herder") == 10.0f && prey->isMarkedBy(TeamId::Player), "the first blow leaves a mark");
        expect(hit("monster_herder") == 10.0f, "the same kind makes nothing of it");
        expect(hit("monster_venom") == 18.0f && !prey->isMarkedBy(TeamId::Player), "another kind adds eight and uses it up");
        expect(hit("monster_herder") == 10.0f && hit("monster_boar") == 10.0f && hit("monster_troll") == 10.0f &&
               !prey->isMarkedBy(TeamId::Player), "after that nothing marks it");
        scene.wait(4.8f);
        expect(hit("monster_herder") == 10.0f && !prey->isMarkedBy(TeamId::Player), "for five seconds");
        scene.wait(0.3f);
        expect(hit("monster_herder") == 10.0f && prey->isMarkedBy(TeamId::Player) && hit("monster_boar") == 18.0f, "then it begins anew");
        fresh();
        expect(hit("monster_wolf") == 10.0f && hit("monster_boar") == 10.0f, "wolves and boars are both beasts");
        fresh();
        expect(hit("monster_wyvern") == 10.0f && hit("monster_basalt") == 10.0f, "wyverns and drakes both dragons");
        fresh();
        hit("monster_herder");
        scene.wait(3.1f);
        expect(hit("monster_venom") == 10.0f, "a mark lasts three seconds");
        fresh();
        hit("monster_herder");
        scene.wait(2.0f);
        hit("monster_herder");
        scene.wait(2.0f);
        expect(hit("monster_venom") == 18.0f, "the same kind keeps it up");
        fresh();
        hit("monster_herder");
        expect(hit("monster_venom", 3) == 10.0f && hit("monster_venom") == 18.0f && hit("monster_herder", 3) == 18.0f,
               "every player hunts for himself");
        fresh();
        expect(hit("monster_burrower") == 10.0f && !prey->isMarkedBy(TeamId::Player) && hit("human_recruit") == 10.0f &&
               !prey->isMarkedBy(TeamId::Player), "workers and other peoples leave none");

        const auto worker = scene.victim("human_citizen", { 1300.0f, 1000.0f });
        scene.change([&] {
            expect(blow(*worker, "monster_herder") == 10.0f && blow(*worker, "monster_venom") == 10.0f &&
                   !worker->isMarkedBy(TeamId::Player), "nobody hunts workers");
        });
    }

    // The same with soldiers: a direct shot counts, what a blast does to those beside it does not.
    void testBlastsMarkOnlyWhatTheyHit() {
        Scene scene;
        const auto prey = scene.victim("human_knight", { 1000.0f, 1000.0f });
        const auto beside = scene.victim("human_knight", { 1000.0f, 1060.0f });
        const auto wyvern = scene.unit("monster_wyvern", { 850.0f, 1000.0f });
        scene.change([&] { wyvern->attack(prey.get()); });
        expect(scene.within(4.0f, [&] { return prey->getHp() < prey->getMaxHp(); }), "the wyvern hits");
        expect(prey->isMarkedBy(TeamId::Player), "and marks it");
        expect(beside->getHp() < beside->getMaxHp() && !beside->isMarkedBy(TeamId::Player), "not the one it burns beside it");
        const float hp = prey->getHp();
        scene.change([&] {
            wyvern->holdPosition();
            wyvern->takeDamage(100000.0f, nullptr);
        });
        const auto herder = scene.unit("monster_herder", { 900.0f, 1000.0f });
        scene.change([&] { herder->attack(prey.get()); });
        expect(scene.within(2.5f, [&] { return prey->getHp() < hp; }) &&
               std::abs(hp - prey->getHp() - (kind("monster_herder").attackDamage + 8.0f - 1.0f)) < 0.01f,
               "the herder finishes the hunt though the wyvern is dead (" + std::to_string(hp - prey->getHp()) + ")");
    }

    void testTwoWolvesOfOneOrder() {
        Scene scene;
        std::shared_ptr<Building> lair;
        {
            const auto lock = scene.sim.world().acquireReadLock();
            lair = scene.sim.buildings(TeamId::Player, buildingId("monster_beast_lair")).front();
        }
        const auto wolves = [&] { return scene.sim.units(TeamId::Player, unitId("monster_wolf")); };
        scene.sim.tick();
        const auto& wolf = kind("monster_wolf");
        const auto purse = [&] { return scene.sim.economy(TeamId::Player); };
        scene.sim.select(lair->entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId("monster_wolf")));
        scene.sim.tick();
        expect(purse().gold == 1000 - wolf.goldCost && purse().mana == 1000 - wolf.manaCost && purse().foodUsed == 2,
               "one price, and food for two (" + std::to_string(purse().foodUsed) + ")");
        scene.sim.send(command::CancelProductionCommand(-1));
        scene.sim.tick();
        expect(purse().gold == 1000 && purse().mana == 1000 && purse().foodUsed == 0, "a cancelled order gives all of it back");
        scene.sim.send(command::TrainUnitCommand(-1, unitId("monster_wolf")));
        expect(scene.within(wolf.buildTimeSeconds + 1.0f, [&] { return !wolves().empty(); }), "they come out");
        expect(wolves().size() == 2, "both in the same tick");
        scene.wait(2.0f);
        expect(wolves().size() == 2 && purse().foodUsed == 2 && purse().army == 2 &&
               wolves()[0]->getPosition().distanceTo(wolves()[1]->getPosition()) > 20.0f, "each on its own feet");
    }

    void testPoison() {
        Scene scene;
        const auto prey = scene.victim("human_knight", { 1000.0f, 1000.0f });
        const auto machine = scene.victim("human_trebuchet", { 1300.0f, 1000.0f });
        scene.change([&] { blow(*prey, "monster_venom"); blow(*machine, "monster_venom"); });
        const float hp = prey->getHp(), iron = machine->getHp();
        scene.wait(2.5f);
        expect(hp - prey->getHp() == 6.0f, "three a second");
        scene.wait(3.0f);
        expect(hp - prey->getHp() == 12.0f && !prey->isPoisoned(), "for four seconds (" + std::to_string(hp - prey->getHp()) + ")");
        expect(machine->getHp() == iron, "machines have no blood");
        const float next = prey->getHp();
        for (int i = 0; i < 3; ++i) {
            scene.change([&] { blow(*prey, "monster_venom"); prey->setHp(next); });
            scene.wait(0.5f);
        }
        scene.wait(5.0f);
        // The one second that ended between the doses was healed with them.
        expect(next - prey->getHp() == 12.0f, "a new dose only lasts longer (" + std::to_string(next - prey->getHp()) + ")");
        scene.change([&] { prey->setHp(2.0f); });
        const auto spear = scene.unit("monster_venom", { 860.0f, 1000.0f });
        scene.change([&] { prey->setHp(prey->getMaxHp()); spear->attack(prey.get()); });
        expect(scene.within(4.0f, [&] { return prey->isPoisoned(); }), "a spear carries it");
        scene.change([&] { spear->takeDamage(100000.0f, nullptr); prey->setHp(2.0f); });
        expect(scene.within(1.5f, [&] { return prey->getAction() == ActionType::Dead; }), "and it kills");
    }

    // Pixels a unit walks in a second.
    float pace(Scene& scene, const std::shared_ptr<Unit>& walker) {
        const auto from = walker->getPosition();
        scene.wait(1.0f);
        return walker->getPosition().distanceTo(from);
    }

    void testSlowness() {
        Scene scene;
        const auto walker = scene.unit("monster_harpy", { 600.0f, 1500.0f });
        const auto foot = scene.unit("monster_boar", { 600.0f, 1700.0f });
        for (const auto& unit : { walker, foot }) {
            scene.sim.select(unit->entityId());
            scene.sim.send(command::MoveCommand({ 2100.0f, unit->getPosition().y }));
        }
        scene.wait(0.5f);
        const float free = pace(scene, walker);
        scene.change([&] { blow(*walker, "monster_netter", TeamId::Enemy, false); });
        expect(!walker->isSlowed(), "a net is not thrown with every shot");
        scene.change([&] { blow(*walker, "monster_netter", TeamId::Enemy, true); blow(*foot, "monster_netter", TeamId::Enemy, true); });
        const float caught = pace(scene, walker);
        expect(std::abs(caught / free - 0.65f) < 0.02f, "a net takes a third of the speed (" + std::to_string(caught / free) + ")");
        expect(!foot->isSlowed(), "only in the air");
        // The spider's web is weaker than the net, so the net goes on alone.
        scene.change([&] { blow(*walker, "monster_spider", TeamId::Enemy); });
        scene.wait(1.1f);
        expect(!walker->isSlowed(), "it lasts two seconds");
        scene.wait(6.0f);
        scene.change([&] { blow(*foot, "monster_spider", TeamId::Enemy); });
        expect(!foot->isSlowed(), "a spider's web needs a mark");
        scene.change([&] { blow(*foot, "monster_herder", TeamId::Enemy); });
        scene.wait(6.0f);
        scene.change([&] { blow(*foot, "monster_herder", TeamId::Enemy); blow(*foot, "monster_spider", TeamId::Enemy); });
        expect(foot->isSlowed(), "and holds what is marked, though this blow uses it up");

        // It throws the net at the first flyer it shoots, then not before seven seconds are over.
        Scene sky;
        const auto netter = sky.unit("monster_netter", { 1000.0f, 1000.0f });
        const auto flyer = sky.victim("human_skyguard", { 1150.0f, 1000.0f });
        sky.change([&] { netter->attack(flyer.get()); });
        std::vector<int> nets;
        int tick = 0;
        bool was = false;
        sky.within(12.0f, [&] {
            ++tick;
            netter->setHp(1000.0f);
            flyer->setHp(1000.0f);
            if (flyer->isSlowed() && !was) nets.push_back(tick);
            was = flyer->isSlowed();
            return nets.size() == 2;
        });
        expect(nets.size() == 2 && nets[1] - nets[0] >= 208 && nets[1] - nets[0] <= 245,
               "a net every seven seconds (" + std::to_string(nets.size() == 2 ? nets[1] - nets[0] : -1) + " ticks)");
    }

    void testTheBoarStuns() {
        Scene scene;
        const auto boar = scene.unit("monster_boar", { 700.0f, 1000.0f });
        const auto prey = scene.victim("human_knight", { 1100.0f, 1000.0f });
        scene.change([&] { boar->attack(prey.get()); });
        expect(scene.within(6.0f, [&] { return prey->isStunned(); }), "a boar that runs stuns");
        const float hp = boar->getHp();
        int ticks = 0;
        scene.within(3.0f, [&] { ++ticks; return !prey->isStunned(); });
        expect(ticks >= 17 && ticks <= 19 && boar->getHp() == hp, "for 0.6 seconds, in which it strikes no blow (" +
               std::to_string(ticks) + ")");
        scene.change([&] { blow(*prey, "monster_boar", TeamId::Player, true); });
        expect(!prey->isStunned(), "not again right after it");
        scene.wait(2.1f);
        scene.change([&] { blow(*prey, "monster_boar", TeamId::Player, true); });
        expect(prey->isStunned(), "after two seconds it works again");

        const auto machine = scene.victim("human_trebuchet", { 1100.0f, 1400.0f });
        scene.change([&] { blow(*machine, "monster_boar", TeamId::Player, true); });
        expect(!machine->isStunned(), "machines do not mind");
        scene.change([&] { machine->takeDamage(100000.0f, nullptr); });  // it would shoot at the walker

        // On the way somewhere it stops, and goes on.
        const auto walker = scene.unit("monster_herder", { 600.0f, 1700.0f });
        scene.sim.select(walker->entityId());
        scene.sim.send(command::MoveCommand({ 1200.0f, 1700.0f }));
        scene.wait(1.0f);
        scene.change([&] { blow(*walker, "monster_boar", TeamId::Enemy, true); });
        const auto at = walker->getPosition();
        scene.sim.tick(17);
        expect(walker->getPosition().distanceTo(at) < 0.01f, "a stunned walker stands");
        expect(scene.within(8.0f, [&] { return walker->getAction() == ActionType::Idle; }) &&
               std::abs(walker->getPosition().x - 1200.0f) < 20.0f, "and arrives later");
    }

    void testWolvesRunDownTheWounded() {
        Scene scene;
        const auto wolf = scene.unit("monster_wolf", { 700.0f, 1000.0f });
        const auto prey = scene.victim("human_knight", { 2000.0f, 1000.0f });
        scene.change([&] { wolf->attack(prey.get()); });
        scene.wait(0.5f);
        const float usual = pace(scene, wolf);
        scene.change([&] { prey->setHp(prey->getMaxHp() * 0.3f); });
        const float hungry = pace(scene, wolf);
        expect(std::abs(hungry / usual - 1.15f) < 0.02f, "15 % faster after a wounded one (" + std::to_string(hungry / usual) + ")");
    }

    void testTheDrakesHide() {
        using rts::core::data::WeaponType;
        Scene scene;
        const auto drake = scene.unit("monster_basalt", { 1000.0f, 1000.0f });
        scene.sim.select(drake->entityId());
        scene.sim.send(command::MoveCommand({ 1200.0f, 1000.0f }));
        scene.within(8.0f, [&] { return drake->getAction() == ActionType::Idle; });
        const auto takes = [&](const float dx, const WeaponType weapon) {
            return drake->shieldedDamage(100.0f, weapon, { drake->getPosition().x + dx, 1000.0f });
        };
        expect(takes(300.0f, WeaponType::Pierce) == 100.0f, "not at once");
        scene.wait(2.2f);
        expect(std::abs(takes(300.0f, WeaponType::Pierce) - 70.0f) < 0.01f, "alone it keeps 30 % off after two seconds");
        expect(takes(-300.0f, WeaponType::Pierce) == 100.0f && takes(300.0f, WeaponType::Magic) == 100.0f, "arrows, from the front");
    }

    void testWhoGetsWellAgain() {
        Scene scene;
        const auto troll = scene.unit("monster_troll", { 1000.0f, 1000.0f });
        scene.wait(3.0f);
        scene.change([&] { troll->takeDamage(101.0f, nullptr); });  // one is kept off by its hide
        const float hp = troll->getHp();
        scene.wait(5.9f);
        expect(troll->getHp() == hp, "a troll waits six seconds");
        scene.wait(3.2f);
        expect(troll->getHp() == hp + 18.0f, "then it gets six back every second (" + std::to_string(troll->getHp() - hp) + ")");
        scene.change([&] { troll->takeDamage(2.0f, nullptr); });
        const float again = troll->getHp();
        scene.wait(5.0f);
        expect(troll->getHp() == again, "until something hurts it");

        scene.building("monster_larder", { 1000.0f, 1500.0f }, TeamId::Player);
        scene.building("monster_larder", { 1100.0f, 1500.0f }, TeamId::Player);
        const auto wolf = scene.unit("monster_wolf", { 1000.0f, 1650.0f });
        const auto far = scene.unit("monster_wolf", { 1000.0f, 1850.0f });
        const auto orc = scene.unit("monster_herder", { 1080.0f, 1650.0f });
        scene.change([&] { for (const auto& unit : { wolf, far, orc }) unit->takeDamage(50.0f, nullptr); });
        const float hurt = wolf->getHp(), others = orc->getHp();
        scene.wait(7.2f);
        expect(wolf->getHp() == hurt + 16.0f, "beasts get eight every two seconds at a larder, two are no better (" +
               std::to_string(wolf->getHp() - hurt) + ")");
        // The others only heal by themselves: half a percent of their HP once six seconds are over.
        expect(near(far->getHp(), hurt + far->getMaxHp() * 0.005f) && near(orc->getHp(), others + orc->getMaxHp() * 0.005f),
               "only close to it, and only beasts");
    }

    void testOgresFindTheirRhythm() {
        Scene scene;
        const auto ogre = scene.unit("monster_ogre", { 1100.0f, 1000.0f });
        const auto wall = scene.building("human_capital", { 1300.0f, 1000.0f }, TeamId::Enemy);
        scene.change([&] { ogre->attack(wall.get()); });
        std::vector<int> blows;
        float hp = wall->getHp();
        int tick = 0;
        scene.within(12.0f, [&] {
            ++tick;
            if (wall->getHp() < hp) blows.push_back(tick);
            hp = wall->getHp();
            wall->setHp(wall->getMaxHp());
            hp = wall->getHp();
            return blows.size() == 4;
        });
        blows.resize(4);
        const float expected = kind("monster_ogre").attackCooldown * 0.85f * 30.0f;
        for (int i = 1; i < 4; ++i) {
            expect(std::abs(static_cast<float>(blows[i] - blows[i - 1]) - expected) <= 3.0f, "blow " + std::to_string(i + 1) + " after " +
                   std::to_string(blows[i] - blows[i - 1]) + " ticks");
        }
        const auto soldier = scene.victim("human_knight", { 1100.0f, 900.0f });
        scene.change([&] { ogre->attack(soldier.get()); });
        const float full = kind("monster_ogre").attackCooldown * 30.0f;
        blows.clear();
        float left = soldier->getMaxHp();
        scene.within(12.0f, [&] {
            ++tick;
            ogre->setHp(1000.0f);
            if (soldier->getHp() < left) blows.push_back(tick);
            soldier->setHp(1000.0f);
            left = soldier->getHp();
            return blows.size() == 3;
        });
        blows.resize(3);
        expect(std::abs(static_cast<float>(blows[2] - blows[1]) - full) <= 3.0f, "a soldier gets the usual ones (" +
               std::to_string(blows[2] - blows[1]) + " ticks)");
    }

    void testHarpiesPointOutTheMarked() {
        Scene scene;
        const auto harpy = scene.unit("monster_harpy", { 1000.0f, 1000.0f });
        const auto prey = scene.victim("human_shield", { 1120.0f, 1000.0f });
        scene.change([&] { harpy->attack(prey.get()); });
        expect(scene.within(3.0f, [&] { return prey->getHp() < prey->getMaxHp(); }) &&
               prey->revealedTo() == TeamId::Neutral, "the first shot at anybody shows nothing");
        expect(scene.within(3.0f, [&] { return prey->revealedTo() == TeamId::Player; }), "one at a marked enemy does");
    }

    // All of them in one battle, saved and loaded in the middle of it.
    void testSavesGoOnTheSame() {
        const auto play = [](const int savedAt) {
            Scene scene;
            const char* pack[] = { "herder", "netter", "wolf", "wolf", "boar", "venom", "spider", "basalt", "troll", "ogre", "harpy", "wyvern" };
            const char* guard[] = { "recruit", "javelineer", "shield", "shield", "pike", "arbalest", "knight", "mage", "skyguard", "glider", "trebuchet", "courier" };
            for (int i = 0; i < 12; ++i) {
                const float y = 900.0f + 60.0f * static_cast<float>(i);
                scene.unit((std::string("monster_") + pack[i]).c_str(), { 1000.0f, y });
                scene.unit((std::string("human_") + guard[i]).c_str(), { 1500.0f, y }, TeamId::Enemy);
            }
            std::shared_ptr<Building> lair;
            {
                const auto lock = scene.sim.world().acquireReadLock();
                lair = scene.sim.buildings(TeamId::Player, buildingId("monster_beast_lair")).front();
            }
            scene.sim.select(lair->entityId());
            scene.sim.send(command::TrainUnitCommand(-1, unitId("monster_wolf")));
            scene.sim.send(command::SelectArmyCommand());
            scene.sim.send(command::AttackMoveCommand(-1, { 1500.0f, 1230.0f }));
            for (int tick = 0; tick < 900; ++tick) {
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
        for (const int at : { 40, 70, 90, 110, 130, 150, 180, 220, 300, 400, 600 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_monsters";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_monsters] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testDifferentKindsHuntTogether();
    testBlastsMarkOnlyWhatTheyHit();
    testTwoWolvesOfOneOrder();
    testPoison();
    testSlowness();
    testTheBoarStuns();
    testWolvesRunDownTheWounded();
    testTheDrakesHide();
    testWhoGetsWellAgain();
    testOgresFindTheirRhythm();
    testHarpiesPointOutTheMarked();
    testSavesGoOnTheSame();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_monsters] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_monsters] all checks passed\n";
    return 0;
}
