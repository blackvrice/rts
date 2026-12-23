#include "GameLogicManagerInternal.hpp"

namespace rts::core::manager {
    using namespace glm_detail;

    // =========================================================
    // Replay
    // =========================================================
    std::string GameLogicManager::replayPath() {
        return std::string(core::data::DataRoot) + "/saves/replay.json";
    }

    void GameLogicManager::toggleRecording() {
        if (m_replayMode == ReplayMode::Record) {
            m_replay.setMetadata(resultName(m_world.gameResult()),
                                 static_cast<std::uint64_t>(m_world.currentTick()));
            m_replay.save(replayPath());
            m_replayMode = ReplayMode::Off;
            std::cout << "[Replay] recording stopped and saved\n";
            return;
        }
        // Begin from a known initial state so the stream replays deterministically.
        restartMatch();
        beginRecording();
        std::cout << "[Replay] recording started\n";
    }

    void GameLogicManager::beginRecording() {
        // Caller has already set up the starting world; capture the stream from tick 0.
        m_replay.clear();
        m_replay.setMapPath(m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath);
        m_replay.setMetadata("in_progress", 0);
        m_replayMode = ReplayMode::Record;
        m_replaySaved = false;
        m_simFrozen = false;
        m_world.setReplayActive(false);  // live match: player input applies
    }

    void GameLogicManager::startReplay() {
        core::replay::ReplayLog loaded;
        if (!loaded.load(replayPath())) {
            return;
        }
        m_replay = std::move(loaded);
        m_currentMapPath = m_replay.mapPath().empty() ? defaultMapPath() : m_replay.mapPath();
        restartMatch();  // rewind to the initial state the replay was recorded from
        m_replayMode = ReplayMode::Play;
        m_replaySaved = true;  // a replayed match is never re-saved
        m_simFrozen = false;
        m_world.setReplayActive(true);  // viewer-only: ignore live player input
        std::cout << "[Replay] playback started on " << m_currentMapPath
                  << " (" << m_replay.lastTick() << " ticks)\n";
    }

    void GameLogicManager::startReplayFrom(const std::string& path) {
        core::replay::ReplayLog loaded;
        if (!loaded.load(path)) {
            std::cout << "[Replay] failed to load " << path << " (recording instead)\n";
            beginRecording();
            return;
        }
        m_replay = std::move(loaded);
        m_currentMapPath = m_replay.mapPath().empty() ? defaultMapPath() : m_replay.mapPath();
        restartMatch();  // replay files own their map path
        m_replayMode = ReplayMode::Play;
        m_replaySaved = true;  // a replayed match is never re-saved
        m_simFrozen = false;
        m_world.setReplayActive(true);  // viewer-only: ignore live player input
        std::cout << "[Replay] playback started from " << path
                  << " on " << m_currentMapPath
                  << " (" << m_replay.lastTick() << " ticks, result "
                  << m_replay.result() << ")\n";
    }

    void GameLogicManager::saveReplayToAppData() {
        if (m_replayMode != ReplayMode::Record || m_replaySaved) {
            return;
        }
        m_replaySaved = true;
        m_replay.setMetadata(resultName(m_world.gameResult()),
                             static_cast<std::uint64_t>(m_world.currentTick()));
        std::time_t now = std::time(nullptr);
        char stamp[32] {};
        std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", std::localtime(&now));
        const std::string path =
            core::app::SessionContext::replaysDir() + "/replay_" + stamp + ".json";
        if (m_replay.save(path)) {
            std::cout << "[Replay] saved to " << path << "\n";
        }
    }

    bool GameLogicManager::acceptPlayerCommand(const command::LogicCommand& c) {
        if (m_replayMode == ReplayMode::Play && !m_applyingReplay) {
            return false;  // live input is ignored while a replay plays
        }
        if (m_replayMode == ReplayMode::Record && !m_applyingReplay) {
            if (auto j = core::replay::serializeLogicCommand(c)) {
                m_replay.record(static_cast<std::uint64_t>(m_world.currentTick()), *j);
            }
        }
        return true;
    }

    void GameLogicManager::applyReplayCommands(const std::uint64_t tick) {
        const auto cmds = m_replay.commandsForTick(tick);
        if (cmds.empty()) {
            return;
        }
        // Dispatched outside the tick's world lock (each handler takes its own lock),
        // matching how live commands are drained before tick().
        m_applyingReplay = true;
        for (const auto* e : cmds) {
            if (auto cmd = core::replay::deserializeLogicCommand(e->cmd)) {
                m_router.dispatch(*cmd);
            }
        }
        m_applyingReplay = false;
    }
}
