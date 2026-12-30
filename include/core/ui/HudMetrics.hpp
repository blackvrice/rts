#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"

// How large the HUD is. Everything of it is laid out in units of the design, in which plain text is 16 high, and
// drawn `scale` times as large. The drawing, the areas that take the mouse and the camera all ask here, so none of
// them can disagree. Nothing here changes the world: units, buildings and the camera do not read it.
namespace rts::core::ui {
    // Sizes of the text by what it is for, in units of the design (pixels at 1920x1080 and 100%).
    struct HudTypography {
        static constexpr float base = 16.0f;
        static constexpr float resourceName = 16.0f;
        static constexpr float resourceAmount = 18.0f;
        static constexpr float population = 18.0f;
        static constexpr float unitName = 20.0f;
        static constexpr float buildingName = 20.0f;
        static constexpr float health = 17.0f;
        static constexpr float stats = 16.0f;  // attack and armour
        static constexpr float range = 16.0f;
        static constexpr float effects = 16.0f;  // what it does and what it is good against
        static constexpr float panelTitle = 18.0f;
        static constexpr float commandButton = 16.0f;
        static constexpr float hotkey = 15.0f;
        static constexpr float queue = 16.0f;
        static constexpr float progress = 16.0f;
        static constexpr float tooltipTitle = 20.0f;
        static constexpr float tooltipText = 17.0f;
        static constexpr float systemMessage = 20.0f;
        static constexpr float warning = 24.0f;
        static constexpr float resultTitle = 36.0f;
        static constexpr float resultText = 18.0f;
        static constexpr float resultNote = 20.0f;
        static constexpr float resultGraph = 16.0f;
        static constexpr float menuTitle = 28.0f;
        static constexpr float menuHint = 18.0f;
        static constexpr float menuButton = 20.0f;
        static constexpr float idleCount = 20.0f;
        static constexpr float debug = 18.0f;
        // From one line of plain text to the next.
        static constexpr float lineHeight(const float size) { return std::ceil(size * 1.4f); }
    };

    // Height of plain text that suits the screen. A wide screen is as good as its height, a tall one as its width.
    inline float autoTextSize(const model::Vector2D& screen) {
        constexpr std::array<std::pair<float, float>, 6> kSizes { {
            { 720.0f, 14.0f }, { 768.0f, 14.0f }, { 900.0f, 15.0f }, { 1080.0f, 16.0f }, { 1440.0f, 20.0f }, { 2160.0f, 32.0f }
        } };
        const float height = std::min(screen.y, screen.x * 9.0f / 16.0f);
        if (height <= kSizes.front().first) return kSizes.front().second;  // smaller could not be read
        for (std::size_t i = 1; i < kSizes.size(); ++i) {
            const auto [from, small] = kSizes[i - 1];
            const auto [to, large] = kSizes[i];
            if (height <= to) return small + (large - small) * (height - from) / (to - from);
        }
        return kSizes.back().second * height / kSizes.back().first;
    }

    inline constexpr int kLeastUiPercent = 80, kMostUiPercent = 150, kUiPercentStep = 5, kNormalUiPercent = 100;

    // To the nearest step the player can choose.
    inline int validUiPercent(const int percent) {
        const int steps = (std::clamp(percent, kLeastUiPercent, kMostUiPercent) + kUiPercentStep / 2) / kUiPercentStep;
        return steps * kUiPercentStep;
    }

    // Windows has no say in it: the window is counted in real pixels already (Win32Window).
    inline float hudScale(const model::Vector2D& screen, const bool automatic = true, const int percent = kNormalUiPercent) {
        const float fitting = automatic ? autoTextSize(screen) / HudTypography::base : 1.0f;
        return fitting * static_cast<float>(validUiPercent(percent)) / 100.0f;
    }

    struct HudLayout {
        model::Vector2D screen;  // the whole of it, in units of the design like the rest
        model::Rect console, minimap, status, command, idleWorkers;
        bool compact;            // little room: the texts are fewer and closer together
    };

    inline float designConsoleHeight(const model::Vector2D& design) {
        // A command button needs room for its picture over its name, unless there is hardly any screen left.
        return std::round(std::clamp(design.y * 0.265f, design.y < 640.0f ? 204.0f : 244.0f, 290.0f));
    }

    inline HudLayout hudLayout(const model::Vector2D& screen, const float scale) {
        const model::Vector2D design { screen.x / scale, screen.y / scale };
        const bool compact = design.x < 1240.0f || design.y < 640.0f;
        const float margin = compact ? 8.0f : 14.0f;
        const float top = design.y - designConsoleHeight(design), bottom = design.y - margin;
        const float map = std::round(std::clamp(design.x * 0.18f, 190.0f, 340.0f));
        const float commands = std::round(std::clamp(design.x * 0.235f, std::min(330.0f, design.x * 0.36f), 440.0f));
        HudLayout result { .screen = design, .compact = compact };
        result.console = { { 0.0f, top }, design };
        result.minimap = { { margin, top + margin }, { margin + map, bottom } };
        result.command = { { design.x - margin - commands, top + margin }, { design.x - margin, bottom } };
        result.status = { { result.minimap.right() + margin, top + margin }, { result.command.left() - margin, bottom } };
        // Above the minimap, clear of the strip along the border that scrolls the camera.
        constexpr float kIdle = 64.0f;
        const model::Vector2D idle { std::max(24.0f, 24.0f / scale), top - 12.0f - kIdle };
        result.idleWorkers = { idle, { idle.x + kIdle, idle.y + kIdle } };
        return result;
    }

    // How much of the screen the console covers, in pixels.
    inline float consoleHeight(const model::Vector2D& screen, const float scale) {
        return designConsoleHeight({ screen.x / scale, screen.y / scale }) * scale;
    }

    inline model::Rect scaled(const model::Rect& rect, const float by) {
        return { { rect.left() * by, rect.top() * by }, { rect.right() * by, rect.bottom() * by } };
    }
}
