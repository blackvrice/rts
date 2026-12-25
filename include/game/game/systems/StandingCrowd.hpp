#pragma once

#include <cstdint>
#include <vector>

#include "core/path/GridSearch.hpp"
#include "core/sim/Fixed.hpp"
#include "core/world/GridTransform.hpp"

namespace rts::core::manager {
    // A unit as an obstacle for others.
    struct UnitBody {
        sim::FixedVec2 position;
        sim::Fixed radius;
    };

    // The cells whose center puts a unit of `ownRadius` more than `grazeAllowance` into one
    // of the bodies: 1 at region.indexOf(cell), 0 everywhere else.
    std::vector<std::uint8_t> crowdedCells(
        const world::GridTransform& transform,
        const path::GridRegion& region,
        const std::vector<UnitBody>& bodies,
        sim::Fixed ownRadius,
        sim::Fixed grazeAllowance);
}
