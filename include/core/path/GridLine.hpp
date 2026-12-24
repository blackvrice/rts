#pragma once

#include <cstdint>

#include "core/path/GridTypes.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::path {
    // True when `isHit` accepts any tile the straight segment from `a` to `b` touches.
    // Walks tile border by tile border in 64-bit integers, so no tile is skipped
    // however thin the overlap. A segment through a tile corner touches both tiles
    // beside it, matching the rule that units never cut a blocked corner.
    template <typename IsHit>
    constexpr bool anyTileOnLine(
        const sim::FixedVec2 a, const sim::FixedVec2 b, const sim::Fixed tileSize, const IsHit& isHit) {
        const std::int64_t size = tileSize.raw();
        const std::int64_t ax = a.x.raw();
        const std::int64_t ay = a.y.raw();
        const auto tileOf = [size](const std::int64_t v) {
            return static_cast<int>(v / size - (v % size < 0 ? 1 : 0));  // floor
        };
        GridPos tile { tileOf(ax), tileOf(ay) };
        const GridPos last { tileOf(b.x.raw()), tileOf(b.y.raw()) };
        const int stepX = b.x < a.x ? -1 : 1;
        const int stepY = b.y < a.y ? -1 : 1;
        const std::int64_t lengthX = (b.x.raw() - ax) * stepX;
        const std::int64_t lengthY = (b.y.raw() - ay) * stepY;

        if (isHit(tile)) {
            return true;
        }
        while (!(tile == last)) {
            const std::int64_t toBorderX = ((tile.x + (stepX > 0 ? 1 : 0)) * size - ax) * stepX;
            const std::int64_t toBorderY = ((tile.y + (stepY > 0 ? 1 : 0)) * size - ay) * stepY;
            // toBorderX / lengthX against toBorderY / lengthY, without dividing.
            const std::int64_t reachX = toBorderX * lengthY;
            const std::int64_t reachY = toBorderY * lengthX;
            const bool alongX = tile.x != last.x && (tile.y == last.y || reachX <= reachY);
            const bool alongY = tile.y != last.y && (tile.x == last.x || reachY <= reachX);
            if (alongX && alongY &&
                (isHit(GridPos { tile.x + stepX, tile.y }) || isHit(GridPos { tile.x, tile.y + stepY }))) {
                return true;
            }
            tile.x += alongX ? stepX : 0;
            tile.y += alongY ? stepY : 0;
            if (isHit(tile)) {
                return true;
            }
        }
        return false;
    }

    // Compile-time self-checks on a grid of 10-unit tiles.
    namespace grid_line_checks {
        constexpr bool touches(const int ax, const int ay, const int bx, const int by, const GridPos wanted) {
            using sim::Fixed;
            return anyTileOnLine({ Fixed::fromInt(ax), Fixed::fromInt(ay) },
                                 { Fixed::fromInt(bx), Fixed::fromInt(by) },
                                 Fixed::fromInt(10),
                                 [wanted](const GridPos tile) { return tile == wanted; });
        }
        static_assert(touches(5, 5, 35, 5, { 2, 0 }) && !touches(5, 5, 35, 5, { 4, 0 }));
        static_assert(touches(35, 5, 5, 5, { 1, 0 }) && !touches(35, 5, 5, 5, { 1, 1 }));
        // A shallow slope clips the corner of the tile it leaves the row through.
        static_assert(touches(5, 5, 35, 14, { 2, 0 }) && touches(5, 5, 35, 14, { 2, 1 }));
        static_assert(!touches(5, 5, 35, 14, { 1, 1 }));
        // Straight through a corner: both tiles beside it count, in any direction.
        static_assert(touches(5, 5, 15, 15, { 1, 0 }) && touches(5, 5, 15, 15, { 0, 1 }));
        static_assert(touches(-5, -5, 5, 5, { -1, 0 }) && touches(-5, -5, 5, 5, { -1, -1 }));
    }
}
