#pragma once

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "core/app/MatchConfig.hpp"
#include "core/app/UserSettings.hpp"

namespace rts::core::app {
    // Process-wide handoff between scenes (the DI scopes are torn down on scene
    // change, so a few cross-scene values live here instead). Currently: the replay
    // the lobby asked the next Game scene to play back, whether to go on from the
    // quick-save, and the replay storage dir.
    class SessionContext {
    public:
        static SessionContext& instance() {
            static SessionContext ctx;
            return ctx;
        }

        // Settings for the next Game scene. Persists across scene changes so a
        // restart or lobby round-trip keeps the same rules until something
        // (the future skirmish lobby) overwrites it.
        MatchConfig& matchConfig() { return m_matchConfig; }
        void setMatchConfig(MatchConfig config) { m_matchConfig = std::move(config); }

        void setReplayToPlay(std::string path) { m_replayToPlay = std::move(path); }
        // Returns the requested replay path once, then clears it (so the next live
        // match records normally).
        std::optional<std::string> takeReplayToPlay() {
            auto v = m_replayToPlay;
            m_replayToPlay.reset();
            return v;
        }

        // Asks the next Game scene to go on from the quick-save instead of starting a match.
        void setSaveToContinue() { m_continueSave = true; }
        bool takeSaveToContinue() { return std::exchange(m_continueSave, false); }

        // The main loop closes the window.
        void requestExit() { m_exitRequested = true; }
        bool exitRequested() const { return m_exitRequested; }

        // AppData replay folder (created on demand): %LOCALAPPDATA%/RTS/replays,
        // falling back to ./replays when the env var is unavailable.
        static std::string replaysDir() {
            const auto base = userDir() / "replays";
            std::error_code ec;
            std::filesystem::create_directories(base, ec);
            return base.string();
        }

        const UserSettings& settings() const { return m_settings; }
        // Takes effect at once and is kept for the next start of the game.
        void changeSettings(const UserSettings& settings) {
            m_settings = settings;
            m_settings.save(m_settingsPath);
        }
        // Tests keep the player's own settings out of reach with a file of their own.
        void useSettingsFile(std::string path) {
            m_settingsPath = std::move(path);
            m_settings = UserSettings::load(m_settingsPath);
        }

    private:
        static std::filesystem::path userDir() {
            for (const char* name : { "LOCALAPPDATA", "APPDATA" }) {
                if (const char* base = std::getenv(name); base && *base) {
                    return std::filesystem::path(base) / "RTS";
                }
            }
            return {};
        }

        std::optional<std::string> m_replayToPlay;
        bool m_continueSave { false };
        bool m_exitRequested { false };
        MatchConfig m_matchConfig { MatchConfig::fromEnvironment() };
        std::string m_settingsPath { (userDir() / "settings.json").string() };
        UserSettings m_settings { UserSettings::load(m_settingsPath) };
    };
}
