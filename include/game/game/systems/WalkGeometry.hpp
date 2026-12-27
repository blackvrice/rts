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

    // Orders places by how near they are to `goal` (smaller is better). Of equally near ones the
    // one on the left hand of whoever looks along `look` comes first, then the one farther along.
    // With "the upper one" or "the first one found" a map would not play the same from each of its
    // ends. All in whole pixels, or the rounding of the positions would decide between them.
    inline std::array<std::int32_t, 3> nearnessRank(
        const sim::FixedVec2& place, const sim::FixedVec2& goal, const sim::FixedVec2& look) {
        const sim::FixedVec2 gap = place - goal;
        const auto pixels = [](const sim::Fixed v) { return (v + sim::Fixed::fromFloat(0.5f)).toInt(); };
        const std::int64_t length = look.length().raw();
        // How far `gap` reaches along the direction (x, y), which is as long as `look`.
        const auto along = [&](const sim::Fixed x, const sim::Fixed y) {
            const std::int64_t product =
                std::int64_t { x.raw() } * gap.x.raw() + std::int64_t { y.raw() } * gap.y.raw();
            return length == 0 ? 0 : pixels(sim::Fixed::fromRaw(static_cast<std::int32_t>(product / length)));
        };
        return { pixels(gap.length()), along(-look.y, look.x), along(-look.x, -look.y) };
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
