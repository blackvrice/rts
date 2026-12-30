#pragma once

#include <string>

#include "core/ui/HudMetrics.hpp"

namespace rts::core::app {
    // What the player chose for this computer. Never part of a match: nothing in the
    // simulation, a save or a replay may depend on it.
    struct UserSettings {
        static constexpr int kMaxVolume = 100;

        int volume { kMaxVolume };  // of every sound, 0..kMaxVolume
        std::string map {};         // id of the one chosen last in the lobby (data/maps.json)
        std::string mode {};        // id of the last MatchMode on a map for more than two

        bool uiFitsScreen { true };  // the HUD is as large as the screen asks for (core/ui/HudMetrics.hpp)
        int uiPercent { ui::kNormalUiPercent };  // and this much larger or smaller

        float hudScale(const model::Vector2D& screen) const { return ui::hudScale(screen, uiFitsScreen, uiPercent); }

        void changeUiSize(const int steps) { uiPercent = ui::validUiPercent(uiPercent + steps * ui::kUiPercentStep); }
        void resetUiSize() {
            uiFitsScreen = true;
            uiPercent = ui::kNormalUiPercent;
        }

        // Values that are missing or make no sense keep their default.
        static UserSettings load(const std::string& path);
        bool save(const std::string& path) const;
    };
}
