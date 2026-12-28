// tests/rts_ai.cpp
//
// Soldiers of an AI player carry out the order they got (docs/01 chapter 9). Only a few units find
// their way per tick, so the others stand idle with an order for a moment. The AI must not take
// them for units without one and call them back.
// And it turns what it has into soldiers: no building stands empty while there is money, and mana
// that is left over goes into those who take the most of it.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::model::ActionType;
    using rts::core::model::PlayerController;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::SimHarness;
    using rts::test::buildingId;
    using rts::test::unitId;

    constexpr int kTile = 16;
    constexpr int kSize = 120;  // tiles
    const Vector2D kHome { 320.0f, 320.0f };
    const Vector2D kFar { 1600.0f, 1600.0f };

    int g_failures = 0;
    std::filesystem::path g_dir;  // the maps

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_ai] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    float distance(const Vector2D& a, const Vector2D& b) {
        return std::hypot(a.x - b.x, a.y - b.y);
    }

    json at(const char* type, const char* team, const Vector2D& position) {
        return { { "type", type }, { "team", team }, { "x", position.x }, { "y", position.y } };
    }

    // `count` warriors in rows of five, all on the side of the hall that faces the enemy.
    void addSoldiers(json& units, const char* team, const Vector2D& hall, const int count) {
        const float towards = hall.x < kFar.x / 2 ? 1.0f : -1.0f;
        for (int i = 0; i < count; ++i) {
            const Vector2D offset { -100.0f + 60.0f * static_cast<float>(i % 5),
                                    110.0f + 60.0f * static_cast<float>(i / 5) };
            units.push_back(at("warrior", team, { hall.x + towards * offset.x, hall.y + towards * offset.y }));
        }
    }

    // A hall in two corners. Participant 1 is always an AI player.
    rts::core::app::MatchConfig match(const json& units, const json& moreBuildings, const PlayerController second,
                                      const int gold = 1500, const int mana = 500) {
        json buildings = json::array({ at("town_hall", "player", kHome), at("town_hall", "enemy", kFar) });
        buildings.insert(buildings.end(), moreBuildings.begin(), moreBuildings.end());
        const json map { { "width", kSize }, { "height", kSize }, { "tileSize", kTile },
                         { "startResources", { { "player", { { "gold", gold }, { "mana", mana } } } } }, { "buildings", buildings }, { "units", units },
                         { "resources", json::array() }, { "blockedTiles", json::array() } };
        const auto path = (g_dir / "ai.json").string();
        std::ofstream(path) << map.dump();

        rts::core::app::MatchConfig config;
        config.mapPath = path;
        config.recordReplay = false;
        for (const int id : { 1, 2 }) {
            config.players.push_back({ id, id, id == 1 ? PlayerController::Ai : second,
                                       rts::core::model::defaultPlayerColor(id), false });
        }
        return config;
    }

    bool attacks(const Unit& unit, const Vector2D& hall) {
        return unit.isAttackMoveActive() && distance(unit.attackMoveTarget(), hall) < 250.0f;
    }

    // More soldiers than find their way in one tick, of both participants.
    void testTheWholeWaveLeaves() {
        for (const int count : { 10, 30 }) {
            json units = json::array();
            addSoldiers(units, "player", kHome, count);
            addSoldiers(units, "enemy", kFar, count);
            SimHarness sim(match(units, json::array(), PlayerController::Ai));
            sim.tick(20);  // 60 soldiers, 6 per tick, and some to spare
            const auto lock = sim.world().acquireReadLock();
            for (const int player : { 1, 2 }) {
                int leaving = 0;
                for (const auto& soldier : sim.units(player, unitId("warrior"))) {
                    leaving += attacks(*soldier, player == 1 ? kFar : kHome) ? 1 : 0;
                }
                expect(leaving == count, std::to_string(leaving) + " of " + std::to_string(count) +
                       " soldiers of player " + std::to_string(player) + " attack the enemy hall");
                int orders = 0;
                for (const auto& event : rts::core::world::feedbackEvents(sim.world())) {
                    orders += event.cue == rts::core::world::SoundCue::AttackOrder &&
                              distance(event.position, player == 1 ? kFar : kHome) < 1.0f ? 1 : 0;
                }
                expect(orders == 1, "player " + std::to_string(player) + " orders its " + std::to_string(count) +
                       " soldiers to attack once, not " + std::to_string(orders) + " times");
            }
        }
    }

    // Two houses on the way are pulled down, and each time the wave goes on without turning round.
    // Meanwhile new soldiers come out of the barracks and gather for the next wave.
    void testTheWaveGoesOnAfterAFight() {
        json units = json::array();
        addSoldiers(units, "player", kHome, 10);
        const json buildings = json::array({ at("house", "enemy", { 900.0f, 900.0f }),
                                             at("house", "enemy", { 1200.0f, 1200.0f }),
                                             at("barracks", "player", { 320.0f, 640.0f }),
                                             at("house", "player", { 640.0f, 200.0f }) });  // food for more soldiers
        SimHarness sim(match(units, buildings, PlayerController::Human));
        std::vector<std::shared_ptr<Unit>> wave;
        {
            const auto lock = sim.world().acquireReadLock();
            wave = sim.units(1, unitId("warrior"));
        }
        int turnedRound = 0;
        const bool arrived = sim.tickUntil([&] {
            int there = 0;
            for (const auto& soldier : wave) {
                turnedRound += soldier->getAction() == ActionType::Move && !soldier->isAttackMoveActive() ? 1 : 0;
                there += distance(soldier->getPosition(), kFar) < 400.0f ? 1 : 0;
            }
            return there == 10;
        }, SimHarness::secondsToTicks(60.0f));

        const auto lock = sim.world().acquireReadLock();
        const auto army = sim.all<Unit>([](const Unit& unit) { return unit.getTeamId() == 1 && unit.countsAsArmy(); });
        expect(sim.buildings(2, buildingId("house")).empty(), "the wave pulls down the houses on its way");
        expect(army.size() > wave.size(), "the barracks train soldiers meanwhile");
        expect(turnedRound == 0, "no soldier of the wave is called back");
        expect(arrived, "all ten soldiers reach the enemy hall within a minute");
    }

    // Those who are too few for a wave still gather at the rally point.
    void testTooFewSoldiersGather() {
        json units = json::array();
        addSoldiers(units, "player", kHome, 4);
        SimHarness sim(match(units, json::array(), PlayerController::Human));
        sim.tick(SimHarness::secondsToTicks(15.0f));
        const auto lock = sim.world().acquireReadLock();
        // 35 % of the way from one hall to the other
        const Vector2D rally { kHome.x + 0.35f * (kFar.x - kHome.x), kHome.y + 0.35f * (kFar.y - kHome.y) };
        for (const auto& soldier : sim.units(1, unitId("warrior"))) {
            expect(distance(soldier->getPosition(), rally) < 300.0f && !soldier->isAttackMoveActive(),
                   "a soldier waits " + std::to_string(distance(soldier->getPosition(), rally)) + " px from the rally point");
        }
    }

    // Buildings of participant 1 around its hall, with enough houses for what they train.
    json baseWith(const std::vector<const char*>& buildings) {
        json all = json::array({ at("house", "player", { 640.0f, 200.0f }), at("house", "player", { 760.0f, 200.0f }),
                                 at("house", "player", { 880.0f, 200.0f }) });
        float y = 640.0f;
        for (const auto* building : buildings) {
            all.push_back(at(building, "player", { 320.0f, y }));
            y += 220.0f;
        }
        return all;
    }

    json sixWorkers() {
        json units = json::array();
        for (int i = 0; i < 6; ++i) units.push_back(at("worker", "player", { 160.0f, 260.0f + 50.0f * static_cast<float>(i) }));
        return units;
    }

    // A warrior takes 9 s and the AI looks after its buildings every 5 s.
    void testBarracksNeverStandEmpty() {
        SimHarness sim(match(sixWorkers(), baseWith({ "barracks" }), PlayerController::Human, 5000, 3000));
        sim.tick(SimHarness::secondsToTicks(6.0f));  // it has seen them by then
        const auto first = sim.buildings(1, buildingId("barracks")).front();
        int empty = 0;
        int most = 0;
        for (int tick = 0; tick < SimHarness::secondsToTicks(45.0f); ++tick) {
            sim.tick();
            const auto lock = sim.world().acquireReadLock();
            for (const auto& barracks : sim.buildings(1, buildingId("barracks"))) {
                if (barracks != first) continue;  // the second one it puts up starts empty
                empty += barracks->trainQueueSize() == 0 ? 1 : 0;
                most = std::max(most, barracks->trainQueueSize());
            }
        }
        expect(empty == 0, "the barracks stand empty for " + std::to_string(empty) + " of 1350 ticks");
        expect(most == 2, "it pays for one soldier ahead, not for " + std::to_string(most - 1));
    }

    // Archers take 30 mana and cavalry 20, but archers cost less than half the gold.
    void testSpareManaBecomesArchers() {
        const auto lead = [](const int gold, const int mana) {
            SimHarness sim(match(sixWorkers(), baseWith({ "archery" }), PlayerController::Human, gold, mana));
            sim.tick(SimHarness::secondsToTicks(75.0f));
            const auto lock = sim.world().acquireReadLock();
            return static_cast<int>(sim.units(1, unitId("archer")).size()) -
                   static_cast<int>(sim.units(1, unitId("cavalry")).size());
        };
        const int usual = lead(5000, 1000);
        const int spare = lead(1000, 5000);
        expect(std::abs(usual) <= 1, "as many archers as cavalry with gold in hand (" + std::to_string(usual) + ")");
        expect(spare >= 1 && spare <= 3 && spare > usual,
               "a few archers more with mana to spare (" + std::to_string(spare) + "), but not archers alone");
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_ai";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string { rts::core::data::DataRoot });
    rts::test::loadOldHumans();

    testTheWholeWaveLeaves();
    testTheWaveGoesOnAfterAFight();
    testTooFewSoldiersGather();
    testBarracksNeverStandEmpty();
    testSpareManaBecomesArchers();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_ai] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_ai] all checks passed\n";
    return 0;
}
