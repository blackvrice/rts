// tests/rts_demons.cpp
//
// The demons (docs/19 chapter 3.6, ADR-0029): soldiers that wait as pacts, the throne that calls them
// in one by one, and rifts through which several come down at once.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/RiftSystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::manager::RiftSystem;
    using rts::core::model::ActionType;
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
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_demons] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    const rts::core::data::UnitStaticData& kind(const char* id) { return registry().unitOrDefault(unitId(id)); }
    const rts::core::data::DescentData& rule() { return registry().buildingOrDefault(buildingId("demon_rift_gate")).descent; }

    rts::core::app::MatchConfig match() {
        const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 5000 }, { "mana", 5000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "type", "barracks" }, { "team", "player" }, { "x", 320 }, { "y", 700 } },
                                          { { "type", "aviary" }, { "team", "player" }, { "x", 700 }, { "y", 700 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() } };
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "demons.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        config.races[TeamId::Player] = rts::core::type::TypeId::intern("demon");
        return config;
    }

    // Two halls far from each other and whatever a test puts between them. The demons have an archive
    // and a wild hall as well, and four steles to make room for everybody.
    struct Scene {
        explicit Scene(const int steles = 4) : sim(match()) {
            for (int i = 0; i < steles; ++i) building("demon_oath_stele", { 500.0f + 60.0f * static_cast<float>(i), 200.0f });
        }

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
        bool within(const float seconds, const std::function<bool()>& what) {
            return sim.tickUntil(what, SimHarness::secondsToTicks(seconds));
        }
        void wait(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }
        rts::core::world::Pacts& pacts() { return sim.world().pacts(TeamId::Player); }
        void waits(const std::vector<const char*>& kinds) {
            change([&] {
                for (const char* id : kinds) pacts().waiting.push_back(unitId(id));
            });
        }
        // Everybody who came out so far, in the world.
        std::size_t outside() {
            return sim.all<Unit>([](const Unit& one) { return one.getTeamId() == TeamId::Player; }).size();
        }
        std::shared_ptr<Building> own(const char* id) { return sim.buildings(TeamId::Player, buildingId(id)).front(); }
        void hold(const bool on) {
            sim.select(own("demon_throne")->entityId());
            sim.send(command::HoldPactsCommand(on));
        }
        void descend(const Building& gate, const Vector2D& at) {
            sim.select(gate.entityId());
            sim.send(command::DescendCommand(at));
        }
        // They come down there now, without the wait.
        std::vector<std::shared_ptr<Unit>> bring(const Building& gate, const std::vector<const char*>& kinds, const Vector2D& at) {
            hold(true);
            change([&] { pacts().gateRest = 0; });
            waits(kinds);
            const auto own = [](const Unit& one) { return one.getTeamId() == TeamId::Player; };
            const auto before = sim.all<Unit>(own);
            descend(gate, at);
            within(rule().omenSeconds + 0.1f, [&] { return pacts().coming.empty(); });
            auto after = sim.all<Unit>(own);
            std::erase_if(after, [&](const auto& one) { return std::ranges::contains(before, one); });
            return after;
        }

        SimHarness sim;
    };

    float apart(const Vector2D& a, const Vector2D& b) { return std::hypot(a.x - b.x, a.y - b.y); }

    // A pact is paid for once, takes up its food from the order on, and comes out exactly once.
    void testTheThroneCallsThemIn() {
        Scene scene;
        const auto archive = scene.own("demon_pact_archive");
        scene.hold(true);
        const int gold = scene.sim.economy(TeamId::Player).gold;
        scene.sim.select(archive->entityId());
        for (int i = 0; i < 3; ++i) scene.sim.send(command::TrainUnitCommand(-1, unitId("demon_chain")));
        scene.sim.tick();
        const int food = 3 * kind("demon_chain").foodCost;
        expect(scene.sim.economy(TeamId::Player).foodUsed == food, "their food is taken from the order on");
        expect(scene.within(45.0f, [&] { return scene.pacts().waiting.size() == 3; }), "three pacts wait");
        scene.wait(5.0f);
        expect(scene.outside() == 0 && scene.pacts().waiting.size() == 3, "and nobody comes while they are held");
        expect(scene.sim.economy(TeamId::Player).foodUsed == food, "waiting takes up food as well");
        expect(scene.sim.economy(TeamId::Player).gold == gold - 3 * kind("demon_chain").goldCost, "each is paid for once");

        scene.hold(false);
        std::vector<int> ticks;
        for (int tick = 1; tick <= 240; ++tick) {
            const auto before = scene.outside();
            scene.sim.tick();
            if (scene.outside() > before) ticks.push_back(tick);
        }
        expect(ticks.size() == 3 && scene.outside() == 3 && scene.pacts().waiting.empty(), "the throne calls in each of them once");
        expect(ticks.size() == 3 && ticks[0] == 60 && ticks[1] == 120 && ticks[2] == 180, "one every two seconds");
        expect(scene.sim.economy(TeamId::Player).foodUsed == food, "for the same food");
        expect(std::ranges::none_of(scene.sim.units(TeamId::Player, unitId("demon_chain")),
                                    [](const auto& one) { return one->arrival().any(); }),
               "and without what a rift gives them");

        // Two thrones are no two ways out.
        scene.building("demon_throne", { 320.0f, 1200.0f });
        scene.waits({ "demon_riftbow", "demon_riftbow", "demon_riftbow" });
        scene.wait(4.1f);
        expect(scene.sim.units(TeamId::Player, unitId("demon_riftbow")).size() == 2, "a second throne calls nobody in");
    }

    void testDescent() {
        Scene scene;
        const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        scene.hold(true);
        // 3 + 3 + 6 does not fit into 10, the two archers behind that one do.
        scene.waits({ "demon_chain", "demon_chain", "demon_maw", "demon_riftbow", "demon_riftbow" });
        scene.sim.tick();
        const Vector2D spot { 1320.0f, 1200.0f };
        const int food = scene.sim.economy(TeamId::Player).foodUsed;
        scene.descend(*gate, spot);
        scene.sim.tick();
        expect(scene.pacts().coming.size() == 4 && scene.pacts().waiting == std::vector { unitId("demon_maw") },
               "ten food of them are on their way, in the order they waited");
        expect(scene.sim.economy(TeamId::Player).foodUsed == food, "and still take up theirs");
        scene.wait(rule().omenSeconds - 0.2f);
        expect(scene.outside() == 0, "everybody is warned first");
        scene.wait(0.3f);
        const auto came = scene.sim.all<Unit>([](const Unit& one) { return one.getTeamId() == TeamId::Player; });
        expect(came.size() == 4 && scene.pacts().coming.empty(), "then all of them are there");
        for (std::size_t i = 0; i < came.size(); ++i) {
            expect(apart(came[i]->getPosition(), spot) <= 100.0f, "around that place");
            for (std::size_t j = i + 1; j < came.size(); ++j) {
                expect(apart(came[i]->getPosition(), came[j]->getPosition()) > 10.0f, "each on a spot of its own");
            }
        }
        expect(scene.sim.economy(TeamId::Player).foodUsed == food, "for the same food");

        // All gates share the rest.
        const auto other = scene.building("demon_rift_gate", { 1200.0f, 1500.0f });
        scene.sim.tick();
        const auto why = [&](const Building& from, const Vector2D& at) {
            const auto lock = scene.sim.world().acquireReadLock();
            return RiftSystem::descendRefusal(scene.sim.world(), from, at).reason;
        };
        expect(why(*other, { 1200.0f, 1600.0f }) == RefusalReason::GateRests, "another gate rests as well");
        scene.descend(*other, { 1200.0f, 1600.0f });
        scene.sim.tick();
        expect(scene.pacts().coming.empty() && scene.pacts().waiting.size() == 1, "so nobody sets out");
        scene.wait(rule().restSeconds - 1.0f);
        expect(why(*other, { 1200.0f, 1600.0f }) == RefusalReason::GateRests, "for the whole time");
        scene.wait(1.0f);
        expect(why(*other, { 1200.0f, 1600.0f }) == RefusalReason::None, "and is ready then");

        expect(why(*other, { 1200.0f, 1500.0f + rule().reach + 5.0f }) == RefusalReason::TooFarFromGate, "not farther than it reaches");
        expect(why(*other, { 1200.0f, 1500.0f }) == RefusalReason::NoRoomToDescend, "not into a wall");
        const auto hut = scene.building("human_quarters", { 1100.0f, 1500.0f }, TeamId::Enemy);
        scene.sim.tick();
        expect(why(*other, hut->getPosition()) == RefusalReason::NoRoomToDescend, "whoever it belongs to");
        scene.descend(*other, { 1200.0f, 1600.0f });
        scene.sim.tick();
        expect(why(*other, { 1200.0f, 1600.0f }) == RefusalReason::GateIsOpen, "one descent at a time");
        scene.wait(rule().omenSeconds + 0.1f);
        expect(scene.sim.units(TeamId::Player, unitId("demon_maw")).size() == 1, "the one that was too big came later");
        scene.wait(rule().restSeconds);
        expect(why(*other, { 1200.0f, 1600.0f }) == RefusalReason::NoPacts, "without any pact there is nothing to do");
    }

    void testOnlyOnGroundInSight() {
        Scene scene;
        // The gate itself sees far, so something else has to be in the way: it is not finished.
        const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        scene.waits({ "demon_chain" });
        const auto why = [&] {
            const auto lock = scene.sim.world().acquireReadLock();
            return RiftSystem::descendRefusal(scene.sim.world(), *gate, { 1300.0f, 1200.0f }).reason;
        };
        // Before the first tick nobody has looked around there yet.
        expect(why() == RefusalReason::UnseenGround, "not where its player sees nothing");
        scene.sim.tick();
        expect(why() == RefusalReason::None, "but where it does");
        scene.change([&] { gate->beginConstruction(18.0f, 50.0f); });
        expect(why() == RefusalReason::UnderConstruction, "through a finished gate");
    }

    void testACalledOffDescent() {
        const std::vector order { unitId("demon_chain"), unitId("demon_maw"), unitId("demon_riftbow") };
        for (const bool destroyed : { true, false }) {
            Scene scene;
            const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
            scene.hold(true);
            scene.waits({ "demon_chain", "demon_maw", "demon_riftbow" });
            scene.sim.tick();
            scene.descend(*gate, { 1320.0f, 1200.0f });
            scene.wait(rule().omenSeconds - 0.5f);
            expect(scene.pacts().coming.size() == 2, "chain and maw are on their way");
            if (destroyed) {
                scene.change([&] { gate->takeDamage(10000.0f, nullptr); });
            } else {
                scene.sim.send(command::CancelProductionCommand(-1));
            }
            const std::string how = destroyed ? "destroyed: " : "cancelled: ";
            scene.sim.tick(2);
            expect(scene.pacts().coming.empty() && scene.pacts().waiting.size() == order.size() &&
                       std::ranges::is_permutation(scene.pacts().waiting, order), how + "all of them wait again");
            const int left = scene.pacts().gateRest;
            expect(left > SimHarness::secondsToTicks(rule().retrySeconds) - 5 && left <= SimHarness::secondsToTicks(rule().retrySeconds),
                   how + "a new try is possible soon");
            scene.wait(rule().omenSeconds);
            expect(scene.outside() == 0, how + "nobody comes");
            scene.hold(false);
            scene.wait(8.0f);
            expect(scene.outside() == order.size() && scene.pacts().waiting.empty(), how + "each comes once through the throne");
        }
    }

    // Where there is room for a few only, those come and the others wait on.
    void testLittleRoom() {
        for (const int room : { 0, 2 }) {
            Scene scene;
            const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
            scene.hold(true);
            const std::vector<const char*> five(5, "demon_riftbow");
            scene.waits(five);
            scene.sim.tick();
            const Vector2D spot { 1320.0f, 1200.0f };
            scene.descend(*gate, spot);
            scene.sim.tick();
            scene.change([&] {
                // Walls all around, but for three tiles.
                auto& world = scene.sim.world();
                const auto middle = world.gridTransform().worldToGrid(spot);
                std::vector<rts::core::path::GridPos> walls;
                for (int y = -9; y <= 9; ++y) {
                    for (int x = -9; x <= 9; ++x) walls.push_back({ middle.x + x, middle.y + y });
                }
                if (room > 0) {
                    std::erase_if(walls, [&](const auto cell) {
                        const int x = cell.x - middle.x;
                        const int y = cell.y - middle.y;
                        return y == 0 && std::abs(x) <= 1;
                    });
                }
                world.blockTiles(walls);
            });
            scene.wait(rule().omenSeconds + 0.1f);
            const auto came = scene.outside();
            const int rest = scene.pacts().gateRest;
            expect(came + scene.pacts().waiting.size() == five.size() && scene.pacts().coming.empty(), "nobody is lost or doubled");
            if (room == 0) {
                expect(came == 0 && rest > 0 && rest <= SimHarness::secondsToTicks(rule().retrySeconds), "without any room it is tried again soon");
            } else {
                expect(came > 0 && came < five.size(), "some have room, " + std::to_string(came) + " came");
                expect(rest > SimHarness::secondsToTicks(rule().retrySeconds), "and then the gate rests for the whole time");
            }
        }
    }

    // Pacts and those who come at once share the same food.
    void testFoodIsCountedForAll() {
        Scene scene(0);
        const auto archive = scene.own("demon_pact_archive");
        const auto hall = scene.own("demon_wild_hall");
        scene.hold(true);
        scene.waits({ "demon_maw", "demon_maw", "demon_chain" });  // 15 of 20
        scene.sim.tick();
        scene.sim.select(hall->entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId("demon_wolfkin")));  // 18
        scene.sim.select(archive->entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId("demon_chain")));
        expect(archive->trainQueueSize() == 0, "a pact finds no food left in the same tick");
        scene.sim.send(command::TrainUnitCommand(-1, unitId("demon_riftbow")));  // 20
        scene.sim.select(hall->entityId());
        scene.sim.send(command::TrainUnitCommand(-1, unitId("demon_wolfkin")));
        expect(archive->trainQueueSize() == 1 && hall->trainQueueSize() == 1, "nor does a wolf after the last pact");
        for (int i = 0; i < 900; ++i) {
            scene.sim.tick();
            if (scene.sim.economy(TeamId::Player).foodUsed != 20) {
                expect(false, "the food changes in tick " + std::to_string(i));
                break;
            }
        }
        expect(scene.outside() == 1 && scene.pacts().waiting.size() == 4, "one wolf is there and four pacts wait");
    }

    void testPactsKeepNobodyAlive() {
        Scene scene;
        scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        scene.hold(true);
        scene.waits({ "demon_eclipse", "demon_maw" });
        scene.sim.tick();
        const auto throne = scene.sim.buildings(TeamId::Player, buildingId("demon_throne")).front();
        scene.change([&] { throne->takeDamage(100000.0f, nullptr); });
        scene.sim.tick(2);
        expect(scene.sim.world().gameResult() == rts::core::world::GameResult::Defeat, "with the throne the match is lost");
    }

    void testFirstMoments() {
        Scene scene;
        const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        const Vector2D spot { 1320.0f, 1200.0f };
        scene.sim.tick();

        const auto chain = scene.bring(*gate, { "demon_chain" }, spot).front();
        expect(chain->getArmor() == kind("demon_chain").armor + 2.0f, "a chainbearer is harder at first");
        scene.wait(4.1f);
        expect(chain->getArmor() == kind("demon_chain").armor, "and then as always");

        const auto maw = scene.bring(*gate, { "demon_maw" }, spot).front();
        using enum rts::core::data::WeaponType;
        expect(maw->shieldedDamage(100.0f, Pierce, {}) == 75.0f && maw->shieldedDamage(100.0f, Magic, {}) == 100.0f,
               "arrows hurt a wallmaw less");
        scene.wait(5.1f);
        expect(maw->shieldedDamage(100.0f, Pierce, {}) == 100.0f, "for five seconds");

        const auto bow = scene.bring(*gate, { "demon_riftbow" }, { 1200.0f, 1330.0f }).front();
        const float reach = kind("demon_riftbow").attackRange;
        const auto far = scene.victim("human_trebuchet", { bow->getPosition().x, bow->getPosition().y + reach + 66.0f });
        expect(bow->isInWeaponRange(*far), "the first shot of a rift archer goes farther");
        scene.change([&] { bow->attack(far.get()); });
        const auto stood = bow->getPosition();
        expect(scene.within(3.0f, [&] { return !bow->arrival().fresh; }) && apart(bow->getPosition(), stood) < 5.0f,
               "it shoots from there");
        expect(!bow->isInWeaponRange(*far), "only the first one");
        expect(scene.within(1.0f, [&] { return far->getHp() < far->getMaxHp(); }), "and hits");
        scene.change([&] { far->takeDamage(10000.0f, nullptr); });

        // Called in by the throne it has none of that.
        expect(!scene.unit("demon_riftbow", { 1500.0f, 1500.0f })->arrival().any(), "nobody else has it");
    }

    // It runs at the enemy much faster once, and for no longer way than that.
    void testDash() {
        const auto secondsToReach = [](const bool fromARift, const float distance) {
            Scene scene;
            const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
            scene.sim.tick();
            const Vector2D spot { 1200.0f, 1330.0f };
            const auto lancer = fromARift ? scene.bring(*gate, { "demon_lancer" }, spot).front() : scene.unit("demon_lancer", spot);
            const auto at = lancer->getPosition();
            const auto prey = scene.victim("human_trebuchet", { at.x, at.y + distance });
            scene.change([&] { lancer->attack(prey.get()); });
            int ticks = 0;
            while (prey->getHp() == prey->getMaxHp() && ticks < 300) {
                scene.sim.tick();
                ++ticks;
            }
            return static_cast<float>(ticks) / 30.0f;
        };
        const float walked = secondsToReach(false, 230.0f);
        const float dashed = secondsToReach(true, 230.0f);
        expect(dashed < walked - 0.4f, "a lunger dashes at an enemy: " + std::to_string(dashed) + " instead of " + std::to_string(walked));
        const float farWalked = secondsToReach(false, 500.0f);
        const float farDashed = secondsToReach(true, 500.0f);
        const float speed = kind("demon_lancer").moveSpeed;
        expect(farDashed < farWalked - 0.4f && farDashed > farWalked - 150.0f / speed, "it keeps the dash until it gets there with it");
    }

    void testOmens() {
        Scene scene;
        const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        const Vector2D spot { 1200.0f, 1330.0f };
        scene.sim.tick();
        // Workers, who leave the gate alone.
        const auto near = scene.victim("human_citizen", { 1200.0f, 1400.0f });
        const auto away = scene.victim("human_citizen", { 1200.0f, 1460.0f });
        const auto flyer = scene.victim("human_glider", { 1230.0f, 1390.0f });
        const auto friendly = scene.unit("demon_scribe", { 1150.0f, 1400.0f });
        const auto quiet = [&](const std::shared_ptr<Unit>& unit) {
            // It is what it brings along that counts here, not its blows.
            scene.change([&] { unit->stop(); unit->beCutShort(1.0f, 60.0f); });
        };
        const auto binder = scene.bring(*gate, { "demon_binder" }, spot).front();
        quiet(binder);
        scene.wait(1.8f);
        expect(!near->isSlowed(), "a binder's spell takes a moment");
        scene.wait(0.3f);
        expect(near->isSlowed() && !away->isSlowed() && !flyer->isSlowed() && !friendly->isSlowed(),
               "then it slows down the enemies on the ground around it");
        scene.wait(2.1f);
        expect(!near->isSlowed(), "for two seconds");

        // One that falls first takes its omen along.
        const auto fallen = scene.bring(*gate, { "demon_binder" }, spot).front();
        scene.change([&] { fallen->takeDamage(10000.0f, nullptr); });
        scene.wait(2.2f);
        expect(!near->isSlowed(), "a dead one slows down nobody");

        const auto hut = scene.building("human_quarters", { 1130.0f, 1360.0f }, TeamId::Enemy);
        scene.change([&] { near->setHp(near->getMaxHp()); friendly->setHp(friendly->getMaxHp()); });
        quiet(scene.bring(*gate, { "demon_eclipse" }, spot).front());
        std::map<int, float> loss;
        for (int tick = 1; tick <= 62; ++tick) {
            const float before = near->getHp();
            const float hutBefore = hut->getHp();
            scene.sim.tick();
            if (before != near->getHp() && hutBefore != hut->getHp()) {
                loss[tick] = before - near->getHp();
                const float share = rts::core::data::damageMultiplier(kind("demon_eclipse").weaponType, near->armorType());
                const float wall = rts::core::data::damageMultiplier(kind("demon_eclipse").weaponType, hut->armorType());
                const auto lost = [](const float base, const float armor) { return std::max(1.0f, base - armor); };
                expect(std::abs(before - near->getHp() - lost(40.0f * share, near->getArmor())) < 1.0f, "a black sun burns the ground");
                expect(std::abs(hutBefore - hut->getHp() - 20.0f * wall) < 1.0f, "and buildings half as much");
            }
        }
        expect(loss.size() == 1, "once, two seconds after it came");
        expect(friendly->getHp() == friendly->getMaxHp(), "but no friend");
    }

    void testFirstBlast() {
        Scene scene;
        const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        scene.sim.tick();
        std::vector<std::shared_ptr<Unit>> crowd;
        const auto ray = scene.bring(*gate, { "demon_ashray" }, { 1200.0f, 1330.0f }).front();
        for (const float x : { 0.0f, 40.0f, -40.0f, 70.0f }) crowd.push_back(scene.victim("human_trebuchet", { 1200.0f + x, 1450.0f }));
        scene.change([&] { ray->attack(crowd.front().get()); });
        const auto hurt = [&] {
            return std::ranges::count_if(crowd, [](const auto& one) { return one->getHp() < one->getMaxHp(); });
        };
        expect(scene.within(4.0f, [&] { return hurt() > 0; }) && hurt() == 3, "the first blow of a ray spreads to two others");
        const float full = crowd[0]->getMaxHp() - crowd[0]->getHp();
        expect(std::abs((crowd[1]->getMaxHp() - crowd[1]->getHp()) - full * 0.5f) < 1.1f, "at half the strength");
        const float second = crowd[1]->getHp();
        const float first = crowd[0]->getHp();
        expect(scene.within(4.0f, [&] { return crowd[0]->getHp() < first; }) && crowd[1]->getHp() == second, "and the next one hits only its target");
    }

    void testBeastkin() {
        Scene scene;
        const auto bear = scene.unit("demon_bearkin", { 1200.0f, 1330.0f });
        const float armor = bear->getArmor();
        const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
        scene.sim.tick();
        expect(bear->getArmor() == armor + 2.0f, "a bearkin is harder near a gate");
        scene.building("demon_rift_gate", { 1260.0f, 1230.0f });
        scene.sim.tick();
        expect(bear->getArmor() == armor + 2.0f, "a second gate adds nothing");
        scene.change([&] { bear->setPosition({ 1200.0f, 1500.0f }); });
        scene.sim.tick();
        expect(bear->getArmor() == armor, "and nothing far from both");
        (void)gate;

        const auto wolf = scene.unit("demon_wolfkin", { 700.0f, 1000.0f });
        const auto prey = scene.victim("human_trebuchet", { 780.0f, 1000.0f });
        scene.change([&] { wolf->attack(prey.get()); });
        expect(scene.within(3.0f, [&] { return prey->revealedTo() == TeamId::Player; }), "a wolfkin keeps its prey in sight");
    }

    // A save made at any moment goes on like the match it was made from.
    void testSavesGoOnTheSame() {
        const auto play = [](const int savedAt) {
            Scene scene;
            const auto archive = scene.own("demon_pact_archive");
            const auto gate = scene.building("demon_rift_gate", { 1200.0f, 1200.0f });
            scene.unit("demon_bearkin", { 1260.0f, 1160.0f });
            scene.hold(true);
            scene.waits({ "demon_lancer", "demon_riftbow", "demon_binder", "demon_eclipse", "demon_ashray", "demon_maw", "demon_chain" });
            for (int i = 0; i < 8; ++i) {
                scene.unit(i % 2 ? "human_recruit" : "human_javelineer",
                           { 1500.0f + 30.0f * static_cast<float>(i % 4), 1160.0f + 45.0f * static_cast<float>(i / 2) }, TeamId::Enemy);
            }
            for (int tick = 0; tick < 1200; ++tick) {
                if (tick == 5) {
                    scene.sim.select(archive->entityId());
                    for (const char* id : { "demon_chain", "demon_riftbow" }) scene.sim.send(command::TrainUnitCommand(-1, unitId(id)));
                }
                if (tick == 20 || tick == 860) scene.descend(*gate, { 1330.0f, 1200.0f });
                if (tick == 500) scene.hold(false);
                if (tick == 640) scene.hold(true);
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
        for (const int at : { 15, 40, 100, 112, 125, 150, 172, 200, 260, 330, 420, 530, 590, 700, 880, 960, 1000 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_demons";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_demons] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testTheThroneCallsThemIn();
    testDescent();
    testOnlyOnGroundInSight();
    testACalledOffDescent();
    testLittleRoom();
    testFoodIsCountedForAll();
    testPactsKeepNobodyAlive();
    testFirstMoments();
    testDash();
    testOmens();
    testFirstBlast();
    testBeastkin();
    testSavesGoOnTheSame();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_demons] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_demons] all checks passed\n";
    return 0;
}
