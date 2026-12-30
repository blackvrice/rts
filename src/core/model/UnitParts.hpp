#pragma once

// Shared by the files that hold the parts of Unit (Unit.cpp, Unit_Effects.cpp, Unit_Work.cpp) and by nobody else.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/model/Vector2D.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"

namespace rts::core::model {
    // Positions are still stored as float; decisions made from them are Fixed.
    inline sim::FixedVec2 toFixed(const Vector2D& p) {
        return { sim::Fixed::fromFloat(p.x), sim::Fixed::fromFloat(p.y) };
    }

    inline int ticksOf(const float seconds) {
        return static_cast<int>(std::lround(seconds * static_cast<float>(sim::kLogicTickHz)));
    }

    // In integers, so that every machine rounds the same way.
    inline float percentOf(const float value, const int percent) {
        const std::int64_t raw = sim::Fixed::fromFloat(value).raw();
        return sim::Fixed::fromRaw(static_cast<std::int32_t>(raw * percent / 100)).toFloat();
    }

    // From one blow to the next when it strikes by that share faster (or slower, below 0). Whole ticks, rounded
    // up, or a little more speed would sometimes give nothing. In integers, since it decides the tick of a blow.
    constexpr int ticksAtSpeed(const sim::Fixed seconds, const sim::Fixed share) {
        // Seconds and shares are rounded to 1/65536, so a quotient that is whole may come out a little above.
        constexpr std::int64_t kRounding = sim::Fixed::kOne / 200;
        const std::int64_t raw = std::clamp(share.raw(), -sim::Fixed::kOne / 2, sim::Fixed::kOne * 6 / 10);
        const std::int64_t ticks = std::int64_t { seconds.raw() } * sim::kLogicTickHz * sim::Fixed::kOne /
                                   (sim::Fixed::kOne + raw);
        return static_cast<int>(std::max<std::int64_t>(1, (ticks - kRounding + sim::Fixed::kOne - 1) / sim::Fixed::kOne));
    }
}
