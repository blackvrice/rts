// tests/rts_fairies.cpp
//
// The fairies (docs/19 chapter 3.3, ADR-0026): two spirits become one and part again, fairies light
// up enemies and heal, and what spirits do around them.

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
#include "core/path/IGridQuery.hpp"
#include "game/game/systems/FusionSystem.hpp"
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
            std::cerr << "[rts_fairies] FAIL: " << message << '\n';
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
        config.mapPath = (g_dir / "fairies.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        config.races[TeamId::Player] = rts::core::type::TypeId::intern("fae");
        return config;
    }

    // The player's hall and moon post, with every building that something asks for, and whatever a test puts there.
    struct Scene {
        explicit Scene(const bool allBuildings = true) : sim(match()) {
            if (!allBuildings) return;
            float x = 200.0f;
            for (const char* id : { "fae_element_well", "fae_lantern_garden", "fae_binding_ring", "fae_cycle_altar",
                                    "fae_life_tree", "fae_spirit_shrine" }) {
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

    // A blow of this kind of unit without anybody there, and the HP it takes. The victim has no armor.
    float blow(Unit& victim, const char* id, const int team = TeamId::Player, const bool special = false) {
        const float before = victim.getHp();
        victim.takeHit(10.0f, rts::core::data::WeaponType::Normal, victim.getPosition(), team,
                       { .kind = unitId(id), .special = special }, nullptr);
        return before - victim.getHp();
    }

    using rts::core::manager::FusionSystem;
    using Reason = rts::core::world::RefusalReason;

    FusionSystem::SelectedList listOf(const std::vector<std::shared_ptr<Unit>>& units) { return { units.begin(), units.end() }; }

    // Fuses two of them and waits for it. The one that is left, or null.
    std::shared_ptr<Unit> fused(Scene& scene, const std::shared_ptr<Unit>& a, const std::shared_ptr<Unit>& b, const char* id) {
        scene.change([&] { FusionSystem::fuse(scene.sim.world(), listOf({ a, b }), unitId(id)); });
        scene.wait(kind(id).buildTimeSeconds + 0.2f);
        const auto made = scene.sim.units(TeamId::Player, unitId(id));
        return made.empty() ? nullptr : made.front();
    }

    std::shared_ptr<Unit> rested(std::shared_ptr<Unit> unit, Scene& scene) {
        if (unit) scene.wait(registry().fusionRule().restSeconds + 0.2f);
        return unit;
    }

    constexpr const char* kSpirits[] = { "fae_fire", "fae_water", "fae_wind", "fae_earth" };

    // docs/20 stage 3: twelve orders of two different spirits, six results.
    void testTwelveOrdersSixResults() {
        std::map<std::string, int> results;
        for (const char* first : kSpirits) {
            for (const char* second : kSpirits) {
                const auto* made = registry().fusionOf(unitId(first), unitId(second));
                if (first == second) {
                    expect(!made, std::string("two of ") + first + " do not fuse");
                    continue;
                }
                if (!made) {
                    expect(false, std::string(first) + " and " + second + " fuse");
                    continue;
                }
                const std::string id(made->typeId.str());
                ++results[id];
                Scene scene;
                const auto a = scene.unit(first, { 1000.0f, 1000.0f });
                const auto b = scene.unit(second, { 1060.0f, 1000.0f });
                scene.sim.tick();
                const auto before = scene.sim.economy(TeamId::Player);
                scene.change([&] { a->setHp(a->getHp() - 10.0f); });
                const float hp = a->getHp() + b->getHp();
                const auto one = fused(scene, a, b, id.c_str());
                const auto after = scene.sim.economy(TeamId::Player);
                expect(one == a && scene.sim.all<Unit>().size() == 1, id + ": the first one goes on, the other is gone");
                expect(one && one->getHp() == hp && one->getMaxHp() == kind(first).maxHp + kind(second).maxHp, id + " has the HP of both");
                expect(before.mana - after.mana == 40 && before.gold == after.gold, id + " costs 40 mana");
                expect(before.foodUsed == 4 && after.foodUsed == 4, id + " takes the food of both");
                expect(one && !one->canReshape(), id + " has to rest first");
                expect(scene.sim.world().record().players.empty(), id + ": the record has nobody lost");
            }
        }
        expect(results.size() == 6 && std::ranges::all_of(results, [](const auto& entry) { return entry.second == 2; }),
               "six results, each of two orders");
    }

    void testWhoCannotFuse() {
        const auto reason = [](Scene& scene, const std::vector<std::shared_ptr<Unit>>& units, const char* id = "fae_steam") {
            const auto lock = scene.sim.world().acquireReadLock();
            return FusionSystem::fuseRefusal(scene.sim.world(), listOf(units), unitId(id)).reason;
        };
        {
            Scene scene;
            const auto fire = scene.unit("fae_fire", { 1000.0f, 1000.0f });
            const auto water = scene.unit("fae_water", { 1090.0f, 1000.0f });
            const auto far = scene.unit("fae_water", { 1000.0f, 1110.0f });
            const auto theirs = scene.unit("fae_water", { 940.0f, 1000.0f }, TeamId::Enemy);
            const auto elf = scene.unit("fae_longbow", { 1000.0f, 940.0f });
            const auto fairy = scene.unit("fae_lantern", { 1040.0f, 940.0f });
            expect(reason(scene, { fire, water }) == Reason::None, "90 pixels are near enough");
            expect(reason(scene, { fire, far }) == Reason::TooFarToFuse, "110 pixels are too far");
            expect(reason(scene, { fire, elf, fairy }) == Reason::NothingToFuse, "elves and fairies do not fuse");
            const auto lock = scene.sim.world().acquireWriteLock();
            expect(!FusionSystem::canFuse(scene.sim.world(), *fire, *theirs), "nobody fuses with somebody else's spirit");
        }
        {
            Scene scene;  // the wall is at x 1600 to 1616
            const auto fire = scene.unit("fae_fire", { 1575.0f, 1600.0f });
            const auto water = scene.unit("fae_water", { 1645.0f, 1600.0f });
            expect(reason(scene, { fire, water }) == Reason::TooFarToFuse, "not through a wall");
        }
        {
            Scene scene(false);
            const auto fire = scene.unit("fae_fire", { 1000.0f, 1000.0f });
            const auto water = scene.unit("fae_water", { 1050.0f, 1000.0f });
            expect(reason(scene, { fire, water }) == Reason::MissingBuilding, "not without the ring");
            scene.building("fae_binding_ring", { 400.0f, 2200.0f }, TeamId::Player);
            scene.sim.tick();
            const auto earth = scene.unit("fae_earth", { 1000.0f, 1050.0f });
            expect(reason(scene, { fire, water }) == Reason::None, "with the ring they can");
            expect(reason(scene, { fire, earth }, "fae_magma") == Reason::MissingBuilding, "a magma spirit asks for more");
            scene.change([&] {
                auto purse = scene.sim.world().playerResources(TeamId::Player);
                purse.mana = 39;
                scene.sim.world().setPlayerResources(TeamId::Player, purse);
            });
            expect(reason(scene, { fire, water }) == Reason::NotEnoughResources, "39 mana are not enough");
        }
    }

    // Everything comes back when it is broken off, and only once.
    void testBrokenOff() {
        const auto run = [](const char* what, const std::function<void(Scene&, Unit&, Unit&)>& happens, const bool bothLive) {
            Scene scene;
            const auto fire = scene.unit("fae_fire", { 1000.0f, 1000.0f });
            const auto water = scene.unit("fae_water", { 1060.0f, 1000.0f });
            scene.sim.tick();
            scene.change([&] { FusionSystem::fuse(scene.sim.world(), listOf({ fire, water }), unitId("fae_steam")); });
            expect(fire->isReshaping() && water->isReshaping() && scene.sim.economy(TeamId::Player).mana == 960,
                   std::string(what) + ": paid at the start");
            scene.wait(1.0f);
            const auto at = fire->getPosition();
            scene.sim.send(command::SelectArmyCommand());
            scene.sim.send(command::MoveCommand({ 1500.0f, 1000.0f }));
            scene.wait(0.5f);
            expect(fire->isReshaping() && fire->getPosition().distanceTo(at) < 1.0f, std::string(what) + ": they take no orders");
            happens(scene, *fire, *water);
            scene.wait(4.0f);
            expect(scene.sim.economy(TeamId::Player).mana == 1000, std::string(what) + ": all of it comes back");
            expect(scene.sim.units(TeamId::Player, unitId("fae_steam")).empty() && !fire->isReshaping() && !water->isReshaping(),
                   std::string(what) + ": they did not fuse");
            if (bothLive) expect(fire->canReshape() && water->canReshape(), std::string(what) + ": and may try again");
        };
        run("stopped", [](Scene& scene, Unit&, Unit&) { scene.sim.send(command::StopCommand(-1)); }, true);
        run("one dies", [](Scene& scene, Unit& fire, Unit&) { scene.change([&] { fire.takeDamage(1000.0f, nullptr); }); }, false);
        run("both die", [](Scene& scene, Unit& fire, Unit& water) {
            scene.change([&] { fire.takeDamage(1000.0f, nullptr); water.takeDamage(1000.0f, nullptr); });
        }, false);
        run("torn apart", [](Scene& scene, Unit& fire, Unit&) { scene.change([&] { fire.setPosition({ 1300.0f, 1000.0f }); }); }, true);
        run("stunned", [](Scene& scene, Unit& fire, Unit&) {
            scene.change([&] {
                fire.takeHit(1.0f, rts::core::data::WeaponType::Normal, { 900.0f, 1000.0f }, TeamId::Enemy,
                             { .kind = unitId("monster_boar"), .special = true }, nullptr);
            });
        }, true);
    }

    void testSplit() {
        Scene scene;
        const auto splitReason = [&](const std::shared_ptr<Unit>& unit) {
            const auto lock = scene.sim.world().acquireReadLock();
            return FusionSystem::splitRefusal(scene.sim.world(), listOf({ unit })).reason;
        };
        const auto split = [&](const std::shared_ptr<Unit>& unit) {
            scene.change([&] { FusionSystem::split(scene.sim.world(), listOf({ unit })); });
        };
        const auto fire = scene.unit("fae_fire", { 1000.0f, 1000.0f });
        const auto water = scene.unit("fae_water", { 1060.0f, 1000.0f });
        const auto steam = fused(scene, fire, water, "fae_steam");
        if (!steam) { expect(false, "steam to split"); return; }
        expect(splitReason(steam) == Reason::NotReadyToReshape, "ten seconds of rest first");
        rested(steam, scene);
        scene.change([&] { steam->setHp(1.0f); });
        expect(splitReason(steam) == Reason::TooWeakToSplit, "1 HP is not enough for two");
        split(steam);
        expect(!steam->isReshaping() && steam->getHp() == 1.0f, "it does not even begin");
        scene.change([&] { steam->setHp(2.0f); });
        expect(splitReason(steam) == Reason::None, "2 HP are");
        scene.change([&] { steam->setHp(58.0f); });
        scene.sim.select(steam->entityId());
        const int mana = scene.sim.economy(TeamId::Player).mana;
        scene.sim.send(command::SplitCommand());
        scene.wait(1.9f);
        expect(steam->isReshaping(), "two seconds");
        scene.wait(0.2f);
        const auto fires = scene.sim.units(TeamId::Player, unitId("fae_fire"));
        const auto waters = scene.sim.units(TeamId::Player, unitId("fae_water"));
        expect(fires.size() == 1 && waters.size() == 1 && scene.sim.all<Unit>().size() == 2, "both are back");
        if (fires.empty() || waters.empty()) return;
        expect(fires[0]->getHp() == 26.0f && waters[0]->getHp() == 32.0f, "HP by what each can hold");
        expect(fires[0]->state().selected && waters[0]->state().selected, "both stay selected");
        expect(fires[0]->getPosition().distanceTo(waters[0]->getPosition()) >= 50.0f, "each on its own place");
        expect(!fires[0]->canReshape() && !waters[0]->canReshape(), "and rest");
        expect(scene.sim.economy(TeamId::Player).mana == mana && scene.sim.economy(TeamId::Player).foodUsed == 4, "nothing is paid back");

        // Next to a resonance stone it takes half as long.
        rested(fires[0], scene);
        const auto again = rested(fused(scene, fires[0], waters[0], "fae_steam"), scene);
        if (!again) { expect(false, "they fuse again"); return; }
        scene.building("fae_resonance_stone", { again->getPosition().x + 120.0f, again->getPosition().y }, TeamId::Player);
        split(again);
        scene.wait(1.1f);
        expect(scene.sim.units(TeamId::Player, unitId("fae_steam")).empty(), "one second near a stone");
    }

    // A storm hovers where nobody can stand.
    void testSplitNeedsGround() {
        const auto run = [](const bool wide) {
            auto config = match();
            json map;
            std::ifstream(config.mapPath) >> map;
            const int side = wide ? 12 : 2;
            for (int y = 120 - side; y <= 120 + side; ++y)
                for (int x = 60 - side; x <= 60 + side; ++x) map["blockedTiles"].push_back(json::array({ x, y }));
            std::ofstream(config.mapPath) << map.dump();
            SimHarness sim(config);
            std::shared_ptr<Unit> storm;
            {
                const auto lock = sim.world().acquireWriteLock();
                storm = std::make_shared<Unit>(unitId("fae_storm"));
                storm->setPosition({ 968.0f, 1928.0f });
                storm->setTeamId(TeamId::Player);
                sim.world().addElement(storm);
            }
            sim.select(storm->entityId());
            sim.send(command::SplitCommand());
            sim.tick(SimHarness::secondsToTicks(2.5f));
            const auto lock = sim.world().acquireReadLock();
            const auto units = sim.all<Unit>();
            for (const auto& unit : units) {
                if (units.size() == 2) {
                    expect(!sim.world().gridQuery().isBlockedStatic(sim.world().gridTransform().worldToGrid(unit->getPosition())),
                           "both stand on the ground");
                }
            }
            return units.size();
        };
        expect(run(false) == 2, "beside a pond it parts on the shore");
        expect(run(true) == 1, "in the middle of a lake it does not");
    }

    void testWhatEnemiesDidStays() {
        Scene scene;
        const auto fire = scene.unit("fae_fire", { 1000.0f, 1000.0f });
        const auto water = scene.unit("fae_water", { 1060.0f, 1000.0f });
        scene.change([&] { water->beLit(TeamId::Enemy, 30.0f); water->beSlowed(0.3f, 30.0f); });
        const auto steam = rested(fused(scene, fire, water, "fae_steam"), scene);
        expect(steam && steam->isLitBy(TeamId::Enemy) && steam->isSlowed(), "light and slowness go over to what they become");
        if (!steam) return;
        scene.change([&] { FusionSystem::split(scene.sim.world(), listOf({ steam })); });
        scene.wait(2.2f);
        const auto units = scene.sim.all<Unit>();
        expect(units.size() == 2 && std::ranges::all_of(units, [](const auto& unit) { return unit->isLitBy(TeamId::Enemy) && unit->isSlowed(); }),
               "and to both when it parts");
    }

    // The same again only lasts longer, whichever of the two is left.
    void testTheLongerOneStays() {
        for (const bool longerOnFire : { true, false }) {
            Scene scene;
            const auto fire = scene.unit("fae_fire", { 1000.0f, 1000.0f });
            const auto water = scene.unit("fae_water", { 1060.0f, 1000.0f });
            scene.change([&] {
                const auto& longer = longerOnFire ? fire : water;
                const auto& shorter = longerOnFire ? water : fire;
                for (const auto& [unit, seconds] : { std::pair { longer, 30.0f }, std::pair { shorter, 8.0f } }) {
                    unit->beSlowed(0.3f, seconds);
                    unit->beCutShort(0.2f, seconds);
                }
            });
            const auto steam = fused(scene, fire, water, "fae_steam");
            scene.wait(10.0f);
            expect(steam && steam->isSlowed() && steam->isCutShort(),
                   std::string("what lasts longer goes on, on the ") + (longerOnFire ? "fire" : "water"));
        }
    }

    void testLightGivesReach() {
        Scene scene;
        const auto bow = scene.unit("fae_longbow", { 1000.0f, 1000.0f });
        const auto enemy = scene.victim("human_shield", { 1000.0f + 255.0f + 26.0f + 25.0f, 1000.0f });
        const auto reaches = [&] { return bow->isInWeaponRange(*enemy); };
        expect(!reaches(), "too far in the dark");
        const auto lantern = scene.unit("fae_lantern", { 1150.0f, 900.0f });
        scene.wait(0.2f);
        expect(enemy->isLitBy(TeamId::Player) && reaches(), "in the light the bow reaches 35 farther");
        expect(!enemy->isLitBy(TeamId::Enemy), "only the fairy's own side sees by it");
        scene.wait(4.6f);
        expect(!enemy->isLitBy(TeamId::Player) && !lantern->isSkillReady(), "it goes out after four seconds");
        expect(scene.within(2.2f, [&] { return enemy->isLitBy(TeamId::Player); }), "and comes back after six");
        expect(enemy->getHp() <= enemy->getMaxHp() && lantern->getHp() == lantern->getMaxHp(), "nobody is hurt by it");
    }

    // ADR-0033: pollen heals nobody by itself any more. It lays a field on the ground, for the living and for
    // spirits, fused ones too. Two fields are no better than one.
    void testPollen() {
        Scene scene;
        const auto pollen = scene.unit("fae_pollen", { 1000.0f, 1000.0f });
        const auto other = scene.unit("fae_pollen", { 1000.0f, 1060.0f });
        const auto longbow = scene.unit("fae_longbow", { 1080.0f, 1000.0f });
        const auto earth = scene.unit("fae_earth", { 1080.0f, 1060.0f });
        const auto silt = scene.unit("fae_silt", { 1080.0f, 940.0f });
        const auto post = scene.building("fae_moon_post", { 1200.0f, 1000.0f }, TeamId::Player);
        scene.change([&] {
            for (const auto& one : { longbow, earth, silt }) one->setHp(20.0f);
            for (const auto& one : { pollen, other }) one->setMp(200);
            post->setHp(100.0f);
        });
        scene.wait(2.0f);
        expect(longbow->getHp() == 20.0f, "it heals nobody unasked");
        const float built = post->getHp();
        scene.change([&] { for (const auto& one : { pollen, other }) one->beginCast({ 1080.0f, 1000.0f }, {}, false); });
        scene.wait(4.6f);
        for (const auto& one : { longbow, earth, silt }) {
            expect(std::abs(one->getHp() - 40.0f) < 0.01f, "twenty HP in four seconds, from one or from two: " + std::to_string(one->getHp()));
        }
        // Nothing but its own regrowth: a quarter percent of its HP a second.
        expect(post->getHp() - built <= post->getMaxHp() * 0.0025f * 5.0f + 0.01f, "a building gets nothing from it");
    }

    void testSlowEveryThirdHit() {
        Scene scene;
        const auto water = scene.unit("fae_water", { 1000.0f, 1000.0f });
        const auto ogre = scene.victim("human_knight", { 1150.0f, 1000.0f });
        int hits = 0;
        float hp = ogre->getHp();
        for (int i = 0; i < 400 && !ogre->isSlowed(); ++i) {
            scene.sim.tick();
            if (ogre->getHp() < hp) { ++hits; hp = ogre->getHp(); }
        }
        expect(hits == 3, "the third hit slows (" + std::to_string(hits) + ")");
    }

    void testBursts() {
        const auto run = [](const char* id, const char* victimId) {
            Scene scene;
            scene.unit(id, { 1000.0f, 1000.0f });
            const auto target = scene.victim(victimId, { 1130.0f, 1000.0f });
            const auto near = scene.victim(victimId, { 1130.0f, 1080.0f });
            const auto far = scene.victim(victimId, { 1130.0f, 1150.0f });
            scene.change([&] { for (const auto& unit : { target, near, far }) unit->setHp(unit->getMaxHp()); });
            scene.wait(1.0f);
            const auto has = [&](const std::shared_ptr<Unit>& unit) { return unit->isSlowed() || unit->isCutShort(); };
            return std::array { has(target), has(near), has(far) };
        };
        const std::array both { true, true, false };
        const std::array none { false, false, false };
        expect(run("fae_steam", "human_arbalest") == both, "steam takes range from the shooters around its target");
        expect(run("fae_steam", "human_shield") == none, "it is kept when nobody suffers from it");
        expect(run("fae_steam", "human_trebuchet") == none, "siege weapons see through it");
        expect(run("fae_silt", "human_shield") == both, "silt slows those around its target");

        Scene scene;
        const auto archer = scene.unit("human_arbalest", { 1000.0f, 1000.0f });
        const float reach = kind("human_arbalest").attackRange;
        const auto target = scene.victim("human_shield", { 1000.0f + reach, 1000.0f });
        expect(archer->isInWeaponRange(*target), "in range before");
        scene.change([&] { archer->beCutShort(0.2f, 3.0f); });
        expect(!archer->isInWeaponRange(*target), "not with a fifth less");
        scene.wait(3.2f);
        expect(archer->isInWeaponRange(*target) || !archer->isCutShort(), "three seconds later it is over");
    }

    // One shot of `id` at the first of them. What each of them lost.
    std::vector<float> shot(const char* id, const std::vector<Vector2D>& places, const char* victimId) {
        Scene scene;
        const auto shooter = scene.unit(id, { 1000.0f, 1000.0f });
        std::vector<std::shared_ptr<Unit>> victims;
        for (const auto& at : places) victims.push_back(scene.victim(victimId, at));
        scene.change([&] { shooter->attack(victims.front().get()); });
        scene.within(4.0f, [&] { return victims.front()->getHp() < victims.front()->getMaxHp(); });
        std::vector<float> lost;
        for (const auto& victim : victims) lost.push_back(victim->getMaxHp() - victim->getHp());
        return lost;
    }

    void testCinderBurnsAStrip() {
        const auto lost = shot("fae_cinder", { { 1150.0f, 1000.0f }, { 1220.0f, 1000.0f }, { 1150.0f, 1080.0f }, { 1080.0f, 1000.0f },
                                               { 1390.0f, 1000.0f } }, "human_mage");
        expect(lost[0] > 0.0f && lost[1] > 0.0f && std::abs(lost[1] - lost[0] * 0.5f) < 0.01f, "half of it for the one behind");
        expect(lost[2] == 0.0f && lost[3] == 0.0f && lost[4] == 0.0f, "nothing beside, before or far behind the target");
        const auto row = shot("fae_cinder", { { 1150.0f, 1000.0f }, { 1200.0f, 990.0f }, { 1230.0f, 1010.0f }, { 1262.0f, 1000.0f } }, "human_mage");
        expect(row[1] > 0.0f && row[2] > 0.0f && row[3] == 0.0f, "two of them at most");
    }

    void testStormJumpsOnce() {
        const auto lost = shot("fae_storm", { { 1150.0f, 1000.0f }, { 1220.0f, 1000.0f }, { 1150.0f, 1100.0f } }, "human_mage");
        expect(lost[0] > 0.0f && std::abs(lost[1] - lost[0] * 0.5f) < 0.01f && lost[2] == 0.0f, "one other gets half");
    }

    void testMagmaBreaksWalls() {
        Scene scene;
        const auto magma = scene.unit("fae_magma", { 1000.0f, 1000.0f });
        const auto house = scene.building("human_quarters", { 1110.0f, 1000.0f }, TeamId::Enemy);
        scene.change([&] { magma->attack(house.get()); });
        std::vector<float> blows;
        float hp = house->getHp();
        scene.within(16.0f, [&] {
            if (house->getHp() < hp) { blows.push_back(hp - house->getHp()); hp = house->getHp(); }
            return blows.size() >= 6 || house->getAction() == ActionType::Dead;
        });
        expect(blows.size() >= 3 && blows[0] == blows[1] && std::abs(blows[2] - blows[0] - 30.0f) < 0.01f,
               "every third blow does 30 more to a building");
    }

    void testStandingStill() {
        Scene scene;
        const auto earth = scene.unit("fae_earth", { 1000.0f, 1000.0f });
        const auto elf = scene.unit("fae_longbow", { 1300.0f, 1000.0f });
        const auto sand = scene.unit("fae_sand", { 1300.0f, 1100.0f });
        scene.wait(1.5f);
        expect(earth->getArmor() == 1.0f && elf->pierceCut() == 0.15f, "sand shelters its friends at once, earth hardens later");
        scene.wait(1.0f);
        expect(earth->getArmor() == 2.0f, "one more after two seconds");
        const float before = elf->getHp();
        scene.change([&] { elf->takeHit(20.0f, rts::core::data::WeaponType::Pierce, { 1500.0f, 1000.0f }, TeamId::Enemy, {}, nullptr); });
        const float sheltered = before - elf->getHp();
        scene.change([&] { sand->moveTo({ 1300.0f, 1500.0f }); earth->moveTo({ 1000.0f, 1500.0f }); });
        scene.wait(0.5f);
        expect(earth->getArmor() == 1.0f && elf->pierceCut() == 0.0f, "nothing while they walk");
        const float hp = elf->getHp();
        scene.change([&] { elf->takeHit(20.0f, rts::core::data::WeaponType::Pierce, { 1500.0f, 1000.0f }, TeamId::Enemy, {}, nullptr); });
        expect(std::abs(sheltered - (hp - elf->getHp()) * 0.85f) < 0.01f, "15 % less of a pierce hit");
    }

    void testAltar() {
        Scene scene;
        const auto altar = [&] {
            const auto lock = scene.sim.world().acquireReadLock();
            return scene.sim.buildings(TeamId::Player, buildingId("fae_cycle_altar")).front();
        }();
        const auto fire = scene.unit("fae_fire", { 900.0f, 2100.0f });
        scene.sim.tick();
        scene.sim.select(altar->entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId("fae_fire")));
        scene.sim.tick();
        expect(!fire->isConverting() && scene.sim.economy(TeamId::Player).mana == 1000, "fire does not become fire");
        scene.sim.send(command::TrainUnitCommand(-1, unitId("fae_earth")));
        scene.sim.tick();
        expect(fire->isConverting() && scene.sim.economy(TeamId::Player).mana == 975 && scene.sim.economy(TeamId::Player).gold == 1000,
               "25 mana");
        scene.wait(3.0f);
        scene.sim.send(command::CancelProductionCommand(-1));
        scene.sim.tick();
        expect(!fire->isConverting() && scene.sim.economy(TeamId::Player).mana == 1000, "all of it comes back");
        scene.sim.send(command::TrainUnitCommand(-1, unitId("fae_earth")));
        expect(scene.within(12.0f, [&] { return fire->typeId() == unitId("fae_earth"); }), "it becomes earth");
        expect(scene.sim.economy(TeamId::Player).foodUsed == 2, "and takes the same food");
    }

    void testSavesGoOnTheSame() {
        const auto play = [](const int savedAt) {
            Scene scene;
            const char* folk[] = { "fire", "water", "wind", "earth", "longbow", "stag", "lantern", "pollen", "cinder", "storm", "silt", "sand", "magma", "steam" };
            const char* guard[] = { "recruit", "javelineer", "shield", "pike", "arbalest", "knight", "mage", "skyguard", "glider", "trebuchet", "courier", "shield" };
            for (int i = 0; i < 14; ++i) scene.unit((std::string("fae_") + folk[i]).c_str(), { 1000.0f, 900.0f + 45.0f * static_cast<float>(i) });
            for (int i = 0; i < 12; ++i) scene.unit((std::string("human_") + guard[i]).c_str(), { 1500.0f, 900.0f + 60.0f * static_cast<float>(i) }, TeamId::Enemy);
            scene.sim.send(command::SelectArmyCommand());
            for (int tick = 0; tick < 700; ++tick) {
                if (tick == 5) {
                    scene.sim.send(command::FuseCommand(unitId("fae_steam")));
                    scene.sim.send(command::SplitCommand());
                }
                if (tick == 100) {
                    scene.sim.send(command::SelectArmyCommand());
                    scene.sim.send(command::AttackMoveCommand(-1, { 1500.0f, 1230.0f }));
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
        for (const int at : { 20, 50, 75, 110, 140, 170, 200, 240, 300, 400, 550 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_fairies";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_fairies] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testTwelveOrdersSixResults();
    testWhoCannotFuse();
    testBrokenOff();
    testSplit();
    testSplitNeedsGround();
    testWhatEnemiesDidStays();
    testTheLongerOneStays();
    testLightGivesReach();
    testPollen();
    testSlowEveryThirdHit();
    testBursts();
    testCinderBurnsAStrip();
    testStormJumpsOnce();
    testMagmaBreaksWalls();
    testStandingStill();
    testAltar();
    testSavesGoOnTheSame();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_fairies] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_fairies] all checks passed\n";
    return 0;
}
