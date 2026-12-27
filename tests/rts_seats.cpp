// tests/rts_seats.cpp
//
// No place on the map is better than another (docs/01 chapter 8): a map turned by half a circle
// plays the same from both of its ends. Units come out of the side of a building that faces their
// rally point, and the AI builds towards the enemy, not towards one corner of the screen.

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::IGameElement;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::SimHarness;
    using rts::test::buildingId;
    using rts::test::unitId;
    using Production = rts::core::manager::ProductionSystem;
    namespace TeamId = rts::core::model::TeamId;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_seats] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::string text(const Vector2D& p) {
        return std::to_string(p.x) + ", " + std::to_string(p.y);
    }

    float distance(const Vector2D& a, const Vector2D& b) {
        return std::hypot(a.x - b.x, a.y - b.y);
    }

    Vector2D turnedAround(const Vector2D& offset) { return { -offset.x, -offset.y }; }
    Vector2D quarterTurn(const Vector2D& offset) { return { -offset.y, offset.x }; }

    constexpr int kTile = 16;
    std::filesystem::path g_dir;  // the maps

    // Writes a map and returns its path.
    std::string save(const std::string& name, const int width, const int height, const json& changes) {
        const json purse { { "gold", 400 }, { "wood", 300 } };
        json map { { "width", width }, { "height", height }, { "tileSize", kTile },
                   { "startResources", { { "player", purse }, { "enemy", purse } } },
                   { "buildings", json::array() }, { "units", json::array() },
                   { "resources", json::array() }, { "blockedTiles", json::array() } };
        map.update(changes);
        const auto path = (g_dir / name).string();
        std::ofstream(path) << map.dump();
        return path;
    }

    // Two halls in the corners and nothing else, unless `changes` says so. With 121 tiles the
    // middle of the map is the middle of a tile, where the barracks fit in.
    constexpr float kMiddle = 60.5f * kTile;
    std::string emptyMap(const int size = 121, json changes = json::object()) {
        const int far = size * kTile - 96;
        changes["buildings"] = json::array({ { { "type", "town_hall" }, { "team", "player" }, { "x", 96 }, { "y", 96 } },
                                             { { "type", "town_hall" }, { "team", "enemy" }, { "x", far }, { "y", far } } });
        return save("empty.json", size, size, changes);
    }

    // Every element of participant 2 is one of participant 1 turned around the middle of the map.
    std::string twoEnds(const int width, const int height, const bool startsBelow) {
        json buildings = json::array(), units = json::array(), resources = json::array();
        const float right = static_cast<float>(width * kTile);
        const float bottom = static_cast<float>(height * kTile);
        const auto addBoth = [&](json& list, const char* type, const float x, const float yFromEdge, const bool owned) {
            const float y = startsBelow ? bottom - yFromEdge : yFromEdge;
            for (const bool other : { false, true }) {
                json entry { { "type", type }, { "x", other ? right - x : x }, { "y", other ? bottom - y : y } };
                if (owned) entry["team"] = other ? "enemy" : "player";
                list.push_back(entry);
            }
        };
        addBoth(buildings, "town_hall", 448.0f, 448.0f, true);
        for (const float y : { 505.0f, 565.0f, 625.0f }) addBoth(units, "worker", 325.0f, y, true);
        for (const float along : { 288.0f, 400.0f, 512.0f, 624.0f }) {
            addBoth(resources, "gold", 216.0f, along, false);
            addBoth(resources, "wood", along, 216.0f, false);
        }
        return save("ends.json", width, height,
                    { { "buildings", buildings }, { "units", units }, { "resources", resources } });
    }

    // Two AI players do exactly the same until their armies meet, wherever they start.
    void testBothEndsPlayAlike(const std::string& what, const std::string& mapPath) {
        using rts::core::model::PlayerController;
        rts::core::app::MatchConfig config;
        config.mapPath = mapPath;
        config.recordReplay = false;
        for (const int id : { 1, 2 }) {
            config.players.push_back({ id, id, PlayerController::Ai, rts::core::model::defaultPlayerColor(id), false });
        }
        SimHarness sim(config);
        sim.tick(SimHarness::secondsToTicks(48.0f));  // two workers and the first soldier are out

        const auto lock = sim.world().acquireReadLock();
        const auto middle = Vector2D { static_cast<float>(sim.world().gridWidth() * kTile) * 0.5f,
                                       static_cast<float>(sim.world().gridHeight() * kTile) * 0.5f };
        const auto sideOf = [&](const int team) {
            std::vector<Vector2D> offsets;  // from the middle, units and then buildings, oldest first
            for (const auto& unit : sim.all<Unit>([team](const Unit& u) { return u.getTeamId() == team; })) {
                offsets.push_back({ unit->getPosition().x - middle.x, unit->getPosition().y - middle.y });
            }
            for (const auto& building : sim.all<Building>([team](const Building& b) { return b.getTeamId() == team; })) {
                offsets.push_back({ building->getPosition().x - middle.x, building->getPosition().y - middle.y });
            }
            return offsets;
        };
        const auto first = sideOf(1);
        const auto second = sideOf(2);
        expect(first.size() >= 9 && first.size() == second.size(),
               what + ": both have as many units and buildings, and some new ones (" +
               std::to_string(first.size()) + " and " + std::to_string(second.size()) + ")");
        for (std::size_t i = 0; i < std::min(first.size(), second.size()); ++i) {
            // Workers push each other, so rounding adds up to a few pixels in this time.
            expect(distance(first[i], turnedAround(second[i])) < 8.0f,
                   what + ": number " + std::to_string(i) + " stands at " + text(first[i]) +
                   " from the middle, the other one, turned around, at " + text(turnedAround(second[i])));
        }
    }

    // Where a unit trained in `building` comes out.
    Vector2D comesOutAt(SimHarness& sim, Building& building, const char* unit) {
        Production production;
        rts::core::manager::MovementSystem movement;
        const rts::core::manager::EconomySystem economy;
        const auto lock = sim.world().acquireWriteLock();
        production.registerBuildingSpawn(sim.world(), building);
        building.trainUnit(unitId(unit));
        for (int i = 0; i < 6000 && building.trainQueueSize() > 0; ++i) {
            building.tick(rts::core::sim::kFixedDeltaSeconds);
        }
        production.flushPendingSpawns(sim.world(), movement, economy);
        const auto unitOut = std::dynamic_pointer_cast<Unit>(sim.world().getElements().back());
        expect(unitOut && unitOut->typeId() == unitId(unit), std::string { unit } + " came out");
        return unitOut ? unitOut->getPosition() : Vector2D {};
    }

    std::shared_ptr<Building> addBuilding(SimHarness& sim, const char* id, const Vector2D& at, const int team = TeamId::Player) {
        const auto lock = sim.world().acquireWriteLock();
        auto building = std::make_shared<Building>(buildingId(id), at, team);
        sim.world().addElement(building);
        return building;
    }

    struct Trainer { const char* building; const char* unit; int mapTiles; };
    // Each on a map in whose middle it fits: a hall is four tiles wide, the others three. The
    // way out of a hall ends between two tiles, so there are two places equally near.
    constexpr std::array<Trainer, 3> kTrainers {{
        { "barracks", "warrior", 121 }, { "aviary", "pegasus", 121 }, { "town_hall", "worker", 120 }
    }};

    void testUnitsComeOutTowardsTheRally() {
        for (const Vector2D way : { Vector2D { 600.0f, 0.0f }, Vector2D { 600.0f, 600.0f }, Vector2D { 600.0f, 250.0f } }) {
            for (const auto& [building, unit, mapTiles] : kTrainers) {
                Vector2D rally = way;
                Vector2D expected {};
                for (int turn = 0; turn < 4; ++turn) {
                    SimHarness sim(emptyMap(mapTiles));
                    const float middle = static_cast<float>(mapTiles * kTile) * 0.5f;
                    const auto trainer = addBuilding(sim, building, { middle, middle });
                    trainer->setRally({ .point = { middle + rally.x, middle + rally.y } });
                    const float wall = trainer->bodyHalfExtents().x.toFloat();
                    const auto at = comesOutAt(sim, *trainer, unit);
                    const Vector2D offset { at.x - middle, at.y - middle };
                    const std::string what = std::string { unit } + " with its rally at " + text(rally);
                    const float along = (offset.x * rally.x + offset.y * rally.y) / std::hypot(rally.x, rally.y);
                    const float away = std::max(std::abs(offset.x), std::abs(offset.y));
                    expect(away > wall + 44.0f && away < wall + 80.0f, what + " comes out beside the wall (" + text(offset) + ")");
                    expect(along > 0.95f * std::hypot(offset.x, offset.y), what + " comes out on that side (" + text(offset) + ")");
                    if (turn == 0) expected = offset;
                    expect(distance(offset, expected) < 1.0f,
                           what + " comes out at " + text(offset) + ", the turned way of " + text(expected));
                    rally = quarterTurn(rally);
                    expected = quarterTurn(expected);
                }
            }
        }
    }

    void testWithoutARally() {
        for (const float x : { 488.0f, 1448.0f }) {
            for (const float y : { 488.0f, 1448.0f }) {
                SimHarness sim(emptyMap());
                const auto barracks = addBuilding(sim, "barracks", { x, y });
                const auto at = comesOutAt(sim, *barracks, "warrior");
                const Vector2D offset { at.x - x, at.y - y };
                expect(offset.x * (kMiddle - x) > 0.0f && offset.y * (kMiddle - y) > 0.0f &&
                       std::abs(std::abs(offset.x) - std::abs(offset.y)) < 1.0f,
                       "a warrior of the barracks at " + text({ x, y }) + " comes out towards the middle (" + text(offset) + ")");
            }
        }
        // Right in the middle there is no such side, and still they come out.
        SimHarness sim(emptyMap());
        const auto barracks = addBuilding(sim, "barracks", { kMiddle, kMiddle });
        expect(distance(comesOutAt(sim, *barracks, "warrior"), { kMiddle, kMiddle }) > 24.0f + 44.0f,
               "a warrior comes out of barracks in the middle");

        // Workers too, whatever lies around their hall.
        const Vector2D hallAt { 640.0f, 640.0f };
        SimHarness mine(emptyMap(120, { { "resources", json::array({
            { { "type", "gold" }, { "x", hallAt.x - 240.0f }, { "y", hallAt.y } } }) } }));
        const auto hall = addBuilding(mine, "town_hall", hallAt);
        const auto outside = comesOutAt(mine, *hall, "worker");
        expect(outside.x > hallAt.x + 40.0f && outside.y > hallAt.y + 40.0f,
               "a worker comes out towards the middle (" + text(outside) + ")");
    }

    // A river two tiles wide runs right beside the barracks, and the rally point is beyond it.
    void testNobodyComesOutBeyondARiver() {
        json river = json::array();
        for (int y = 0; y < 110; ++y) {
            for (const int x : { 59, 60 }) river.push_back({ x, y });  // 944 to 976
        }
        for (const auto& [building, unit, mapTiles] : kTrainers) {
            for (const float slope : { 0.0f, 300.0f, -300.0f }) {
                SimHarness sim(emptyMap(121, { { "blockedTiles", river } }));
                const auto barracks = addBuilding(sim, building, { 904.0f, 904.0f });
                barracks->setRally({ .point = { 1400.0f, 904.0f + slope } });
                const auto at = comesOutAt(sim, *barracks, unit);
                expect(at.x < 944.0f, std::string { unit } + " does not come out beyond the river (" + text(at) + ")");
            }
        }
    }

    // The AI puts up five buildings beside a hall whose front is in eight directions.
    void testBasesFaceTheFront() {
        using rts::core::manager::ConstructionSystem;
        const Vector2D hallAt { 960.0f, 960.0f };
        const std::array<const char*, 5> order { "barracks", "house", "archery", "house", "monastery" };
        const auto build = [&](const Vector2D& front) {
            SimHarness sim(emptyMap(120));
            addBuilding(sim, "town_hall", hallAt);
            const auto lock = sim.world().acquireWriteLock();
            auto worker = std::make_shared<Unit>(unitId("worker"));
            worker->setPosition({ hallAt.x + 100.0f, hallAt.y + 100.0f });
            worker->setTeamId(TeamId::Player);
            sim.world().addElement(worker);
            std::vector<Vector2D> sites;
            for (const char* id : order) {
                const auto* data = rts::core::data::DataRegistry::global().building(buildingId(id));
                const auto site = data ? ConstructionSystem::findBuildSiteNear(
                    sim.world(), hallAt, { hallAt.x + front.x, hallAt.y + front.y }, *data, *worker) : std::nullopt;
                if (!site) {
                    expect(false, std::string { "there is a place for the " } + id);
                    continue;
                }
                sim.world().addElement(std::make_shared<Building>(buildingId(id), *site, TeamId::Player));
                sites.push_back({ site->x - hallAt.x, site->y - hallAt.y });
            }
            return sites;
        };
        for (const Vector2D way : { Vector2D { 500.0f, 500.0f }, Vector2D { 500.0f, 0.0f }, Vector2D { 500.0f, 200.0f } }) {
            Vector2D front = way;
            auto expected = build(front);
            for (std::size_t i = 0; i < expected.size(); ++i) {
                expect(expected[i].x * front.x + expected[i].y * front.y > 0.0f,
                       "building " + std::to_string(i) + " stands on the side of the front (" + text(expected[i]) + ")");
            }
            for (int turn = 1; turn < 4; ++turn) {
                front = quarterTurn(front);
                const auto sites = build(front);
                expect(sites.size() == expected.size(), "as many buildings with the front at " + text(front));
                for (std::size_t i = 0; i < std::min(sites.size(), expected.size()); ++i) {
                    expected[i] = quarterTurn(expected[i]);
                    expect(distance(sites[i], expected[i]) < 1.0f,
                           "with the front at " + text(front) + " building " + std::to_string(i) + " stands at " +
                           text(sites[i]) + ", the turned way of " + text(expected[i]));
                }
            }
        }
    }

    // Six units go to one rally point, from four sides one after the other.
    void testRallySpotsTurnWithTheWay() {
        const Vector2D rally { 960.0f, 960.0f };
        const auto spotsFrom = [&](const Vector2D& start) {
            SimHarness sim(emptyMap(120));
            rts::core::manager::MovementSystem movement;
            const rts::core::manager::CollisionSystem collision;
            const auto lock = sim.world().acquireWriteLock();
            std::vector<std::shared_ptr<Unit>> units;
            for (int i = 0; i < 6; ++i) {
                auto unit = std::make_shared<Unit>(unitId("warrior"));
                unit->setPosition({ rally.x + start.x, rally.y + start.y });
                unit->setTeamId(TeamId::Player);
                sim.world().addElement(unit);
                units.push_back(unit);
                movement.issueRally(sim.world(), *unit, rally, false);
            }
            movement.update(sim.world(), rts::core::sim::kFixedDeltaSeconds, collision);
            std::vector<Vector2D> spots;
            for (const auto& unit : units) {
                expect(unit->getAction() == ActionType::Move, "the unit goes to the rally point");
                spots.push_back({ unit->finalTargetWorld().x - rally.x, unit->finalTargetWorld().y - rally.y });
            }
            return spots;
        };
        for (const Vector2D way : { Vector2D { -400.0f, -400.0f }, Vector2D { -400.0f, 0.0f }, Vector2D { -400.0f, -150.0f } }) {
            Vector2D start = way;
            auto expected = spotsFrom(start);
            for (int turn = 1; turn < 4; ++turn) {
                start = quarterTurn(start);
                const auto spots = spotsFrom(start);
                for (std::size_t i = 0; i < spots.size(); ++i) {
                    expected[i] = quarterTurn(expected[i]);
                    expect(distance(spots[i], expected[i]) < 1.0f,
                           "unit " + std::to_string(i) + " coming from " + text(start) + " stands at " + text(spots[i]) +
                           ", the turned way of " + text(expected[i]));
                }
            }
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_seats";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string { rts::core::data::DataRoot });

    testUnitsComeOutTowardsTheRally();
    testWithoutARally();
    testNobodyComesOutBeyondARiver();
    testBasesFaceTheFront();
    testRallySpotsTurnWithTheWay();
    // On a square map the halls stand on a diagonal, where two places are often equally near.
    testBothEndsPlayAlike("top left and bottom right", twoEnds(120, 120, false));
    testBothEndsPlayAlike("bottom left and top right", twoEnds(120, 120, true));
    testBothEndsPlayAlike("a wide map", twoEnds(150, 110, false));
    testBothEndsPlayAlike("a wide map from below", twoEnds(150, 110, true));

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_seats] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_seats] all checks passed\n";
    return 0;
}
