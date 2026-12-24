#pragma once

#include <cstdint>

#include "core/path/GridTypes.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::path {
    // The tile a coordinate lies in; rounds down for negative ones, too.
    constexpr int tileOf(const sim::Fixed v, const sim::Fixed tileSize) {
        const int raw = v.raw();
        const int size = tileSize.raw();
        return raw / size - (raw % size < 0 ? 1 : 0);
    }

    // True when the straight segment from `a` to `b` runs through the inside of a
    // rectangle; touching its edge does not count. Exact, in 64-bit integers.
    constexpr bool segmentCrossesRect(
        const sim::FixedVec2 a, const sim::FixedVec2 b,
        const sim::FixedVec2 center, const sim::FixedVec2 halfExtents) {
        const auto apart = [](const sim::Fixed from, const sim::Fixed to, const sim::Fixed mid, const sim::Fixed half) {
            return (from <= mid - half && to <= mid - half) || (from >= mid + half && to >= mid + half);
        };
        if (apart(a.x, b.x, center.x, halfExtents.x) || apart(a.y, b.y, center.y, halfExtents.y)) {
            return false;
        }
        // The rectangle lies on one side of the line exactly when its center is farther
        // from the line than its corners reach. Both sides are scaled by the length.
        const std::int64_t dx = (b.x - a.x).raw();
        const std::int64_t dy = (b.y - a.y).raw();
        if (dx == 0 && dy == 0) {
            return true;
        }
        const std::int64_t side = dx * (center.y - a.y).raw() - dy * (center.x - a.x).raw();
        const std::int64_t corner = (dy < 0 ? -dy : dy) * halfExtents.x.raw() + (dx < 0 ? -dx : dx) * halfExtents.y.raw();
        return (side < 0 ? -side : side) < corner;
    }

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
        GridPos tile { tileOf(a.x, tileSize), tileOf(a.y, tileSize) };
        const GridPos last { tileOf(b.x, tileSize), tileOf(b.y, tileSize) };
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

        // Against the rectangle from (10, 10) to (30, 20).
        constexpr bool crosses(const int ax, const int ay, const int bx, const int by) {
            using sim::Fixed;
            return segmentCrossesRect({ Fixed::fromInt(ax), Fixed::fromInt(ay) },
                                      { Fixed::fromInt(bx), Fixed::fromInt(by) },
                                      { Fixed::fromInt(20), Fixed::fromInt(15) },
                                      { Fixed::fromInt(10), Fixed::fromInt(5) });
        }
        static_assert(crosses(0, 15, 40, 15) && crosses(20, 0, 20, 40) && crosses(15, 12, 16, 13));
        static_assert(crosses(0, 5, 20, 15) && crosses(20, 15, 0, 5));
        // Along an edge, short of it, and past a corner.
        static_assert(!crosses(0, 10, 40, 10) && !crosses(0, 15, 9, 15) && !crosses(0, 15, 14, 0));
    }
}
