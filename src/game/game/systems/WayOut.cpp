#include "game/game/systems/WayOut.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/model/IGameElement.hpp"
#include "core/path/GridLine.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using sim::Fixed;
        using sim::FixedVec2;
        using walk::kWalkedMargin;
        using walk::toFixed;

        // Far enough to get out from between several buildings that stand close together.
        constexpr int kReachTiles = 8;

        struct Footprint {
            FixedVec2 center;
            FixedVec2 half;

            bool contains(const FixedVec2& p, const Fixed margin) const {
                return (p.x - center.x).abs() < half.x + margin && (p.y - center.y).abs() < half.y + margin;
            }
        };

        std::vector<Footprint> footprintsOf(const world::GameWorld& world) {
            std::vector<Footprint> footprints;
            for (const auto& element : world.getElements()) {
                const auto structure = std::dynamic_pointer_cast<model::IGameElement>(element);
                if (!structure || structure->getAction() == model::ActionType::Dead) {
                    continue;
                }
                if (const auto half = structure->bodyHalfExtents(); half.x > Fixed {}) {  // units have none
                    footprints.push_back({ toFixed(structure->getPosition()), half });
                }
            }
            return footprints;
        }
    }

    bool needsWayOut(const world::GameWorld& world, const model::Vector2D& from) {
        const auto start = world.gridTransform().worldToGrid(from);
        constexpr std::array<path::GridPos, 4> kSides {{ { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }};
        return world.isStructurePathBlocked(start.x, start.y) &&
               std::ranges::all_of(kSides, [&](const path::GridPos side) {
                   return world.gridQuery().isBlockedStatic({ start.x + side.x, start.y + side.y });
               });
    }

    std::optional<path::GridPos> findWayOut(const world::GameWorld& world, const model::Vector2D& from,
                                            const model::Vector2D& towards) {
        if (!needsWayOut(world, from)) {
            return std::nullopt;
        }

        const auto& transform = world.gridTransform();
        const auto start = transform.worldToGrid(from);
        const auto position = toFixed(from);
        const auto target = toFixed(towards);
        const auto tile = Fixed::fromFloat(transform.tileSize);
        const auto isTerrain = [&world](const path::GridPos cell) { return world.isTileBlocked(cell.x, cell.y); };
        const auto footprints = footprintsOf(world);
        const auto isOpen = [&](const FixedVec2& to) {
            return !walk::anyTileOnPath(position, to, kWalkedMargin, tile, isTerrain) &&
                   std::ranges::none_of(footprints, [&](const Footprint& body) {
                       // For a unit right at a wall only the wall itself is in the way.
                       const Fixed margin = body.contains(position, kWalkedMargin) ? Fixed {} : kWalkedMargin;
                       return path::segmentCrossesRect(position, to, body.center,
                                                       body.half + FixedVec2 { margin, margin });
                   });
        };

        std::optional<path::GridPos> best;
        std::int64_t bestDistance = 0;
        for (int y = start.y - kReachTiles; y <= start.y + kReachTiles; ++y) {
            for (int x = start.x - kReachTiles; x <= start.x + kReachTiles; ++x) {
                const path::GridPos cell { x, y };
                if (world.gridQuery().isBlockedStatic(cell)) {
                    continue;
                }
                const auto center = toFixed(transform.gridToWorldCenter(cell));
                const auto distance = walk::squaredDistance(center, target);
                if ((!best || distance < bestDistance) && isOpen(center)) {
                    best = cell;
                    bestDistance = distance;
                }
            }
        }
        return best;
    }
}
