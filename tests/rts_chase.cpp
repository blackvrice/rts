// tests/rts_chase.cpp
//
// Attacking someone who walks away (docs/01 chapter 5): a faster unit catches up and strikes, a
// blow once begun lands, and nobody strikes more often than at a target that stands still.
// With the shipped data.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "core/command/LogicCommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::ActionType;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::SimHarness;
    using rts::test::unitId;
    using UnitPtr = std::shared_ptr<Unit>;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_chase] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::filesystem::path g_dir;  // the map and the save

    struct Field {
        SimHarness sim;

        Field() : sim([] {
            rts::core::app::MatchConfig config;
            config.mapPath = (g_dir / "empty.json").string();
            config.enemyAiPassive = true;
            config.recordReplay = false;
            config.saveDirectory = g_dir.string();
            return config;
        }()) {}

        UnitPtr add(const char* id, const float x, const float y, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto unit = std::make_shared<Unit>(unitId(id));
            unit->setPosition({ x, y });
            unit->setTeamId(team);
            sim.world().addElement(unit);
            return unit;
        }

        void order(const std::function<void()>& give) {
            const auto lock = sim.world().acquireWriteLock();
            give();
        }
    };

    float distance(const Unit& a, const Unit& b) {
        return std::hypot(a.getPosition().x - b.getPosition().x, a.getPosition().y - b.getPosition().y);
    }

    // From center to center; the target's body counts.
    float reach(const Unit& attacker, const Unit& target) {
        return attacker.getAttackRange() + target.getCollisionRadius();
    }

    bool windsUp(const Unit& unit) {
        const auto swing = unit.swing();
        return swing && !swing->landed;
    }

    // One unit goes after another that walks away, or stands there. The victim never dies.
    struct Chase {
        Field field;
        UnitPtr hunter, prey;

        // In every tick the older unit moves first, so both orders matter.
        Chase(const char* hunterId, const char* preyId, const float gap, const bool walks, const bool hunterFirst) {
            const auto addHunter = [&] { hunter = field.add(hunterId, 400.0f, 1000.0f); };
            if (hunterFirst) addHunter();
            prey = field.add(preyId, 400.0f + gap, 1000.0f, TeamId::Enemy);
            if (!hunterFirst) addHunter();
            field.order([&] {
                if (walks) prey->moveTo({ 3000.0f, 1000.0f });
                else prey->holdPosition();
                hunter->attack(prey.get());
            });
        }

        // The ticks in which it was hit.
        std::vector<int> hits(const int ticksToRun) {
            std::vector<int> ticks;
            for (int i = 0; i < ticksToRun; ++i) {
                field.sim.tick();
                const auto lock = field.sim.world().acquireWriteLock();
                if (prey->getHp() < prey->getMaxHp()) ticks.push_back(i);
                prey->setHp(prey->getMaxHp());
                hunter->setHp(hunter->getMaxHp());
            }
            return ticks;
        }
    };

    std::string named(const char* hunter, const char* prey, const bool hunterFirst) {
        return std::string(hunter) + " after " + prey + (hunterFirst ? " (moves first)" : " (moves second)");
    }

    void testFasterUnitCatchesUp() {
        constexpr std::pair<const char*, const char*> kChases[] = {
            { "cavalry", "orc_worker" }, { "orc_wolf", "worker" }, { "pegasus", "orc_worker" },
            { "orc_vulture", "worker" }, { "cavalry", "orc_warrior" }, { "orc_wolf", "archer" },
        };
        for (const auto& [hunter, prey] : kChases) {
            for (const bool first : { true, false }) {
                const auto hits = Chase(hunter, prey, 400.0f, true, first).hits(SimHarness::secondsToTicks(12.0f));
                expect(hits.size() >= 5, named(hunter, prey, first) + ": " + std::to_string(hits.size()) + " hits in 12 s");
            }
        }
    }

    // This one goes on after everyone else has moved, so the hunter is in weapon range only between
    // its own step and the next one of the prey.
    void testStrikesOneThatNeverStops() {
        for (const bool first : { true, false }) {
            Chase chase("cavalry", "orc_worker", 200.0f, false, first);
            int hits = 0;
            for (int i = 0; i < SimHarness::secondsToTicks(8.0f); ++i) {
                hits += static_cast<int>(chase.hits(1).size());
                chase.field.order([&] {
                    const Vector2D at = chase.prey->getPosition();
                    chase.prey->setPosition({ at.x + chase.prey->getMoveSpeed() * rts::core::sim::kFixedDeltaSeconds, at.y });
                });
            }
            expect(hits >= 5, named("cavalry", "a worker that never stops", first) + ": " + std::to_string(hits) + " hits in 8 s");
        }
    }

    // The recovery goes on while it runs, but it is not cut short either.
    void testStrikesNoMoreOftenThanUsual() {
        for (const char* hunter : { "cavalry", "warrior", "pegasus", "archer" }) {
            const auto gaps = [&](const bool walks) {
                const auto hits = Chase(hunter, "orc_worker", 90.0f, walks, true).hits(SimHarness::secondsToTicks(8.0f));
                int least = 1000, most = 0;
                for (std::size_t i = 1; i < hits.size(); ++i) {
                    least = std::min(least, hits[i] - hits[i - 1]);
                    most = std::max(most, hits[i] - hits[i - 1]);
                }
                return std::pair { least, most };
            };
            const int usual = gaps(false).first;
            const auto [least, most] = gaps(true);
            // The shot at one who runs is a little longer under way.
            expect(least >= usual && least < 1000,
                   std::string(hunter) + " strikes a runaway every " + std::to_string(least) +
                   " ticks, one that stands every " + std::to_string(usual));
            if (std::string(hunter) == "cavalry") {
                expect(most <= usual * 3 / 2, "and the faster one loses little time (" + std::to_string(most) + " ticks)");
            }
        }
    }

    // Retreating stays possible: a faster unit takes the blows at hand and is gone.
    void testFasterUnitGetsAway() {
        for (const auto& [hunter, prey] : { std::pair { "warrior", "orc_wolf" }, { "orc_champion", "cavalry" },
                                            { "archer", "orc_wolf" }, { "orc_vulture", "pegasus" } }) {
            for (const bool first : { true, false }) {
                const auto hits = Chase(hunter, prey, 80.0f, true, first).hits(SimHarness::secondsToTicks(10.0f));
                expect(!hits.empty() && hits.size() <= 4 && hits.back() < SimHarness::secondsToTicks(5.0f),
                       named(hunter, prey, first) + ": " + std::to_string(hits.size()) + " hits, then it is away");
            }
        }
    }

    // A retreat on foot gets away from anyone who is not faster.
    void testNobodyElseCatchesUp() {
        for (const auto& [hunter, prey] : { std::pair { "orc_warrior", "warrior" }, { "warrior", "archer" },
                                            { "orc_champion", "orc_warrior" }, { "orc_shaman", "priest" } }) {
            for (const bool first : { true, false }) {
                const auto hits = Chase(hunter, prey, 400.0f, true, first).hits(SimHarness::secondsToTicks(15.0f));
                expect(hits.empty(), named(hunter, prey, first) + ": " + std::to_string(hits.size()) + " hits in 15 s");
            }
        }
    }

    // The target gets out of weapon range in the middle of the wind-up, by `beyond` pixels.
    void testBlowOnceBegunLands() {
        for (const bool holds : { false, true }) {
            for (const float beyond : { 60.0f, 70.0f }) {
                Field field;
                const auto warrior = field.add("warrior", 1000.0f, 1000.0f);
                const auto prey = field.add("orc_worker", 1080.0f, 1000.0f, TeamId::Enemy);
                field.order([&] { holds ? warrior->holdPosition() : warrior->attack(prey.get()); });
                const bool began = field.sim.tickUntil([&] { return windsUp(*warrior); }, 30);
                field.sim.tick(2);
                field.order([&] { prey->setPosition({ 1000.0f + reach(*warrior, *prey) + beyond, 1000.0f }); });
                const Vector2D spot = warrior->getPosition();
                field.sim.tick(3);
                const bool goesOn = windsUp(*warrior);
                const bool stays = distance(*warrior, *prey) == reach(*warrior, *prey) + beyond &&
                                   warrior->getPosition().x == spot.x;
                field.sim.tick(SimHarness::secondsToTicks(warrior->getAttackCooldown() * 0.35f));
                const bool hit = prey->getHp() < prey->getMaxHp();
                const std::string who = holds ? "a warrior on hold" : "a warrior";
                if (beyond < 64.0f) {
                    expect(began && goesOn && stays && hit, who + " finishes its blow from where it stands");
                } else {
                    expect(began && !goesOn && !hit && stays == holds, who + " lets go of one that got too far");
                }
            }
        }
    }

    // The blow shows although the unit runs on in the tick after it, and then it is seen running.
    void testTheBlowIsSeen() {
        Chase chase("orc_warrior", "worker", 90.0f, true, true);
        rts::core::viewmodel::UnitViewModel view(chase.hunter);
        const auto& strike = *rts::core::data::DataRegistry::global().sprite("unit.orc_warrior.blue.attack");
        float hp = chase.prey->getHp();
        int sinceBlow = -1, blowSeen = 0, runSeen = 0;
        for (std::uint64_t tick = 1; tick <= 60 && sinceBlow < 12; ++tick) {
            chase.field.sim.tick();
            const auto lock = chase.field.sim.world().acquireReadLock();
            view.update({ .tick = tick, .tickAlpha = 0.5f });
            rts::core::render::RenderQueue queue;
            view.buildRenderCommands(queue);
            if (sinceBlow >= 0 || chase.prey->getHp() < hp) ++sinceBlow;
            hp = chase.prey->getHp();
            for (const auto& item : queue.commands()) {
                const auto* sprite = std::get_if<rts::core::render::DrawSprite>(&item.data);
                if (!sprite || sinceBlow < 0) continue;
                if (sprite->texturePath == strike.texture && sprite->frame >= strike.hitFrame) ++blowSeen;
                else ++runSeen;
            }
        }
        expect(blowSeen >= 5 && blowSeen <= 7 && runSeen >= 5,
               "the axe comes down for " + std::to_string(blowSeen) + " ticks, then the legs run for " + std::to_string(runSeen));
    }

    // Two groups in the middle of a chase, saved and loaded.
    void testSavedDuringTheChase() {
        for (const float seconds : { 2.0f, 4.1f, 5.3f }) {
            Field field;
            std::vector<UnitPtr> hunters, prey;
            for (int i = 0; i < 5; ++i) {
                const float y = 900.0f + 64.0f * static_cast<float>(i);
                hunters.push_back(field.add(i % 2 ? "cavalry" : "pegasus", 500.0f, y));
                prey.push_back(field.add("orc_warrior", 800.0f, y, TeamId::Enemy));
            }
            field.order([&] {
                for (std::size_t i = 0; i < prey.size(); ++i) {
                    prey[i]->moveTo({ 3000.0f, prey[i]->getPosition().y });
                    hunters[i]->attack(prey[i].get());
                }
            });
            field.sim.tick(SimHarness::secondsToTicks(seconds));
            field.sim.send(command::SaveGameCommand());
            Field loaded;
            loaded.sim.send(command::LoadGameCommand());
            bool same = loaded.sim.worldHash() == field.sim.worldHash();
            const auto hpOf = [&] {
                float hp = 0.0f;
                for (const auto& unit : prey) hp += unit->getHp();
                return hp;
            };
            const float before = hpOf();
            for (int i = 0; i < 240 && same; ++i) {
                field.sim.tick();
                loaded.sim.tick();
                same = field.sim.worldHash() == loaded.sim.worldHash();
            }
            expect(same, "a chase goes on the same after a load (saved after " + std::to_string(seconds) + " s)");
            expect(hpOf() < before, "with blows after the save");
        }
    }
}

int main() {
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string(rts::core::data::DataRoot));
    rts::test::loadOldHumans();
    g_dir = std::filesystem::temp_directory_path() / "rts_chase";
    std::filesystem::create_directories(g_dir);
    std::ofstream(g_dir / "empty.json") << R"({ "width": 100, "height": 60, "tileSize": 32, "resources": [],
        "buildings": [ { "type": "town_hall", "team": "player", "x": 200, "y": 1700 },
                       { "type": "town_hall", "team": "enemy", "x": 3000, "y": 200 } ],
        "units": [] })";

    testFasterUnitCatchesUp();
    testStrikesOneThatNeverStops();
    testStrikesNoMoreOftenThanUsual();
    testFasterUnitGetsAway();
    testNobodyElseCatchesUp();
    testBlowOnceBegunLands();
    testTheBlowIsSeen();
    testSavedDuringTheChase();

    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    if (g_failures == 0) {
        std::cout << "[rts_chase] all checks passed\n";
        return 0;
    }
    std::cerr << "[rts_chase] " << g_failures << " check(s) failed\n";
    return 1;
}
