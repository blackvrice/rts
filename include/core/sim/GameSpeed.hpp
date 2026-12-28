#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <iterator>

#include "core/sim/SimClock.hpp"

namespace rts::core::sim {
    // How fast a match runs, in percent. Only the time between two ticks changes: every tick still
    // advances the world by kFixedDeltaSeconds, so the same orders in the same ticks give the same match.
    inline constexpr int kNormalSpeed = 100;
    inline constexpr std::array kGameSpeeds { 50, 100, 150, 200 };

    // The nearest speed above or below `percent`, or `percent` when there is none.
    constexpr int fasterThan(const int percent) {
        const auto next = std::ranges::upper_bound(kGameSpeeds, percent);
        return next == kGameSpeeds.end() ? percent : *next;
    }
    constexpr int slowerThan(const int percent) {
        const auto same = std::ranges::lower_bound(kGameSpeeds, percent);
        return same == kGameSpeeds.begin() ? percent : *std::prev(same);
    }

    constexpr std::chrono::microseconds tickInterval(const int percent) {
        return std::chrono::microseconds { kLogicTickInterval } * kNormalSpeed / percent;
    }
}
