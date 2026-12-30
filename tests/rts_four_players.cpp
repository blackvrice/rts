// tests/rts_four_players.cpp
//
// Matches on a map with four places: the pinwheel plateau is the same from every corner, an army
// gets out of each main base and across the map, and the places can be played as a free-for-all, as
// two against two, or as a duel with two of them empty. Which of these it is has to survive a save, a
// restart and a replay.

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <process.h>

#include "core/app/MatchMode.hpp"
#include "core/map/MapData.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "sim/SimHarness.hpp"

namespace {
    namespace command = rts::core::command;
    using rts::core::app::MatchConfig;
    using rts::core::app::MatchMode;
    using rts::core::map::MapData;
    using rts::core::model::PlayerController;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::SimHarness;

    const std::string kMap = std::string { rts::core::data::DataRoot } + "/maps/pinwheel.tmx";
    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_four_players] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    using Cells = std::set<std::pair<int, int>>;

    // The fewest steps from cell to cell for something round that is `2 * room + 1` cells wide. -1: no way.
    int stepsBetween(const MapData& map, const Cells& taken, const std::pair<int, int> from, const std::pair<int, int> to, const int room) {
        const auto isFree = [&](const int x, const int y) {
            if (x < room || y < room || x >= map.width - room || y >= map.height - room) return false;
            for (int dy = -room; dy <= room; ++dy) {
                for (int dx = -room; dx <= room; ++dx) {
                    if (dx * dx + dy * dy <= room * room && taken.contains({ x + dx, y + dy })) return false;
                }
            }
            return true;
        };
        std::map<std::pair<int, int>, int> far { { from, 0 } };
        std::deque line { from };
        while (!line.empty()) {
            const auto at = line.front();
            line.pop_front();
            if (at == to) return far[at];
            for (const auto& [dx, dy] : { std::pair { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) {
                const std::pair next { at.first + dx, at.second + dy };
                if (!far.contains(next) && isFree(next.first, next.second)) {
                    far[next] = far[at] + 1;
                    line.push_back(next);
                }
            }
        }
        return -1;
    }

    // Turned by a quarter circle the map is the same map.
    void testEveryCornerIsTheSame() {
        const auto map = rts::core::map::loadMap(kMap);
        expect(map.width == 256 && map.height == 256 && map.playerIds() == std::vector<int> { 1, 2, 3, 4 }, "a square map for four");
        Cells blocked;
        for (const auto& cell : map.blockedTiles) blocked.emplace(cell.x, cell.y);
        expect(!blocked.empty() && std::ranges::all_of(blocked, [&](const auto& cell) {
            return blocked.contains({ map.height - 1 - cell.second, cell.first });
        }), "the same cells are blocked in every corner");

        const auto levelAt = [&](const int x, const int y) { return map.levels[static_cast<std::size_t>(y) * map.width + x]; };
        bool sameHills = map.levels.size() == static_cast<std::size_t>(map.width) * map.height;
        for (int y = 0; sameHills && y < map.height; ++y) {
            for (int x = 0; x < map.width; ++x) sameHills = sameHills && levelAt(x, y) == levelAt(map.height - 1 - y, x);
        }
        expect(sameHills && std::ranges::contains(map.levels, rts::core::map::Level::Ramp), "and the same are high");

        const float side = static_cast<float>(map.width) * map.tileSize;
        const auto turned = [side](const Vector2D& p) { return std::pair { side - p.y, p.x }; };
        std::set<std::tuple<int, float, float>> resources;
        for (const auto& r : map.resources) resources.emplace(static_cast<int>(r.type), r.position.x, r.position.y);
        expect(resources.size() == map.resources.size() && std::ranges::all_of(map.resources, [&](const auto& r) {
            const auto [x, y] = turned(r.position);
            return resources.contains({ static_cast<int>(r.type), x, y });
        }), "so are gold and mana");

        // Clockwise from the top left. The first two players sit across from each other.
        constexpr int kClockwise[] = { 3, 2, 4, 1 };
        const auto ownedBy = [](const auto& list, const int player) {
            std::set<std::pair<float, float>> places;
            for (const auto& each : list) if (each.teamId == player && each.role) places.emplace(each.position.x, each.position.y);
            return places;
        };
        Cells taken = blocked;
        for (const auto& r : map.resources) {
            const int x = static_cast<int>(r.position.x / map.tileSize), y = static_cast<int>(r.position.y / map.tileSize);
            taken.insert({ { x, y }, { x - 1, y }, { x, y - 1 }, { x - 1, y - 1 } });
        }
        std::set<int> walks;
        for (int i = 0; i < 4; ++i) {
            const int player = kClockwise[i], next = kClockwise[(i + 1) % 4];
            const auto turnAll = [&](const auto& places) {
                std::set<std::pair<float, float>> result;
                for (const auto& [x, y] : places) result.insert(turned({ x, y }));
                return result;
            };
            const auto halls = ownedBy(map.buildings, player), workers = ownedBy(map.units, player);
            expect(halls.size() == 1 && workers.size() == 4, "player " + std::to_string(player) + " has a hall and four workers");
            expect(turnAll(halls) == ownedBy(map.buildings, next) && turnAll(workers) == ownedBy(map.units, next),
                   "player " + std::to_string(next) + " starts like player " + std::to_string(player));
            expect(map.startResourcesFor(player).gold == 500 && map.startResourcesFor(player).mana == 0, "with the same purse");
            if (halls.empty() || ownedBy(map.buildings, next).empty()) continue;
            const auto cellOf = [&](const std::pair<float, float>& p) {
                return std::pair { static_cast<int>(p.first / map.tileSize), static_cast<int>(p.second / map.tileSize) };
            };
            // Eleven cells: two of the widest units side by side, with room to spare.
            walks.insert(stepsBetween(map, taken, cellOf(*halls.begin()), cellOf(*ownedBy(map.buildings, next).begin()), 5));
        }
        // A corner of cells becomes another corner of its cell when it turns, so a few steps are lost.
        expect(!walks.contains(-1) && *walks.rbegin() - *walks.begin() <= 4,
               "all neighbours are equally far: " + std::to_string(*walks.begin()) + " to " + std::to_string(*walks.rbegin()));
    }

    MatchConfig matchOf(const MatchMode mode, const bool computersOnly = false) {
        MatchConfig config;
        config.mapPath = kMap;
        config.recordReplay = false;
        config.alliances = rts::core::app::alliancesFor(mode, { 1, 2, 3, 4 });
        if (computersOnly) {
            for (const int id : { 1, 2, 3, 4 }) {
                config.players.push_back({ id, id, PlayerController::Ai, rts::core::model::defaultPlayerColor(id), false });
            }
        }
        return config;
    }

    // Player -> alliance, of those who take part.
    std::map<int, int> alliancesOf(SimHarness& sim) {
        const auto lock = sim.world().acquireReadLock();
        std::map<int, int> alliances;
        for (const auto& slot : sim.world().players()) alliances[slot.id] = slot.alliance;
        return alliances;
    }
    std::set<int> owners(SimHarness& sim) {
        const auto lock = sim.world().acquireReadLock();
        std::set<int> result;
        for (const auto& unit : sim.all<Unit>()) result.insert(unit->getTeamId());
        for (const auto& building : sim.all<rts::core::model::Building>()) result.insert(building->getTeamId());
        return result;
    }

    // Twenty soldiers leave each corner and cross the map to the mouth of the base across from it.
    void testAnArmyGetsThrough() {
        const Vector2D start { 36.0f * 16.0f, 220.0f * 16.0f };  // the hall of player 1
        const float side = 256.0f * 16.0f;
        for (int turn = 0; turn < 4; ++turn) {
            const auto turned = [&](Vector2D p) {
                for (int i = 0; i < turn; ++i) p = { side - p.y, p.x };
                return p;
            };
            auto config = matchOf(MatchMode::Duel);
            config.enemyAiPassive = true;
            SimHarness sim(config);
            {
                const auto lock = sim.world().acquireWriteLock();
                for (int i = 0; i < 20; ++i) {
                    auto soldier = std::make_shared<Unit>(rts::test::unitId("human_shield"));
                    soldier->setPosition(turned({ start.x + 110.0f + 64.0f * static_cast<float>(i % 5), start.y - 60.0f + 64.0f * static_cast<float>(i / 5) }));
                    soldier->setTeamId(1);
                    sim.world().addElement(soldier);
                }
            }
            // The mouth of the second base across the map, as seen from the corner of player 1.
            const auto goal = turned({ (256.0f - 85.0f) * 16.0f, (256.0f - 150.0f) * 16.0f });
            sim.tick();
            sim.send(command::SelectArmyCommand());
            sim.send(command::MoveCommand(goal));
            const auto arrived = [&] {
                const auto soldiers = sim.units(1, rts::test::unitId("human_shield"));
                return std::ranges::count_if(soldiers, [&](const auto& unit) {
                    return std::hypot(unit->getPosition().x - goal.x, unit->getPosition().y - goal.y) < 400.0f;
                });
            };
            const bool all = sim.tickUntil([&] { return arrived() == 20; }, SimHarness::secondsToTicks(90.0f));
            const auto lock = sim.world().acquireReadLock();
            expect(all, "corner " + std::to_string(turn) + ": " + std::to_string(arrived()) + " of 20 soldiers get across");
        }
    }

    void testWhoPlays() {
        const auto map = [](const MatchMode mode) { return rts::core::app::alliancesFor(mode, { 1, 2, 3, 4 }); };
        expect(map(MatchMode::Teams) == std::map<int, int> { { 1, 1 }, { 2, 2 }, { 3, 1 }, { 4, 2 } }, "two against two");
        expect(map(MatchMode::Duel) == std::map<int, int> { { 1, 1 }, { 2, 2 }, { 3, 0 }, { 4, 0 } }, "one against one");
        for (const auto& [mode, id] : rts::core::app::kMatchModes) {
            expect(rts::core::app::alliancesFor(mode, { 1, 2 }).empty(), "nothing to choose for two");
            expect(rts::core::app::matchModeById(id) == mode && rts::core::app::matchModeId(mode) == id, "a mode and its id");
        }

        SimHarness all(matchOf(MatchMode::FreeForAll));
        expect(alliancesOf(all) == map(MatchMode::FreeForAll) && owners(all) == std::set { 1, 2, 3, 4 }, "everybody for himself");
        SimHarness teams(matchOf(MatchMode::Teams));
        expect(alliancesOf(teams) == map(MatchMode::Teams) && owners(teams) == std::set { 1, 2, 3, 4 }, "teams");
        {
            const auto lock = teams.world().acquireReadLock();
            expect(teams.world().areAllies(1, 3) && teams.world().areAllies(2, 4) && teams.world().areEnemies(1, 4), "neighbours are allies");
            expect(!teams.world().isAiControlled(1) && teams.world().isAiControlled(3), "the ally is a computer");
        }
        SimHarness duel(matchOf(MatchMode::Duel));
        expect(alliancesOf(duel) == std::map<int, int> { { 1, 1 }, { 2, 2 } } && owners(duel) == std::set { 1, 2 }, "two places stay empty");

        // Whoever loses the hall is out, and the match ends with the last enemy.
        const auto destroyHall = [](SimHarness& sim, const int player) {
            {
                const auto lock = sim.world().acquireWriteLock();
                const auto hall = rts::core::manager::queries::findMainBuilding(sim.world(), player);
                hall->takeDamage(hall->getMaxHp() * 2.0f, nullptr);
            }
            sim.tick();
        };
        using rts::core::world::GameResult;
        destroyHall(duel, 2);
        expect(duel.world().gameResult() == GameResult::Victory, "a duel is won with one hall");
        destroyHall(teams, 1);
        destroyHall(teams, 2);
        expect(teams.world().gameResult() == GameResult::InProgress, "the allies play on");
        destroyHall(teams, 4);
        expect(teams.world().gameResult() == GameResult::Victory, "and win for both");
    }

    // The match stays what it was when it is saved, played again or shown again.
    void testTheModeIsKept() {
        const auto folder = std::filesystem::temp_directory_path() / ("rts_four_players_" + std::to_string(_getpid()));
        std::filesystem::create_directories(folder);
        for (const auto mode : { MatchMode::FreeForAll, MatchMode::Teams, MatchMode::Duel }) {
            const std::string name { rts::core::app::matchModeId(mode) };
            auto config = matchOf(mode);
            config.saveDirectory = folder.string();
            SimHarness sim(config);
            const auto expected = alliancesOf(sim);
            const auto fresh = sim.worldHash();
            sim.send(command::ToggleRecordCommand());
            expect(alliancesOf(sim) == expected && sim.worldHash() == fresh, name + " is played again as it was");
            sim.tick(300);
            const auto later = sim.worldHash();
            sim.send(command::SaveGameCommand());
            sim.send(command::ToggleRecordCommand());
            // The ids of the elements go on from the match before, so this is not the hash of a new one.
            sim.send(command::RestartCommand());
            const auto again = sim.worldHash();
            expect(alliancesOf(sim) == expected, name + " after a restart");

            // Somebody who last played another mode.
            auto other = matchOf(mode == MatchMode::Teams ? MatchMode::Duel : MatchMode::Teams);
            other.saveDirectory = folder.string();
            SimHarness viewer(other);
            viewer.send(command::PlayReplayCommand());
            expect(alliancesOf(viewer) == expected, name + " in the replay");
            viewer.tick(300);
            expect(viewer.worldHash() == later, name + ": the replay is the match");

            SimHarness loaded(other);
            loaded.send(command::LoadGameCommand());
            expect(alliancesOf(loaded) == expected && loaded.worldHash() == later, name + " in the save");
            loaded.send(command::RestartCommand());
            expect(alliancesOf(loaded) == expected && loaded.worldHash() == again, name + ": a restart after it");
        }
        std::error_code ec;
        std::filesystem::remove_all(folder, ec);
    }

    void testComputersPlayTheSameTwice() {
        for (const auto mode : { MatchMode::FreeForAll, MatchMode::Teams, MatchMode::Duel }) {
            const std::string name { rts::core::app::matchModeId(mode) };
            SimHarness first(matchOf(mode, true)), second(matchOf(mode, true));
            const auto players = alliancesOf(first);
            bool same = true;
            for (int i = 0; i < 9; ++i) {
                first.tick(300);
                second.tick(300);
                same = same && first.worldHash() == second.worldHash();
            }
            expect(same, name + ": two matches are the same");
            const auto lock = first.world().acquireReadLock();
            for (const auto& [player, alliance] : players) {
                const auto soldiers = first.all<Unit>([&](const Unit& unit) { return unit.getTeamId() == player && unit.countsAsArmy(); });
                const auto mines = first.all<rts::core::model::Building>([&](const rts::core::model::Building& building) {
                    return building.getTeamId() == player &&
                           rts::core::data::DataRegistry::global().buildingOrDefault(building.typeId()).extracts.has_value();
                });
                expect(!soldiers.empty() && !mines.empty(), name + ": player " + std::to_string(player) + " has soldiers and mines mana after 90 s");
            }
        }
    }
}

int main() {
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string { rts::core::data::DataRoot });
    testEveryCornerIsTheSame();
    testAnArmyGetsThrough();
    testWhoPlays();
    testTheModeIsKept();
    testComputersPlayTheSameTwice();
    if (g_failures > 0) {
        std::cerr << "[rts_four_players] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_four_players] all checks passed\n";
    return 0;
}
