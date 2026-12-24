#pragma once

#include "core/sim/Fixed.hpp"

namespace rts::core::model {
    // How close to the center of its job a worker has to get.
    inline constexpr float kGatherReach = 72.0f;
    inline constexpr float kDropOffReach = 82.0f;
    inline constexpr float kBuildReach = 88.0f;

    // Where a worker has to stand to do its job: near the center of the thing, or right
    // at the edge of its footprint. On maps with large tiles a building is wider than any
    // of the reaches above, so the edge is all a worker can get to.
    struct WorkArea {
        sim::FixedVec2 center;
        sim::FixedVec2 halfExtents;
        sim::Fixed reach;

        // As close as a unit comes when it is pushed out of a structure's clearance.
        static constexpr sim::Fixed kTouch = sim::Fixed::fromInt(16);

        constexpr bool isTouching(const sim::FixedVec2 p) const noexcept {
            const sim::FixedVec2 away = p - center;
            return away.x.abs() <= halfExtents.x + kTouch && away.y.abs() <= halfExtents.y + kTouch;
        }

        // Where a straight walk toward the center ends; `from` itself when that is
        // already close enough.
        constexpr sim::FixedVec2 stopFrom(const sim::FixedVec2 from) const noexcept {
            const sim::FixedVec2 way = center - from;
            const sim::Fixed distance = way.length();
            // Part of the way until one axis is within the touching distance.
            const auto untilTouch = [distance](const sim::Fixed along, const sim::Fixed limit) {
                return along <= limit ? sim::Fixed {} : distance * ((along - limit) / along);
            };
            const sim::Fixed x = untilTouch(way.x.abs(), halfExtents.x + kTouch);
            const sim::Fixed y = untilTouch(way.y.abs(), halfExtents.y + kTouch);
            const sim::Fixed toTouch = x > y ? x : y;
            const sim::Fixed toReach = distance - reach;
            const sim::Fixed walk = toReach < toTouch ? toReach : toTouch;
            return walk > sim::Fixed {} ? sim::stepToward(from, center, walk) : from;
        }
    };

    // Compile-time self-checks.
    namespace work_area_checks {
        constexpr sim::FixedVec2 at(const int x, const int y) {
            return { sim::Fixed::fromInt(x), sim::Fixed::fromInt(y) };
        }
        // Small body: the reach counts. Wide body: its edge does, whatever the direction.
        constexpr WorkArea kSmall { at(0, 0), at(32, 32), sim::Fixed::fromInt(80) };
        constexpr WorkArea kWide { at(0, 0), at(128, 128), sim::Fixed::fromInt(80) };
        static_assert(kSmall.stopFrom(at(160, 0)) == at(80, 0) && kSmall.stopFrom(at(0, 79)) == at(0, 79));
        static_assert(kWide.stopFrom(at(288, 0)) == at(144, 0));
        static_assert((kWide.stopFrom(at(-288, 288)) - at(-144, 144)).length() < sim::Fixed::fromInt(1));
        static_assert(kWide.stopFrom(at(140, 100)) == at(140, 100) && kWide.isTouching(at(140, 100)));
    }
}
