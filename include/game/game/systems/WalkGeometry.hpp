#pragma once

// Straight walks past terrain, shared by the planners that decide when a unit has to
// leave its straight line (AttackRoutePlanner, WorkRoutePlanner).

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

#include "core/model/Vector2D.hpp"
#include "core/path/GridLine.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::manager::walk {
    // Positions are stored as float; everything decided from them is Fixed.
    inline sim::FixedVec2 toFixed(const model::Vector2D& p) {
        return { sim::Fixed::fromFloat(p.x), sim::Fixed::fromFloat(p.y) };
    }

    inline model::Vector2D toWorld(const sim::FixedVec2& p) {
        return { p.x.toFloat(), p.y.toFloat() };
    }

    // Only good for comparing: the unit is raw Fixed steps, squared.
    inline std::int64_t squaredDistance(const sim::FixedVec2& a, const sim::FixedVec2& b) {
        const sim::FixedVec2 gap = a - b;
        return std::int64_t { gap.x.raw() } * gap.x.raw() + std::int64_t { gap.y.raw() } * gap.y.raw();
    }

    // Planned walks keep a little farther from obstacles than running ones have to, so
    // a unit at the end of its route (up to 1 px off) finds the rest of the way clear.
    inline constexpr sim::Fixed kWalkedMargin = sim::Fixed::fromInt(2);
    inline constexpr sim::Fixed kPlannedMargin = sim::Fixed::fromInt(4);

    // anyTileOnLine for a path `margin` wide to each side: rounding while walking
    // must not turn a line just past a corner into a step onto it.
    template <typename IsHit>
    bool anyTileOnPath(const sim::FixedVec2& from, const sim::FixedVec2& to, const sim::Fixed margin,
                       const sim::Fixed tile, const IsHit& isHit) {
        constexpr std::array<std::pair<int, int>, 4> kCorners {{ { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } }};
        return std::any_of(kCorners.begin(), kCorners.end(), [&](const auto& corner) {
            const sim::FixedVec2 offset { sim::Fixed::fromInt(corner.first) * margin,
                                          sim::Fixed::fromInt(corner.second) * margin };
            return path::anyTileOnLine(from + offset, to + offset, tile, isHit);
        });
    }
}
