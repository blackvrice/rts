// The numbers of the result screen: what is counted, that they survive a save, and how they are shown.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <process.h>

#include <nlohmann/json.hpp>

#include "core/command/LogicCommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/ui/HudMetrics.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/ResultScreen.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::BuildingType;
    using rts::core::model::Vector2D;
    using rts::core::world::GameResult;
    using rts::core::world::MatchRecord;
    using rts::core::world::PlayerRecord;
    using rts::test::SimHarness;
    using Resource = rts::core::model::ResourceNode::ResourceType;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;
    namespace render = rts::core::render;

    using Armies = std::map<int, std::vector<int>>;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_match_record] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    // "120 gold, 0 mana, 1 trained, 0 lost"
    std::string shown(const PlayerRecord& r) {
        return std::to_string(r.goldGathered) + " gold, " + std::to_string(r.manaGathered) + " mana, " +
               std::to_string(r.unitsTrained) + " trained, " + std::to_string(r.unitsLost) + " lost";
    }

    void expectRecord(const PlayerRecord& got, const PlayerRecord& wanted, const std::string& what) {
        expect(got == wanted, what + ": " + shown(got) + " instead of " + shown(wanted));
    }

    // Keeps its saves in a folder of its own, also when two builds run this test at once.
    class Match {
    public:
        explicit Match(const char* map, std::vector<rts::core::model::PlayerSlot> players = {})
            : m_dir((std::filesystem::temp_directory_path() / ("rts_match_record_" + std::to_string(_getpid()))).string()),
              sim(config(map, m_dir, std::move(players))) {
            std::error_code ec;
            std::filesystem::remove_all(m_dir, ec);
        }
        ~Match() {
            std::error_code ec;
            std::filesystem::remove_all(m_dir, ec);
        }

        MatchRecord record() {
            const auto lock = sim.world().acquireReadLock();
            return sim.world().record();
        }
        PlayerRecord of(const int player) { return record().players[player]; }
        int gold() {
            const auto lock = sim.world().acquireReadLock();
            return sim.world().playerResources(TeamId::Player).gold;
        }
        void decide(const GameResult result) {
            const auto lock = sim.world().acquireWriteLock();
            sim.world().setGameResult(result);
        }
        // Sends the first worker of sim_economy to work.
        void gather(const Resource type) {
            rts::core::ecs::EntityId worker;
            Vector2D at;
            {
                const auto lock = sim.world().acquireReadLock();
                worker = sim.units(TeamId::Player, rts::UnitType::Worker).front()->entityId();
                at = sim.resources(type).front()->getPosition();
            }
            sim.select(worker);
            sim.send(command::GatherCommand(at));
        }
        std::string saveFile() const { return m_dir + "/quicksave.json"; }

    private:
        static rts::core::app::MatchConfig config(const char* map, const std::string& dir,
                                                  std::vector<rts::core::model::PlayerSlot> players) {
            rts::core::app::MatchConfig config;
            config.mapPath = (std::filesystem::path(RTS_TEST_DATA_DIR) / "maps" / map).string();
            config.enemyAiPassive = true;
            config.recordReplay = false;
            config.saveDirectory = dir;
            config.players = std::move(players);
            return config;
        }
        std::string m_dir;

    public:
        SimHarness sim;
    };

    // What the workers bring counts, not what the player has.
    void testGatheringAndTraining() {
        Match match("sim_economy.json");
        const int start = match.gold();
        match.gather(Resource::Gold);
        match.sim.tick(SimHarness::secondsToTicks(30.0f));
        const int gold = match.gold() - start;
        expect(gold > 0, "the worker brings gold");
        expectRecord(match.of(TeamId::Player), { .goldGathered = gold }, "gold only");

        {
            const auto lock = match.sim.world().acquireWriteLock();
            match.sim.world().addElement(std::make_shared<rts::core::model::Building>(
                rts::test::buildingId("refinery"), match.sim.resources(Resource::Mana).front()->getPosition(), TeamId::Player));
        }
        match.sim.tick();
        match.gather(Resource::Mana);
        match.sim.tick(SimHarness::secondsToTicks(30.0f));
        const int allGold = match.gold() - start;  // the gold it still had when it was sent away
        const int mana = [&] {
            const auto lock = match.sim.world().acquireReadLock();
            return match.sim.world().playerResources(TeamId::Player).mana - 300;
        }();
        expect(mana > 0, "the worker brings mana");
        // It had gold in its hands when it was sent to the mana. That is written down as lost.
        const auto record = match.of(TeamId::Player);
        expect(record.goldWasted == 0 || record.goldWasted == 10, "only one load can be lost, not " + std::to_string(record.goldWasted));
        expectRecord(record, { .goldGathered = allGold, .manaGathered = mana, .goldWasted = record.goldWasted }, "gold and mana");

        rts::core::ecs::EntityId hall;
        {
            const auto lock = match.sim.world().acquireReadLock();
            hall = match.sim.buildings(TeamId::Player, BuildingType::TownHall).front()->entityId();
        }
        match.sim.select(hall);
        match.sim.send(command::TrainUnitCommand(-1));
        match.sim.send(command::TrainUnitCommand(-1));
        match.sim.send(command::CancelProductionCommand(-1));
        const auto before = match.of(TeamId::Player);
        expect(before.unitsTrained == 0, "a unit in the queue is not trained yet");
        const bool trained = match.sim.tickUntil([&] {
            return match.sim.units(TeamId::Player, rts::UnitType::Worker).size() == 2;
        }, SimHarness::secondsToTicks(60.0f));
        const auto after = match.of(TeamId::Player);
        expect(trained && after.unitsTrained == 1 && after.unitsLost == 0, "one worker is trained: " + shown(after));
        expect(after.goldGathered == allGold, "spending and taking back money is no gathering");
        expectRecord(match.of(TeamId::Enemy), {}, "the enemy did nothing");
    }

    bool showsResult(Match& match) {
        render::RenderQueue queue;
        const auto lock = match.sim.world().acquireReadLock();
        rts::core::manager::renderResultScreen(queue, match.sim.world(), { 1280.0f, 720.0f }, 1.0f);
        return !queue.commands().empty();
    }

    // The result does not cover the last hall while it falls.
    void expectTheFallIsSeenFirst(Match& match) {
        const auto shown = [&] { return showsResult(match); };
        expect(!shown(), "the hall falls before the result comes");
        match.sim.tick(44);
        expect(!shown(), "it takes its time");
        match.sim.tick();
        expect(shown(), "and then the result is there");
    }

    void testABattle() {
        Match match("sim_combat.json");
        Vector2D hall;
        {
            const auto lock = match.sim.world().acquireReadLock();
            hall = match.sim.buildings(TeamId::Enemy, BuildingType::TownHall).front()->getPosition();
        }
        match.sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1120.0f }));
        match.sim.send(command::AttackMoveCommand(-1, hall));
        const bool won = match.sim.tickUntil([&] {
            return match.sim.world().gameResult() == GameResult::Victory;
        }, SimHarness::secondsToTicks(150.0f));
        expect(won, "the army wins");
        const auto left = [&] {
            const auto lock = match.sim.world().acquireReadLock();
            return match.sim.units(TeamId::Player, rts::UnitType::Warrior).size() +
                   match.sim.units(TeamId::Player, rts::UnitType::Archer).size();
        }();
        // The hall that fell is no unit, and the units of the map were never trained.
        expectRecord(match.of(TeamId::Enemy), { .unitsLost = 1 }, "the enemy lost its warrior");
        expectRecord(match.of(TeamId::Player), { .unitsLost = 8 - static_cast<int>(left) }, "the player");
        expect(match.record().endTick == match.sim.world().currentTick(), "the match ends in the tick of the victory");
        expectTheFallIsSeenFirst(match);

        // The dead stay in the world, and the match goes on behind the result.
        const auto decided = match.record();
        expect(decided.endTick + 45 == match.sim.world().currentTick(), "the wait does not count");
        {
            const auto lock = match.sim.world().acquireWriteLock();
            match.sim.units(TeamId::Player, rts::UnitType::Archer).front()->takeDamage(10000.0f, nullptr);
        }
        match.sim.tick(60);
        expect(match.record() == decided, "nothing is counted after the end");

        match.sim.send(command::RestartCommand());
        expect(match.record() == MatchRecord {}, "a new match starts at zero");
    }

    // With an ally the match goes on without the own hall, and ends by a surrender or by the
    // fall of the ally's hall.
    void testTheEndWithAnAlly() {
        using rts::core::model::PlayerController;
        const auto fall = [](Match& match, const int player) {
            {
                const auto lock = match.sim.world().acquireWriteLock();
                match.sim.buildings(player, BuildingType::TownHall).front()->takeDamage(100000.0f, nullptr);
            }
            match.sim.tick();
        };
        for (const bool surrender : { true, false }) {
            std::vector<rts::core::model::PlayerSlot> players(4);
            for (int i = 0; i < 4; ++i) {
                players[i].id = i + 1;
                players[i].alliance = i < 2 ? 1 : 2;
                players[i].controller = PlayerController::Human;
            }
            Match match("sim_alliances.json", std::move(players));
            match.sim.tick();
            fall(match, 1);
            expect(match.sim.world().gameResult() == GameResult::InProgress, "the ally plays on");
            if (surrender) {
                match.sim.send(command::SurrenderCommand());
                expect(match.sim.world().gameResult() == GameResult::Defeat && showsResult(match),
                       "a surrender shows the result at once, also without a hall");
            } else {
                match.sim.tick(100);
                fall(match, 2);
                expect(match.sim.world().gameResult() == GameResult::Defeat, "without the ally it is a defeat");
                expectTheFallIsSeenFirst(match);
            }
        }
    }

    // A replay ends with the tick of the victory. It has to go on for the fall and the result.
    void testAReplayShowsTheEnd() {
        // The replay of a decided match is also saved there.
        const std::string before = std::getenv("LOCALAPPDATA") ? std::getenv("LOCALAPPDATA") : "";
        const auto folder = std::filesystem::temp_directory_path() / ("rts_match_record_appdata_" + std::to_string(_getpid()));
        _putenv_s("LOCALAPPDATA", folder.string().c_str());
        {
            Match match("sim_combat.json");
            auto& world = match.sim.world();
            std::filesystem::create_directories(std::filesystem::path(match.saveFile()).parent_path());
            match.sim.send(command::ToggleRecordCommand());
            Vector2D hall;
            {
                const auto lock = world.acquireReadLock();
                hall = match.sim.buildings(TeamId::Enemy, BuildingType::TownHall).front()->getPosition();
            }
            match.sim.send(command::SelectCommand({ 960.0f, 960.0f }, { 1120.0f, 1120.0f }));
            match.sim.send(command::AttackMoveCommand(-1, hall));
            const auto isWon = [&] { return world.gameResult() == GameResult::Victory; };
            expect(match.sim.tickUntil(isWon, SimHarness::secondsToTicks(150.0f)), "the army wins again");
            match.sim.send(command::ToggleRecordCommand());
            const auto end = world.currentTick();

            match.sim.send(command::PlayReplayCommand());
            expect(!isWon() && world.isReplayActive(), "the replay starts");
            match.sim.tick(static_cast<int>(end) + 200);
            const Vector2D size { 1280.0f, 720.0f };
            render::RenderQueue queue;
            const auto lock = world.acquireReadLock();
            rts::core::manager::renderResultScreen(queue, world, size, 1.0f);
            expect(isWon() && world.record().endTick == end && !queue.commands().empty(), "the replay shows the result");
            expect(world.currentTick() == end + 45, "and stands still from then on");
        }
        _putenv_s("LOCALAPPDATA", before.c_str());
        std::error_code ec;
        std::filesystem::remove_all(folder, ec);
    }

    void testNothingIsGatheredAfterTheEnd() {
        Match match("sim_economy.json");
        match.gather(Resource::Gold);
        {
            const auto lock = match.sim.world().acquireReadLock();
            match.sim.buildings(TeamId::Player, BuildingType::TownHall).front()->trainUnit(rts::test::unitId("worker"));
        }
        const int start = match.gold();
        match.decide(GameResult::Defeat);
        match.sim.tick(SimHarness::secondsToTicks(30.0f));
        const auto lock = match.sim.world().acquireReadLock();
        expect(match.sim.world().playerResources(TeamId::Player).gold > start &&
               match.sim.units(TeamId::Player, rts::UnitType::Worker).size() == 2, "the work goes on after the end");
        expect(match.sim.world().record().players.empty(), "but it is not counted");
    }

    void testSaving() {
        const int before = SimHarness::secondsToTicks(20.0f), after = SimHarness::secondsToTicks(20.0f);
        MatchRecord reference;
        {
            Match match("sim_economy.json");
            match.gather(Resource::Gold);
            match.sim.tick(before + after);
            match.decide(GameResult::Victory);
            reference = match.record();
        }
        Match match("sim_economy.json");
        match.gather(Resource::Gold);
        match.sim.tick(before);
        const auto saved = match.record();
        expect(saved.players.at(TeamId::Player).goldGathered > 0, "there is something to save");
        match.sim.send(command::SaveGameCommand());
        match.sim.tick(after);
        match.sim.send(command::LoadGameCommand());
        expect(match.record() == saved, "the record comes back with the save");
        match.sim.tick(after);
        match.decide(GameResult::Victory);
        expect(match.record() == reference, "a loaded match ends with the record of one that never stopped");

        // Every number has its own place in the file.
        const PlayerRecord all { .goldGathered = 1, .manaGathered = 2, .unitsTrained = 3, .unitsLost = 4 };
        {
            const auto lock = match.sim.world().acquireWriteLock();
            match.sim.world().setRecord({ .players = { { 1, all }, { 2, { .unitsLost = 5 } } },
                                          .army = { { 1, { 6, 7, 8 } }, { 2, { 9 } } }, .endTick = 77 });
        }
        const auto written = match.record();
        match.sim.send(command::SaveGameCommand());
        match.sim.send(command::LoadGameCommand());
        expect(match.record() == written, "all of the record is saved");

        // A save from before there were records.
        nlohmann::json doc;
        std::ifstream(match.saveFile()) >> doc;
        doc.erase("record");
        std::ofstream(match.saveFile()) << doc;
        match.sim.send(command::LoadGameCommand());
        const auto old = match.record();
        expect(!old.complete && old.players.empty() && old.endTick == match.sim.world().currentTick(),
               "an old save has no record, but its time");
        match.sim.send(command::SaveGameCommand());
        match.sim.send(command::LoadGameCommand());
        expect(!match.record().complete, "saving it again does not make it whole");
    }

    // Sizes in the first tick, every five seconds after it, and at the end.
    void testArmies() {
        Match match("sim_combat.json");
        // The living army of both sides, counted here. The enemy's warrior falls early in this map.
        const auto living = [&] {
            const auto lock = match.sim.world().acquireReadLock();
            const auto of = [&](const int player) {
                return static_cast<int>(match.sim.units(player, rts::UnitType::Warrior).size() +
                                        match.sim.units(player, rts::UnitType::Archer).size());
            };
            return std::pair { of(TeamId::Player), of(TeamId::Enemy) };
        };
        match.sim.tick(1);
        expect(match.record().army == Armies { { 1, { 8 } }, { 2, { 1 } } }, "the first tick has the armies of the map");
        match.sim.tick(149);
        expect(match.record().army[1].size() == 1, "nothing is added before five seconds");
        {
            const auto lock = match.sim.world().acquireWriteLock();
            match.sim.units(TeamId::Player, rts::UnitType::Archer).front()->takeDamage(10000.0f, nullptr);
        }
        match.sim.tick(1);
        const auto second = living();
        expect(second.first == 7, "an archer is gone");
        expect(match.record().army == Armies { { 1, { 8, 7 } }, { 2, { 1, second.second } } }, "five seconds later there is a second entry");
        match.sim.tick(10);
        {
            const auto lock = match.sim.world().acquireWriteLock();
            match.sim.units(TeamId::Player, rts::UnitType::Archer).front()->takeDamage(10000.0f, nullptr);
        }
        match.sim.tick(1);
        match.decide(GameResult::Victory);
        const auto end = match.record();
        expect(end.army == Armies { { 1, { 8, 7, 6 } }, { 2, { 1, second.second, living().second } } }, "the end has its own entry");
        match.sim.tick(300);
        expect(match.record() == end, "no armies are recorded after the end");

        // Workers are no army.
        Match economy("sim_economy.json");
        economy.sim.tick(1);
        expect(economy.record().army[1] == std::vector<int> { 0 }, "workers do not count");
    }

    struct Screen {
        render::DrawRect panel {};
        std::vector<render::DrawRect> rects {};  // the others: the graph and its lines
        std::vector<render::DrawText> texts {};

        bool has(const std::string& text) const {
            return std::ranges::any_of(texts, [&](const auto& t) { return t.text == text; });
        }
        // The texts in the line of this label, from left to right.
        std::vector<std::string> row(const std::string& label) const {
            std::vector<std::pair<float, std::string>> cells;
            const auto at = std::ranges::find_if(texts, [&](const auto& t) { return t.text == label; });
            for (const auto& text : texts) {
                if (at != texts.end() && text.pos.y == at->pos.y) cells.emplace_back(text.pos.x, text.text);
            }
            std::ranges::sort(cells);
            std::vector<std::string> result;
            for (auto& cell : cells) result.push_back(std::move(cell.second));
            return result;
        }
    };

    // In units of the design (core/ui/HudMetrics.hpp), whatever the size of the screen.
    Screen draw(Match& match, const Vector2D& size) {
        const float scale = rts::core::ui::hudScale(size);
        render::RenderQueue queue;
        const auto lock = match.sim.world().acquireReadLock();
        rts::core::manager::renderResultScreen(queue, match.sim.world(), size, scale);
        Screen screen;
        for (const auto& item : queue.commands()) {
            if (const auto* rect = std::get_if<render::DrawRect>(&item.data)) {
                auto drawn = *rect;
                drawn.rect = { drawn.rect.min() / scale, drawn.rect.max() / scale };
                if (rect->look == render::BoxLook::Panel) screen.panel = drawn;
                else screen.rects.push_back(drawn);
            }
            if (const auto* text = std::get_if<render::DrawText>(&item.data)) {
                screen.texts.push_back(*text);
                screen.texts.back().pos = text->pos / scale;
                screen.texts.back().size = static_cast<int>(std::lround(static_cast<float>(text->size) / scale));
            }
        }
        return screen;
    }

    // Every text is in the panel, the panel is clear of the console, and no two texts touch.
    void expectFits(const Screen& screen, const Vector2D& pixels, const std::string& what) {
        const Vector2D size = pixels / rts::core::ui::hudScale(pixels);
        const float console = size.y - rts::core::ui::designConsoleHeight(size);
        expect(screen.panel.rect.top() >= 0.0f && screen.panel.rect.bottom() <= console, what + ": the panel is clear of the console");
        expect(screen.panel.look == render::BoxLook::Panel && screen.panel.rect.left() >= 20.0f && screen.panel.rect.right() <= size.x - 20.0f &&
               std::abs(screen.panel.rect.left() + screen.panel.rect.right() - size.x) <= 2.0f, what + ": a panel in the middle of the screen");
        for (std::size_t i = 0; i < screen.texts.size(); ++i) {
            const auto& a = screen.texts[i];
            expect(a.pos.y > screen.panel.rect.top() &&
                   a.pos.y + static_cast<float>(a.size) * 1.3f < screen.panel.rect.bottom(), what + ": the panel holds " + a.text);
            // Half of a word, and the frame.
            expect(a.pos.x >= screen.panel.rect.left() + 64.0f && a.pos.x <= screen.panel.rect.right() - 40.0f, what + ": the panel is wide enough for " + a.text);
            for (std::size_t j = i + 1; j < screen.texts.size(); ++j) {
                const auto& b = screen.texts[j];
                const bool sameLine = std::abs(a.pos.y - b.pos.y) < (a.size == 16 && b.size == 16 ? 16.0f : 24.0f);
                // The numbers at the graph are short.
                const float room = a.size == 16 || b.size == 16 ? 60.0f : 100.0f;
                expect(!sameLine || std::abs(a.pos.x - b.pos.x) >= room, what + ": " + a.text + " and " + b.text + " touch");
            }
        }
        if (screen.rects.empty()) return;
        const auto& plot = screen.rects.front().rect;
        expect(plot.top() > screen.panel.rect.top() && plot.bottom() + 30.0f < screen.panel.rect.bottom() &&
               plot.left() > screen.panel.rect.left() && plot.right() <= screen.panel.rect.right() - 40.0f, what + ": the panel holds the graph");
        constexpr float kThick = 3.2f;  // two, and what rounding to pixels adds
        for (const auto& line : screen.rects) {
            expect(line.rect.left() >= plot.left() && line.rect.right() <= plot.right() + kThick &&
                   line.rect.top() >= plot.top() && line.rect.bottom() <= plot.bottom() + kThick, what + ": a line leaves the graph");
        }
        for (const auto& text : screen.texts) {
            const bool beside = text.pos.x + 12.0f < plot.left() || text.pos.y >= plot.bottom() ||
                                text.pos.y + static_cast<float>(text.size) * 1.3f <= plot.top();
            expect(beside, what + ": " + text.text + " is off the graph");
        }
    }

    // The level parts and the steps of one colour, as { left, top, right, bottom } in the graph:
    // 0..100 from left to right and from the bottom up.
    std::vector<std::vector<int>> linesOf(const Screen& screen, const std::uint32_t color) {
        std::vector<std::vector<int>> lines;
        if (screen.rects.empty()) return lines;
        const auto& plot = screen.rects.front().rect;
        const auto x = [&](const float at) { return static_cast<int>(std::lround((at - plot.left()) * 100.0f / plot.width())); };
        const auto y = [&](const float at) { return static_cast<int>(std::lround((plot.bottom() - at) * 100.0f / plot.height())); };
        for (const auto& r : screen.rects) {
            if (r.color == color) {
                lines.push_back({ x(r.rect.left()), y(r.rect.top()), x(r.rect.right() - 2.0f), y(r.rect.bottom() - 2.0f) });
            }
        }
        return lines;
    }

    void testTheGraph() {
        const Vector2D large { 1920.0f, 1080.0f }, small { 1280.0f, 720.0f };
        using Lines = std::vector<std::vector<int>>;
        const auto set = [](Match& match, const Armies& army, const rts::core::sim::TickCount end, const bool complete = true) {
            const auto lock = match.sim.world().acquireWriteLock();
            match.sim.world().setGameResult(GameResult::Victory);
            match.sim.world().setRecord({ .army = army, .endTick = end, .complete = complete });
        };
        const auto colorOf = [](const Screen& screen, const std::string& title) {
            const auto at = std::ranges::find_if(screen.texts, [&](const auto& t) { return t.text == title; });
            return at == screen.texts.end() ? 0u : at->color;
        };
        {
            Match match("sim_combat.json");
            // Entries at 0, 5, 10 and 15 seconds, and the end after 20.
            set(match, { { 1, { 0, 5, 5, 10, 10 } }, { 2, { 10, 10, 10, 10, 0 } } }, 600);
            const auto screen = draw(match, large);
            const auto mine = colorOf(screen, "나"), theirs = colorOf(screen, "상대");
            expect(mine != theirs && screen.has("시간에 따른 병력"), "the graph has a title, and the titles the colours of the lines");
            expect(linesOf(screen, mine) == Lines { { 0, 0, 25, 0 }, { 25, 50, 25, 0 }, { 25, 50, 75, 50 },
                                                   { 75, 100, 75, 50 }, { 75, 100, 100, 100 } }, "the player's army grows in steps");
            expect(linesOf(screen, theirs) == Lines { { 0, 100, 100, 100 }, { 100, 100, 100, 0 } }, "the enemy's falls at the end");
            expect(screen.has("10") && screen.has("0:00") && screen.has("0:20"), "the axes have their numbers");
            expectFits(screen, large, "a graph");
            expectFits(draw(match, small), small, "a graph on a small screen");

            // An end between two entries: 600 ticks and a bit.
            set(match, { { 1, { 1, 1, 1, 1, 2, 2 } }, { 2, { 0, 0, 0, 0, 0, 0 } } }, 660);
            const auto uneven = draw(match, large);
            expect(linesOf(uneven, mine) == Lines { { 0, 50, 91, 50 }, { 91, 100, 91, 50 }, { 91, 100, 100, 100 } },
                   "the last part is shorter");

            // An hour: fewer lines than entries, from the first to the last of them.
            const rts::core::sim::TickCount hour = 3600 * 30;
            std::vector<int> saw(721);
            for (std::size_t i = 0; i < saw.size(); ++i) saw[i] = static_cast<int>(i % 7);
            set(match, { { 1, saw }, { 2, std::vector<int>(721, 1) } }, hour);
            const auto lengthy = draw(match, large);
            const auto lines = linesOf(lengthy, mine);
            expect(lines.size() < 400 && lines.size() > 100, "a long match draws " + std::to_string(lines.size()) + " lines");
            expect(!lines.empty() && lines.front()[0] == 0 && lines.back()[2] == 100, "a long match fills the graph");
            expectFits(lengthy, large, "an hour");

            // No graph rather than a wrong or an empty one. The table stays.
            const auto expectNone = [&](const std::string& what) {
                const auto none = draw(match, large);
                expect(none.rects.empty() && !none.has("시간에 따른 병력"), what + ": no graph");
                expect(none.has("모은 금"), what + ": but the table");
            };
            set(match, { { 1, { 5, 5, 5 } }, { 2, { 5, 5, 5 } } }, 600);
            expectNone("a save without the first armies");
            set(match, {}, 600);
            expectNone("no armies at all");
            set(match, { { 1, { 0, 0, 0, 0, 0 } }, { 2, { 0, 0, 0, 0, 0 } } }, 600);
            expectNone("nobody had an army");
            set(match, { { 1, { 5 } }, { 2, { 5 } } }, 0);
            expectNone("over before it began");
            set(match, { { 1, { 5, 5, 5, 5, 5 } }, { 2, { 5, 5, 5, 5, 5 } } }, 600);
            expect(draw(match, { 640.0f, 600.0f }).rects.empty(), "no graph where it has no room");
        }
        {
            Match match("sim_ffa4.json");
            set(match, { { 1, { 1, 2 } }, { 2, { 2, 3 } }, { 3, { 3, 4 } }, { 4, { 4, 5 } } }, 90);
            for (const auto& size : { large, small }) expectFits(draw(match, size), size, "four players and a graph");
            const auto screen = draw(match, small);
            std::vector<std::uint32_t> colors;
            for (const auto* title : { "나", "상대 1", "상대 2", "상대 3" }) colors.push_back(colorOf(screen, title));
            const auto last = linesOf(screen, colors[3]);
            expect(!last.empty() && std::abs(last.front()[1] - 80) <= 1, "the fourth player's line has the colour of its title");
            std::ranges::sort(colors);
            expect(std::ranges::adjacent_find(colors) == colors.end(), "four colours");
        }
        {
            // A real match has the entries the graph asks for, whenever it ends, also after a load.
            for (const int ticks : { 1, 150, 151, 152, 301 }) {
                Match match("sim_combat.json");
                match.sim.tick(ticks);
                match.sim.send(command::SaveGameCommand());
                match.sim.send(command::LoadGameCommand());
                match.sim.tick(20);
                match.decide(GameResult::Victory);
                expect(!draw(match, large).rects.empty(), "a graph after " + std::to_string(ticks + 20) + " ticks");
            }
            Match match("sim_combat.json");
            match.sim.tick(151);
            match.decide(GameResult::Victory);
            expect(!draw(match, large).rects.empty(), "a graph when the end is an entry too");
        }
    }

    void testTheScreen() {
        const Vector2D large { 1920.0f, 1080.0f }, small { 1280.0f, 720.0f };
        using Row = std::vector<std::string>;
        {
            Match match("sim_combat.json");
            expect(draw(match, large).texts.empty(), "a running match shows no result");
            match.sim.tick(65 * rts::core::sim::kLogicTickHz + 29);
            match.decide(GameResult::Victory);
            {
                const auto lock = match.sim.world().acquireWriteLock();
                auto record = match.sim.world().record();
                record.players = { { TeamId::Player, { 1200, 340, 12, 3 } }, { TeamId::Enemy, { 900, 80, 7, 9 } } };
                match.sim.world().setRecord(record);
            }
            const auto screen = draw(match, large);
            expect(screen.has("승리") && screen.has("경기 시간 1:05"), "the result and the time");
            expect(screen.row("나") == Row { "나", "상대", "시간에 따른 병력" }, "one column for each side, and the graph");
            expect(screen.row("모은 금") == Row { "모은 금", "1200", "900" }, "gold");
            expect(screen.row("모은 마정석") == Row { "모은 마정석", "340", "80" }, "mana");
            expect(screen.row("훈련한 유닛") == Row { "훈련한 유닛", "12", "7" }, "trained");
            expect(screen.row("잃은 유닛") == Row { "잃은 유닛", "3", "9" }, "lost");
            expectFits(screen, large, "two players");
            expectFits(draw(match, small), small, "two players on a small screen");

            {
                const auto lock = match.sim.world().acquireWriteLock();
                auto record = match.sim.world().record();
                record.complete = false;
                match.sim.world().setRecord(record);
            }
            const auto old = draw(match, large);
            expect(old.texts.size() == 3 && old.has("경기 시간 1:05"), "an old save shows the time but no numbers");
            expectFits(old, large, "an old save");
        }
        {
            Match match("sim_ffa4.json");
            match.decide(GameResult::Defeat);
            const auto screen = draw(match, small);
            expect(screen.has("패배") && screen.has("경기 시간 0:00"), "a defeat at once");
            expect(screen.row("나") == Row { "나", "상대 1", "상대 2", "상대 3" }, "several enemies are numbered");
            expectFits(screen, small, "four players");
        }
        {
            // Player 3 is an ally: next to the player, whatever its number.
            Match match("sim_ffa4.json");
            {
                const auto lock = match.sim.world().acquireWriteLock();
                auto players = match.sim.world().players();
                for (auto& slot : players) if (slot.id == 3) slot.alliance = 1;
                match.sim.world().setPlayers(players, 1);
                match.sim.world().setRecord({ .players = { { 1, { .goldGathered = 10 } }, { 2, { .goldGathered = 20 } },
                                                           { 3, { .goldGathered = 30 } }, { 4, { .goldGathered = 40 } } } });
                match.sim.world().setGameResult(GameResult::Victory);
            }
            const auto screen = draw(match, large);
            expect(screen.row("나") == Row { "나", "동맹", "상대 1", "상대 2" }, "allies come before enemies");
            expect(screen.row("모은 금") == Row { "모은 금", "10", "30", "20", "40" }, "each column has its player's numbers");
        }
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_match_record] FAIL: the game data does not load\n";
        return 1;
    }
    rts::test::loadOldRaces();
    testGatheringAndTraining();
    testABattle();
    testTheEndWithAnAlly();
    testAReplayShowsTheEnd();
    testNothingIsGatheredAfterTheEnd();
    testSaving();
    testArmies();
    testTheGraph();
    testTheScreen();

    if (g_failures != 0) {
        std::cerr << "[rts_match_record] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_match_record] all checks passed\n";
    return 0;
}
