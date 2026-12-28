#pragma once

#include <string>

namespace rts::core::app {
    // What the player chose for this computer. Never part of a match: nothing in the
    // simulation, a save or a replay may depend on it.
    struct UserSettings {
        static constexpr int kMaxVolume = 100;

        int volume { kMaxVolume };  // of every sound, 0..kMaxVolume
        std::string map {};         // id of the one chosen last in the lobby (data/maps.json)

        // Values that are missing or make no sense keep their default.
        static UserSettings load(const std::string& path);
        bool save(const std::string& path) const;
    };
}
