// The game speed: how often the logic thread ticks, that a match stays the same, and how it is chosen and shown.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include <process.h>

#include "core/app/SessionContext.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/manager/ILogicManager.hpp"
#include "core/model/Building.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/GameSpeed.hpp"
#include "core/thread/LogicThread.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    namespace command = rts::core::command;
    namespace render = rts::core::render;
    namespace sim = rts::core::sim;
    using rts::core::model::Key;
    using rts::core::model::Vector2D;
    using std::chrono::milliseconds;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_game_speed] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    void testTheSteps() {
        expect(sim::slowerThan(50) == 50 && sim::fasterThan(50) == 100 && sim::fasterThan(100) == 150 &&
               sim::fasterThan(150) == 200 && sim::fasterThan(200) == 200, "up through the speeds");
        expect(sim::slowerThan(200) == 150 && sim::slowerThan(150) == 100 && sim::slowerThan(100) == 50, "and down again");
        expect(sim::tickInterval(100) == sim::kLogicTickInterval, "the normal speed is the one there always was");
        expect(sim::tickInterval(50) == sim::kLogicTickInterval * 2 && sim::tickInterval(200) * 2 == sim::kLogicTickInterval &&
               sim::tickInterval(150) == milliseconds(22), "a tick is shorter the faster the game runs");
    }

    // Counts ticks and says how fast it wants them.
    class Metronome final : public rts::core::manager::ILogicManager {
    public:
        Metronome(command::LogicCommandBus& bus, command::LogicCommandRouter& router, const int percent)
            : ILogicManager(bus, router), m_percent(percent) {}
        void update() override {}
        void tick(const float dt) override {
            if (dt != sim::kFixedDeltaSeconds) wrongStep = true;
            ++ticks;
        }
        int speedPercent() const override { return m_percent; }

        std::atomic<int> ticks { 0 };
        std::atomic<bool> wrongStep { false };

    private:
        int m_percent;
    };

    // How long the real thread takes for some ticks, in milliseconds.
    float timeOf(const int percent, const int ticks) {
        command::LogicCommandBus bus;
        command::LogicCommandRouter router;
        rts::core::thread::LogicThread thread(bus, router);
        const auto logic = std::make_shared<Metronome>(bus, router, percent);
        bus.push(std::make_unique<command::ChangeLogicManagerCommand>(logic));
        thread.start();
        while (logic->ticks == 0) std::this_thread::sleep_for(milliseconds(1));
        const auto start = std::chrono::steady_clock::now();
        const int first = logic->ticks;
        while (logic->ticks < first + ticks) std::this_thread::sleep_for(milliseconds(1));
        const std::chrono::duration<float, std::milli> took = std::chrono::steady_clock::now() - start;
        thread.stop();
        expect(!logic->wrongStep, "a tick is the same step at every speed");
        return took.count();
    }

    void testThePace() {
        for (const int percent : sim::kGameSpeeds) {
            constexpr int kTicks = 15;
            const float wanted = std::chrono::duration<float, std::milli>(sim::tickInterval(percent)).count() * kTicks;
            // A busy computer can only make it slower, so the best of a few counts.
            float best = timeOf(percent, kTicks);
            for (int i = 0; i < 4 && best > wanted * 1.12f; ++i) best = std::min(best, timeOf(percent, kTicks));
            expect(best > wanted * 0.8f && best < wanted * 1.12f, std::to_string(percent) + "%: " + std::to_string(best) +
                   " ms instead of " + std::to_string(wanted));
        }
    }

    // A match with its screen, without a window.
    class Match {
    public:
        Match() : m_folder(std::filesystem::temp_directory_path() / ("rts_game_speed_" + std::to_string(_getpid()))) {
            rts::core::app::SessionContext::instance().useSettingsFile((m_folder / "settings.json").string());
            rts::core::app::MatchConfig config;
            config.recordReplay = false;
            config.mapPath = std::string(rts::core::data::DataRoot) + "/maps/portfolio.json";
            config.saveDirectory = m_folder.string();
            logic.emplace(m_bus, m_router, world, config);
            m_camera.setViewportSize({ 1920.0f, 1080.0f });
            m_ui.emplace(m_uiRouter, m_bus, m_queue, world, m_camera);
        }
        ~Match() {
            std::error_code ec;
            std::filesystem::remove_all(m_folder, ec);
        }

        void press(const Key key) {
            m_uiRouter.dispatch(command::KeyPressedCommand(
                key, rts::core::model::Scan::Unknown, rts::core::model::KeyModifier::None, false));
        }
        // What the logic thread does before each tick.
        void takeCommands() {
            command::LogicCommandPtr sent;
            while (m_bus.tryPop(sent)) m_router.dispatch(*sent);
        }
        void send(const command::LogicCommand& sent) { m_router.dispatch(sent); }
        void tick(const int count) {
            for (int i = 0; i < count; ++i) logic->tick(sim::kFixedDeltaSeconds);
        }
        int speed() {
            takeCommands();
            return logic->speedPercent();
        }

        struct Frame {
            std::string sign;  // what stands on the screen about the speed
            float animation { -1.0f };
            render::UpdateGameMenu menu;
        };
        Frame frame() {
            const auto lock = world.acquireReadLock();
            m_ui->syncWithWorld();
            m_ui->render();
            Frame frame;
            for (const auto& item : m_queue.commands()) {
                if (const auto* text = std::get_if<render::DrawText>(&item.data)) {
                    if (text->text.contains("게임 속도")) frame.sign = text->text;
                } else if (const auto* speed = std::get_if<render::SetAnimationSpeed>(&item.data)) {
                    frame.animation = speed->speed;
                } else if (const auto* menu = std::get_if<render::UpdateGameMenu>(&item.data)) {
                    frame.menu = *menu;
                }
            }
            return frame;
        }
        bool click(const std::string& label) {
            for (const auto& button : frame().menu.buttons) {
                if (button.label != label) continue;
                const Vector2D at { (button.rect.left() + button.rect.right()) * 0.5f, (button.rect.top() + button.rect.bottom()) * 0.5f };
                m_uiRouter.dispatch(command::MouseMoveCommand(at));
                m_uiRouter.dispatch(command::MouseLeftPressedCommand(at));
                m_uiRouter.dispatch(command::MouseLeftReleasedCommand(at));
                return true;
            }
            return false;
        }

    private:
        std::filesystem::path m_folder;
        command::LogicCommandBus m_bus;
        command::LogicCommandRouter m_router;
        command::UICommandRouter m_uiRouter;
        render::RenderQueue m_queue;
        rts::core::manager::CameraManager m_camera;

    public:
        rts::core::world::GameWorld world;
        std::optional<rts::core::manager::GameLogicManager> logic;

    private:
        std::optional<rts::core::manager::GameUIManager> m_ui;
    };

    void testTheKeysAndTheSign() {
        Match match;
        auto frame = match.frame();
        expect(match.speed() == 100 && frame.sign.empty() && frame.animation == 1.0f, "a match starts at its normal speed, without a sign");

        match.press(Key::Equal);
        frame = match.frame();
        expect(match.speed() == 150 && frame.sign == "게임 속도 1.5배" && frame.animation == 1.5f, "plus is faster: " + frame.sign);
        match.press(Key::Add);
        expect(match.speed() == 200 && match.frame().sign == "게임 속도 2배", "so is the one of the number pad");
        match.press(Key::Add);
        expect(match.speed() == 200, "twice as fast is the fastest");
        match.press(Key::Subtract);
        match.press(Key::Hyphen);
        expect(match.speed() == 100 && match.frame().sign.empty(), "minus is slower");
        match.press(Key::Hyphen);
        match.press(Key::Hyphen);
        frame = match.frame();
        expect(match.speed() == 50 && frame.sign == "게임 속도 0.5배" && frame.animation == 0.5f, "half as fast is the slowest");

        match.press(Key::Pause);
        match.press(Key::Add);
        expect(match.speed() == 100, "the speed can be chosen in a pause");
        match.press(Key::Pause);

        // The end of a match and a new one leave it as it is, on the screen and in the thread.
        match.press(Key::Add);
        match.speed();
        {
            const auto lock = match.world.acquireWriteLock();
            match.world.setGameResult(rts::core::world::GameResult::Victory);
        }
        match.press(Key::Add);
        expect(match.speed() == 200, "the speed can be chosen after the end");
        match.press(Key::Enter);
        match.takeCommands();
        match.tick(1);
        expect(match.world.currentTick() == 1 && match.speed() == 200 && match.frame().sign == "게임 속도 2배",
               "a new match goes on at the same speed");
        match.world.setReplayActive(true);
        match.press(Key::Subtract);
        expect(match.speed() == 150, "a replay has a speed too");
    }

    // Enter restarts from the result screen, so it must not do so before that is there.
    void testNoRestartBeforeTheResult() {
        Match match;
        match.tick(1);
        {
            const auto lock = match.world.acquireWriteLock();
            for (const auto& element : match.world.getElements()) {
                const auto building = std::dynamic_pointer_cast<rts::core::model::Building>(element);
                if (building && building->getTeamId() == match.world.localPlayerId()) building->takeDamage(100000.0f, nullptr);
            }
        }
        match.tick(1);
        expect(match.world.gameResult() == rts::core::world::GameResult::Defeat, "without a hall it is a defeat");
        match.tick(44);
        match.press(Key::Enter);
        match.takeCommands();
        expect(match.world.currentTick() == 46, "Enter does nothing while the hall falls");
        match.tick(1);
        match.press(Key::Enter);
        match.takeCommands();
        expect(match.world.currentTick() == 0, "and restarts when the result is there");
    }

    void testTheMenu() {
        Match match;
        match.press(Key::Escape);
        match.click("설정");
        expect(match.frame().menu.hint == "소리 크기 100%      게임 속도 1배", "the settings show the speed: " + match.frame().menu.hint);
        expect(match.click("빠르게") && match.speed() == 150, "a button makes it faster");
        expect(match.frame().menu.hint == "소리 크기 100%      게임 속도 1.5배", "and shows it");
        match.press(Key::Add);
        expect(match.speed() == 150, "the keys rest while the menu is open");
        expect(match.click("느리게") && match.click("느리게") && match.speed() == 50, "another makes it slower");
    }

    void testOnlyTheSpeedsThereAre() {
        Match match;
        for (const int percent : { 0, -100, 1, 75, 100000 }) {
            match.send(command::SetGameSpeedCommand(percent));
            expect(match.speed() == 100, std::to_string(percent) + "% is no speed");
        }
    }

    // The same ticks give the same match, whatever the speed was meanwhile.
    void testTheMatchStaysTheSame() {
        Match normal, changed;
        for (const int percent : sim::kGameSpeeds) {
            changed.send(command::SetGameSpeedCommand(percent));
            changed.tick(60);
            normal.tick(60);
        }
        expect(normal.world.worldHash() == changed.world.worldHash(), "the speed changes nothing in the world");
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_game_speed] FAIL: the game data does not load\n";
        return 1;
    }
    rts::test::loadOldRaces();
    testTheSteps();
    testThePace();
    testTheKeysAndTheSign();
    testNoRestartBeforeTheResult();
    testTheMenu();
    testOnlyTheSpeedsThereAre();
    testTheMatchStaysTheSame();

    if (g_failures != 0) {
        std::cerr << "[rts_game_speed] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_game_speed] all checks passed\n";
    return 0;
}
