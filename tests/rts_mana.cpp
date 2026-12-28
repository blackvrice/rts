// tests/rts_mana.cpp
//
// Mana and the mines on its veins (docs/19 chapter 2): only a mine opens a vein, one stands on
// each, the vein keeps its mana when the mine falls, and an empty one still yields a little.
// Then the same through saves and replays, and the computer that lives off it.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::PlayerController;
    using rts::core::model::ResourceNode;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::world::RefusalReason;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    using Type = ResourceNode::ResourceType;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;
    namespace queries = rts::core::manager::queries;

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_mana] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    const Vector2D kVein { 640.0f, 320.0f };
    const Vector2D kOtherVein { 960.0f, 320.0f };
    const Vector2D kHall { 320.0f, 320.0f };

    json at(const char* type, const Vector2D& p, const char* team = nullptr) {
        json entry { { "type", type }, { "x", p.x }, { "y", p.y } };
        if (team) entry["team"] = team;
        return entry;
    }

    rts::core::app::MatchConfig match(const json& changes = json::object()) {
        json map { { "width", 128 }, { "height", 128 }, { "tileSize", 16 },
                   { "startResources", { { "player", { { "gold", 1000 }, { "mana", 0 } } },
                                         { "enemy", { { "gold", 0 }, { "mana", 0 } } } } },
                   { "buildings", { at("town_hall", kHall, "player"), at("town_hall", { 1800.0f, 1800.0f }, "enemy") } },
                   { "units", { at("worker", { 480.0f, 400.0f }, "player"), at("worker", { 480.0f, 440.0f }, "player"),
                                at("worker", { 480.0f, 480.0f }, "player") } },
                   { "resources", { at("mana", kVein), at("mana", kOtherVein), at("gold", { 320.0f, 640.0f }) } },
                   { "blockedTiles", json::array() } };
        map.update(changes);
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "mana.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    // One match with the workers and the first vein at hand.
    struct Scene {
        explicit Scene(const json& changes = json::object()) : sim(match(changes)) { find(); }
        void find() {
            const auto lock = sim.world().acquireReadLock();
            workers = sim.units(TeamId::Player, unitId("human_citizen"));
            for (const auto& node : sim.resources(Type::Mana)) {
                (node->getPosition().distanceTo(kVein) < 1.0f ? vein : otherVein) = node;
            }
        }
        void selectWorkers() {
            for (const auto& worker : workers) {
                const auto at = worker->getPosition();
                sim.send(command::SelectCommand(at, at, worker != workers.front()));
            }
        }
        std::shared_ptr<Building> mine(const int team = TeamId::Player) {
            const auto lock = sim.world().acquireReadLock();
            const auto found = sim.buildings(team, buildingId("human_refinery"));
            return found.empty() ? nullptr : found.front();
        }
        // Puts a finished one there, as the map or a cheat would.
        std::shared_ptr<Building> place(const Vector2D& position, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto building = std::make_shared<Building>(buildingId("human_refinery"), position, team);
            sim.world().addElement(building);
            return building;
        }
        int mana(const int team = TeamId::Player) {
            const auto lock = sim.world().acquireReadLock();
            return sim.economy(team).mana;
        }
        RefusalReason lastRefusal() {
            const auto lock = sim.world().acquireReadLock();
            const auto& events = rts::core::world::refusalEvents(sim.world());
            return events.empty() ? RefusalReason::None : events.back().refusal.reason;
        }
        int gatheringMana() const {
            return static_cast<int>(std::ranges::count_if(workers, [](const auto& worker) {
                return worker->getAction() == ActionType::Gather && worker->targetGatherType() == Type::Mana;
            }));
        }

        SimHarness sim;
        std::vector<std::shared_ptr<Unit>> workers;
        std::shared_ptr<ResourceNode> vein, otherVein;
    };

    const auto kMine = buildingId("human_refinery");

    void testABareVeinGivesNothing() {
        for (const bool rightClick : { true, false }) {
            Scene game;
            game.selectWorkers();
            if (rightClick) game.sim.send(command::AttackCommand(kVein));
            else game.sim.send(command::GatherCommand(kVein));
            expect(game.lastRefusal() == RefusalReason::NeedsExtractor, "a bare vein is refused, and says why");
            game.sim.tick(300);
            expect(game.gatheringMana() == 0 && game.mana() == 0 && game.vein->remaining() == game.vein->totalAmount(),
                   "nobody mines a bare vein");
        }
        expect(rts::core::manager::refusalText({ .reason = RefusalReason::NeedsExtractor }) ==
               "지맥에는 채취소부터 지어야 합니다", "the refusal has its text");
    }

    void testTheMineGoesOnAVein() {
        Scene game;
        const auto worker = game.workers.front()->entityId();
        game.sim.select(worker);
        game.sim.send(command::BuildCommand(kMine, { 500.0f, 700.0f }));
        expect(game.lastRefusal() == RefusalReason::NeedsResource && !game.mine(), "not on plain ground");
        game.sim.send(command::BuildCommand(kMine, { 320.0f, 640.0f }));
        expect(!game.mine(), "nor on gold");
        game.sim.send(command::BuildCommand(buildingId("human_quarters"), kVein));
        expect(game.lastRefusal() == RefusalReason::BlockedSite, "and nothing else on a vein");

        game.sim.send(command::BuildCommand(kMine, { kVein.x + 21.0f, kVein.y - 17.0f }));
        const auto mine = game.mine();
        expect(mine && mine->getPosition().distanceTo(kVein) < 0.01f, "a click beside the vein snaps to it");
        if (!mine) return;
        expect(game.sim.economy(TeamId::Player).gold == 925, "for 75 gold");

        game.sim.select(game.workers[1]->entityId());
        game.sim.send(command::BuildCommand(kMine, kVein));
        expect(game.lastRefusal() == RefusalReason::NeedsResource &&
               game.sim.economy(TeamId::Player).gold == 925, "a second one on the same vein is refused");

        game.sim.tick(300);
        expect(game.mana() == 0 && !mine->isComplete(), "a site gives nothing yet");
        expect(game.sim.tickUntil([&] { return mine->isComplete(); }, 900), "the worker finishes it");
        game.sim.tick(2);
        expect(game.workers.front()->getAction() == ActionType::Gather, "and goes on to mine there");
        expect(game.sim.tickUntil([&] { return game.sim.economy(TeamId::Player).mana >= 8; }, 900), "and brings mana home");
        expect(game.vein->totalAmount() - game.vein->remaining() >= 8, "out of the vein");
    }

    void testClicksGoToTheMine() {
        Scene game;
        const auto mine = game.place(kVein);
        game.sim.tick();
        {
            const auto lock = game.sim.world().acquireReadLock();
            expect(queries::clickedElement(game.sim.world(), kVein) == mine, "a click on the mine does not mean the vein below");
        }
        game.selectWorkers();
        game.sim.send(command::AttackCommand(kVein));
        expect(game.gatheringMana() == 3, "a right-click on it puts all three to work");
        const int before = game.mana();
        game.sim.tick(SimHarness::secondsToTicks(60.0f));
        const int gained = game.mana() - before;
        expect(gained >= 100 && gained % 8 == 0, "three workers bring eight at a time (" + std::to_string(gained) + ")");

        // Of the enemy: soldiers attack it, workers get nothing out of it.
        Scene other;
        const auto theirs = other.place(kVein, TeamId::Enemy);
        other.sim.tick();
        other.selectWorkers();
        other.sim.send(command::GatherCommand(kVein));
        other.sim.tick(300);
        expect(other.gatheringMana() == 0 && other.mana() == 0, "the mine of the enemy serves only the enemy");
        expect(theirs->getAction() != ActionType::Dead, "it still stands");
        {
            const auto lock = other.sim.world().acquireReadLock();
            expect(!other.vein->isOpenTo(TeamId::Player) && other.vein->isOpenTo(TeamId::Enemy), "and the vein is theirs");
        }
    }

    // What docs/20 asks of this stage: the mana stays in the vein, and the workers get out.
    void testTheMineFalls() {
        Scene game;
        const auto mine = game.place(kVein);
        game.sim.tick();
        game.selectWorkers();
        game.sim.send(command::AttackCommand(kVein));
        game.sim.tick(SimHarness::secondsToTicks(20.0f));
        const int left = game.vein->remaining();
        expect(left < game.vein->totalAmount(), "they were at work");
        const auto carrying = std::ranges::count_if(game.workers, [](const auto& w) { return w->isReturningCargo(); });
        const int before = game.mana();
        {
            const auto lock = game.sim.world().acquireWriteLock();
            mine->takeDamage(100000.0f, nullptr);
        }
        game.sim.tick(SimHarness::secondsToTicks(15.0f));
        expect(game.vein->remaining() == left && !game.vein->isBuiltOver(), "the vein is bare again and keeps its mana");
        expect(game.gatheringMana() == 0, "nobody mines on");
        expect(game.mana() - before == 8 * carrying, "what was on the way home still arrives");
        for (const auto& worker : game.workers) {
            const auto p = worker->getPosition();
            expect(worker->getAction() == ActionType::Idle &&
                   std::max(std::abs(p.x - kVein.x), std::abs(p.y - kVein.y)) > 16.0f, "the workers stand free beside it");
        }
        const auto worker = game.workers.front();
        game.sim.select(worker->entityId());
        game.sim.send(command::MoveCommand({ 480.0f, 480.0f }));
        expect(game.sim.tickUntil([&] { return worker->getPosition().distanceTo({ 480.0f, 480.0f }) < 40.0f; }, 300),
               "and can walk away");
        game.sim.send(command::BuildCommand(kMine, kVein));
        expect(game.sim.tickUntil([&] { return game.sim.economy(TeamId::Player).mana > before + 8 * carrying; }, 1800),
               "a new mine takes up where the old one stopped");
        expect(game.vein->remaining() < left, "from what was left");
    }

    void testAnEmptyVeinStillYieldsALittle() {
        Scene game;
        game.place(kVein);
        game.sim.tick();
        {
            const auto lock = game.sim.world().acquireWriteLock();
            game.vein->setRemaining(3);
        }
        int amount = 0;
        expect(game.vein->tryGather(amount) && amount == 3, "the last of it");
        expect(game.vein->tryGather(amount) && amount == 2, "then two at a time");
        expect(!game.vein->isDepleted() && game.vein->remaining() == 0, "without end");
        game.selectWorkers();
        game.sim.send(command::AttackCommand(kVein));
        game.sim.tick(SimHarness::secondsToTicks(30.0f));
        expect(game.mana() >= 10 && game.mana() % 2 == 0 && game.gatheringMana() == 3,
               "workers stay at it (" + std::to_string(game.mana()) + ")");
    }

    // Saved while the mine goes up, while they mine, and right after it fell.
    // Fourteen workers and seven mines on one side of the hall. The loaded ones and the empty ones
    // cross each other all the time. They used to bring 80 to 850 a minute, not 1,400.
    void testManyWorkersPassEachOther() {
        const std::vector<Vector2D> mines { { 1740, 1400 }, { 1740, 1500 }, { 1740, 1600 }, { 1740, 1700 },
                                            { 1840, 1450 }, { 1840, 1550 }, { 1840, 1650 } };
        json units = json::array(), resources = json::array();
        for (const auto& mine : mines) resources.push_back(at("gold", mine));
        for (int i = 0; i < 14; ++i) units.push_back(at("worker", { 1590.0f + 55.0f * (i % 2), 1340.0f + 55.0f * (i / 2) }, "player"));
        SimHarness sim(match({ { "units", units }, { "resources", resources },
                               { "buildings", { at("town_hall", { 1500.0f, 1500.0f }, "player"),
                                                at("town_hall", { 200.0f, 200.0f }, "enemy") } } }));
        const auto workers = sim.units(TeamId::Player, unitId("human_citizen"));
        for (std::size_t i = 0; i < workers.size(); ++i) {
            sim.select(workers[i]->entityId());
            sim.send(command::GatherCommand(mines[(6 * i + i / 7) % 7]));
        }
        int least = 1000000, before = sim.economy(TeamId::Player).gold;
        for (int minute = 0; minute < 4; ++minute) {
            sim.tick(SimHarness::secondsToTicks(60.0f));
            const int now = sim.economy(TeamId::Player).gold;
            least = std::min(least, now - before);
            before = now;
        }
        expect(workers.size() == 14 && least >= 1100,
               "fourteen workers keep bringing gold (" + std::to_string(least) + " in the worst minute)");
    }

    void testSavesAndReplays() {
        for (const int savedAt : { 120, 1200, 1400 }) {
            const auto play = [savedAt](const bool throughSave) {
                Scene game;
                const auto step = [&](const int tick) {
                    if (tick == 1 || tick == 1500) {
                        game.sim.select(game.workers.front()->entityId());
                        game.sim.send(command::BuildCommand(kMine, kVein));
                    }
                    if (tick == 900) {
                        game.selectWorkers();
                        game.sim.send(command::AttackCommand(kVein));
                    }
                    if (tick == 1399) {
                        const auto mine = game.mine();
                        const auto lock = game.sim.world().acquireWriteLock();
                        if (mine) mine->takeDamage(100000.0f, nullptr);
                    }
                };
                for (int tick = 0; tick < 2600; ++tick) {
                    if (throughSave && tick == savedAt) {
                        const auto before = game.sim.worldHash();
                        game.sim.send(command::SaveGameCommand());
                        game.sim.send(command::LoadGameCommand());
                        // At once: workers find their places at the vein again within a few seconds.
                        expect(game.sim.worldHash() == before,
                               "loaded at tick " + std::to_string(savedAt) + ", the match is the saved one");
                        game.find();
                    }
                    step(tick);
                    game.sim.tick();
                }
                return std::pair { game.sim.worldHash(), game.mana() };
            };
            const auto straight = play(false), saved = play(true);
            expect(straight == saved, "saved at tick " + std::to_string(savedAt) + ", the match goes on the same");
            expect(straight.second > 0, "with mana in it (" + std::to_string(straight.second) + ")");
        }
    }

    // It puts a mine on its own side first, mines, and builds a new one when it falls.
    void testTheComputerMines() {
        for (const char* race : { "human", "monster" }) {
            const auto mineId = buildingId(std::string { race } == "human" ? "human_refinery" : "monster_crystal_pit");
            const Vector2D near { 1600.0f, 1860.0f };
            json map { { "startResources", { { "player", { { "gold", 0 }, { "mana", 0 } } }, { "enemy", { { "gold", 500 }, { "mana", 0 } } } } },
                       { "resources", { at("mana", kVein), at("mana", { 1100.0f, 1700.0f }), at("mana", near),
                                        at("gold", { 1960.0f, 1700.0f }), at("gold", { 1960.0f, 1800.0f }), at("gold", { 1960.0f, 1900.0f }) } },
                       { "units", { at("worker", { 1700.0f, 1900.0f }, "enemy"), at("worker", { 1740.0f, 1900.0f }, "enemy"),
                                    at("worker", { 1780.0f, 1900.0f }, "enemy"), at("worker", { 1820.0f, 1900.0f }, "enemy") } } };
            auto config = match(map);
            config.aiRace = rts::core::type::TypeId::intern(race);
            SimHarness sim(config);
            const auto mines = [&] { return sim.buildings(TeamId::Enemy, mineId); };
            expect(sim.tickUntil([&] { return !mines().empty() && mines().front()->isComplete(); },
                                 SimHarness::secondsToTicks(75.0f)), std::string { race } + ": a mine within 75 seconds");
            expect(sim.tickUntil([&] { return sim.economy(TeamId::Enemy).mana > 0; }, 900), std::string { race } + ": and mana out of it");
            std::shared_ptr<Building> first;
            {
                const auto lock = sim.world().acquireWriteLock();
                expect(mines().size() == 1 && mines().front()->getPosition().distanceTo(near) < 1.0f,
                       std::string { race } + ": one, on the vein next to its hall");
                first = mines().front();
                first->takeDamage(100000.0f, nullptr);
            }
            expect(sim.tickUntil([&] { return !mines().empty() && mines().front()->isComplete(); },
                                 SimHarness::secondsToTicks(75.0f)), std::string { race } + ": the fallen one is replaced");
            {
                const auto lock = sim.world().acquireWriteLock();
                const auto node = queries::resourceUnder(sim.world(), *mines().front());
                if (node) node->setRemaining(0);
            }
            expect(sim.tickUntil([&] { return mines().size() == 2; }, SimHarness::secondsToTicks(75.0f)),
                   std::string { race } + ": a second one when the first vein is empty");
            const auto lock = sim.world().acquireReadLock();
            expect(sim.all<Building>([&](const Building& b) { return b.getPosition().distanceTo(kVein) < 1.0f; }).empty(),
                   std::string { race } + ": never beside the hall of the enemy");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_mana";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string { rts::core::data::DataRoot });

    testABareVeinGivesNothing();
    testTheMineGoesOnAVein();
    testClicksGoToTheMine();
    testTheMineFalls();
    testAnEmptyVeinStillYieldsALittle();
    testManyWorkersPassEachOther();
    testSavesAndReplays();
    testTheComputerMines();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_mana] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_mana] all checks passed\n";
    return 0;
}
