#include "game/game/systems/StandingCrowd.hpp"

#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    std::vector<std::uint8_t> crowdedCells(
        const world::GridTransform& transform,
        const path::GridRegion& region,
        const std::vector<UnitBody>& bodies,
        const sim::Fixed ownRadius,
        const sim::Fixed grazeAllowance) {
        std::vector<std::uint8_t> crowded(region.cellCount(), 0u);
        for (const auto& body : bodies) {
            const sim::Fixed clearance = ownRadius + body.radius - grazeAllowance;
            const sim::FixedVec2 box { clearance, clearance };
            const auto from = transform.worldToGrid(walk::toWorld(body.position - box));
            const auto to = transform.worldToGrid(walk::toWorld(body.position + box));
            for (int y = from.y; y <= to.y; ++y) {
                for (int x = from.x; x <= to.x; ++x) {
                    const path::GridPos cell { x, y };
                    if (region.contains(cell) &&
                        (walk::toFixed(transform.gridToWorldCenter(cell)) - body.position).length() < clearance) {
                        crowded[region.indexOf(cell)] = 1u;
                    }
                }
            }
        }
        return crowded;
    }
}
