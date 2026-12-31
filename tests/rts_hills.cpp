// tests/rts_hills.cpp
//
// High ground (docs/01, docs/adr/0035): cliffs block and ramps do not, nobody below sees what is on top but flyers
// do, who is shot from above gets to see the shooter, nothing is built on a ramp, and both file formats say the same.
// With the shipped data.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

#include <process.h>

#include "core/map/FogOfWar.hpp"
#include "core/map/MapData.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    namespace command = rts::core::command;
    namespace TeamId = rts::core::model::TeamId;
    using rts::core::map::Level;
    using rts::core::model::ActionType;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::SimHarness;
    using rts::test::unitId;
    using UnitPtr = std::shared_ptr<Unit>;
    using State = rts::core::map::FogOfWar::State;

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_hills] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    // 80 by 60 cells. The left 40 columns are high, with a ramp 12 cells wide in rows 40 to 52.
    constexpr const char* kHill = R"(,"levels":[{"level":"high","x":0,"y":0,"w":40,"h":60},{"level":"ramp","x":36,"y":40,"w":8,"h":12}])";

    std::string mapFile(const std::string& name, const std::string& height) {
        const auto path = g_dir / name;
        std::ofstream(path) << R"({"tileSize":16,"width":80,"height":60,"buildings":[{"type":"town_hall","team":"player","x":80,"y":880},
            {"type":"town_hall","team":"enemy","x":1200,"y":880}])" << height << "}";
        return path.string();
    }

    struct Field {
        SimHarness sim;

        explicit Field(const std::string& map) : sim([&] {
            rts::core::app::MatchConfig config;
            config.mapPath = map;
            config.enemyAiPassive = true;
            config.recordReplay = false;
            config.saveDirectory = g_dir.string();
            return config;
        }()) {}

        UnitPtr add(const char* id, const float column, const float row, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto unit = std::make_shared<Unit>(unitId(id));
            unit->setPosition({ column * 16.0f, row * 16.0f });
            unit->setTeamId(team);
            sim.world().addElement(unit);
            return unit;
        }

        bool sees(const Unit& unit, const int player = TeamId::Player) {
            const auto lock = sim.world().acquireReadLock();
            const auto& at = unit.getPosition();
            return sim.world().fog(player).get(static_cast<int>(at.x / 16.0f), static_cast<int>(at.y / 16.0f)) == State::Visible;
        }
    };

    void testCliffsAndRamps() {
        const auto map = rts::core::map::loadMap(mapFile("hill.json", kHill));
        const auto blocked = [&](const int x, const int y) {
            return std::ranges::any_of(map.blockedTiles, [&](const auto& cell) { return cell.x == x && cell.y == y; });
        };
        expect(map.levels.size() == 80 * 60, "every cell has a level");
        expect(blocked(39, 20) && blocked(40, 20) && !blocked(38, 20) && !blocked(41, 20), "a cliff is two cells deep");
        expect(!blocked(39, 45) && !blocked(40, 45) && !blocked(36, 40) && !blocked(43, 51), "a ramp is open");
        expect(!map.scenery.dry.empty() && map.scenery.dry[20 * 80 + 39] == 1, "a cliff is no water");
        const auto flat = rts::core::map::loadMap(mapFile("flat.json", ""));
        expect(flat.levels.empty() && flat.blockedTiles.empty(), "a map without heights has neither levels nor cliffs");
        const auto low = rts::core::map::loadMap(mapFile("low.json", R"(,"levels":[{"level":"ramp","x":0,"y":0,"w":0,"h":0}])"));
        expect(low.levels.empty(), "nor has one that is all low");
    }

    void testTheOnlyWayUpIsTheRamp() {
        Field field(mapFile("hill.json", kHill));
        const auto walker = field.add("human_recruit", 48, 15);
        field.sim.tick();
        field.sim.select(walker->entityId());
        field.sim.send(command::MoveCommand({ 25 * 16.0f, 15 * 16.0f }));
        bool onRamp = false, onCliff = false;
        const bool arrived = field.sim.tickUntil([&] {
            const auto at = walker->getPosition();
            onRamp = onRamp || field.sim.world().levelAt(at) == Level::Ramp;
            onCliff = onCliff || field.sim.world().isTileBlocked(static_cast<int>(at.x / 16.0f), static_cast<int>(at.y / 16.0f));
            return at.x < 27 * 16.0f && at.y < 18 * 16.0f;
        }, SimHarness::secondsToTicks(40.0f));
        expect(arrived && onRamp && !onCliff, "a unit goes round by the ramp to get up");
    }

    void testSight() {
        Field field(mapFile("hill.json", kHill));
        const auto below = field.add("human_recruit", 45, 15);
        const auto above = field.add("human_recruit", 34, 15, TeamId::Enemy);
        field.sim.tick(30);
        expect(!field.sees(*above), "from below one does not see who is on top");
        expect(field.sees(*below, TeamId::Enemy), "from the top one sees who is below");

        Field flat(mapFile("flat.json", ""));
        flat.add("human_recruit", 45, 15);
        const auto there = flat.add("human_recruit", 34, 15, TeamId::Enemy);
        flat.sim.tick(1);
        expect(flat.sees(*there), "on flat land the same two see each other");

        Field ramp(mapFile("hill.json", kHill));
        ramp.add("human_recruit", 41, 46);
        const auto beside = ramp.add("human_recruit", 30, 46, TeamId::Enemy);
        ramp.sim.tick(1);
        expect(ramp.sees(*beside), "from the ramp one sees the top");
    }

    // Runs until `who` has lost health.
    bool isHurt(Field& field, const UnitPtr& who, const float seconds) {
        const float full = who->getHp();
        return field.sim.tickUntil([&] { return who->getHp() < full; }, SimHarness::secondsToTicks(seconds));
    }

    void testShooting(const char* shooter) {
        {
            Field field(mapFile("hill.json", kHill));
            const auto archer = field.add(shooter, 43, 15);
            const auto above = field.add("human_citizen", 35, 15, TeamId::Enemy);
            expect(!isHurt(field, above, 6.0f) && archer->getAction() == ActionType::Idle, "who stands below does not notice one on top");
        }
        {
            Field field(mapFile("hill.json", kHill));
            const auto below = field.add("human_citizen", 43, 15, TeamId::Enemy);
            field.add(shooter, 35, 15);
            expect(isHurt(field, below, 6.0f), "who stands on top shoots down");
        }
        {
            Field field(mapFile("hill.json", kHill));
            const auto below = field.add(shooter, 43, 15);
            const auto above = field.add(shooter, 35, 15, TeamId::Enemy);
            {
                const auto lock = field.sim.world().acquireWriteLock();
                above->attack(below.get());  // the passive enemy does not begin by itself
            }
            expect(isHurt(field, below, 6.0f), "the one below is hit first");
            field.sim.tick(2);
            expect(field.sees(*above), "then it sees the shooter");
            expect(isHurt(field, above, 8.0f), "and shoots back");
        }
    }

    // A blast from the top that hits two who are enemies of each other shows the shooter to both, also after loading.
    void testTwoVictims() {
        const auto third = std::string(kHill) + R"(,"units":[{"type":"human_citizen","team":"p3","x":1000,"y":400}])";
        Field field(mapFile("three.json", third));
        const auto one = field.add("human_shield", 43, 15, TeamId::Enemy);
        const auto other = field.add("human_shield", 43, 18, 3);
        const auto mage = field.add("human_mage", 35, 16);
        const auto areBothHurt = [&] { return one->getHp() < one->getMaxHp() && other->getHp() < other->getMaxHp(); };
        expect(field.sim.tickUntil(areBothHurt, SimHarness::secondsToTicks(6.0f)), "one blast hits both");
        field.sim.tick(2);
        expect(mage->isRevealedTo(TeamId::Enemy) && mage->isRevealedTo(3), "both are shown who shot");
        expect(field.sees(*mage, TeamId::Enemy) && field.sees(*mage, 3), "and both see the place");

        field.sim.send(command::SaveGameCommand {});
        field.sim.tick(1);
        const auto hash = field.sim.worldHash();
        field.sim.send(command::LoadGameCommand {});
        field.sim.tick(1);
        expect(field.sim.worldHash() == hash, "a save keeps both");
    }

    void testNoHouseOnTheRamp() {
        Field field(mapFile("hill.json", kHill));
        const auto lock = field.sim.world().acquireReadLock();
        const auto fits = [&](const int x, const int y) {
            return rts::core::manager::ConstructionSystem::canPlaceBuilding(field.sim.world(), x, y, 3, 3);
        };
        expect(fits(20, 20) && fits(60, 20), "one builds on the hill and below it");
        expect(fits(33, 44) && !fits(34, 44) && !fits(38, 44), "but not on a ramp, not even with one side");
        expect(!fits(38, 20), "nor on a cliff");
    }

    void testSaveKeepsTheHill() {
        Field field(mapFile("hill.json", kHill));
        field.add("human_recruit", 45, 15);
        const auto above = field.add("human_recruit", 34, 15, TeamId::Enemy);
        field.sim.tick(5);
        field.sim.send(command::SaveGameCommand {});
        field.sim.tick(1);
        field.sim.tick(20);
        const auto hash = field.sim.worldHash();
        field.sim.send(command::LoadGameCommand {});
        field.sim.tick(21);
        expect(field.sim.world().levels().size() == 80 * 60, "the hill is there after loading");
        expect(field.sim.worldHash() == hash, "and the match goes on the same");
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(std::string { rts::core::data::DataRoot })) return 1;
    g_dir = std::filesystem::temp_directory_path() / ("rts_hills_" + std::to_string(_getpid()));
    std::filesystem::create_directories(g_dir);
    testCliffsAndRamps();
    testTheOnlyWayUpIsTheRamp();
    testSight();
    testShooting("human_arbalest");
    testTwoVictims();
    testNoHouseOnTheRamp();
    testSaveKeepsTheHill();
    std::error_code ignored;
    std::filesystem::remove_all(g_dir, ignored);
    if (g_failures == 0) std::cout << "[rts_hills] all checks passed\n";
    return g_failures == 0 ? 0 : 1;
}
