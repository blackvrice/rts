#include "game/game/systems/AttackRoutePlanner.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/path/GridSearch.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using path::GridRegion;
        using path::GridSearch;
        using path::kStraightCost;
        using sim::Fixed;
        using sim::FixedVec2;
        using walk::anyTileOnPath;
        using walk::kPlannedMargin;
        using walk::kWalkedMargin;
        using walk::toFixed;
        using walk::toWorld;

        // Room for the walk itself, both around the ring of attackers and around the
        // unit, which may first have to back off from what it is stuck on.
        constexpr int kWalkMargin = 192;
        // Farther out than this the unit is still traveling, not queueing for a spot.
        constexpr int kMaxStartDistance = 640;

        // Where the straight chase of updateAttack comes to a stop.
        FixedVec2 chaseEnd(const model::Unit& unit, const model::IGameElement& target) {
            const FixedVec2 position = toFixed(unit.getPosition());
            const FixedVec2 nearest = sim::clampToRect(
                position, toFixed(target.getPosition()), target.bodyHalfExtents());
            const Fixed walk = unit.distanceToBody(target) - unit.chaseStopDistance(target);
            return walk > Fixed {} ? sim::stepToward(position, nearest, walk) : position;
        }

        struct Body {
            FixedVec2 position;
            Fixed radius;
        };

        bool overlapsAny(const std::vector<Body>& bodies, const FixedVec2& spot, const Fixed ownRadius) {
            return std::any_of(bodies.begin(), bodies.end(), [&](const Body& body) {
                return (spot - body.position).length() < ownRadius + body.radius;
            });
        }

        // Units standing still are obstacles. Units on their own attack route only
        // reserve the spot they are walking to; other travelers will be gone soon.
        struct Crowd {
            std::vector<Body> standing;
            std::vector<Body> reserved;
        };

        Crowd crowdAround(const world::GameWorld& world, const model::Unit& unit,
                          const model::IGameElement& target) {
            Crowd crowd;
            for (const auto& element : world.getElements()) {
                const auto other = std::dynamic_pointer_cast<model::Unit>(element);
                if (!other || other.get() == &unit || other.get() == &target) {
                    continue;
                }
                switch (other->getAction()) {
                    case model::ActionType::Dead:
                    case model::ActionType::Move:
                    case model::ActionType::Patrol:
                    case model::ActionType::Gather:
                        continue;
                    default:
                        break;
                }
                const Fixed radius = Fixed::fromFloat(other->getCollisionRadius());
                if (other->hasAttackRoute()) {
                    crowd.reserved.push_back({ toFixed(other->finalTargetWorld()), radius });
                } else {
                    crowd.standing.push_back({ toFixed(other->getPosition()), radius });
                }
            }
            return crowd;
        }

        // Cells whose center would put this unit's body into a standing one. Cell
        // centers miss the real gaps by up to half a tile, which would wall in a unit
        // that only has to step back, so a graze is let through: separation pushes
        // the two bodies apart as the unit passes.
        std::vector<std::uint8_t> crowdedCells(const world::GridTransform& transform, const GridRegion& region,
                                               const std::vector<Body>& standing, const Fixed ownRadius) {
            const Fixed grazeAllowance = Fixed::fromFloat(transform.tileSize) / Fixed::fromInt(4);
            std::vector<std::uint8_t> crowded(region.cellCount(), 0u);
            for (const auto& body : standing) {
                const Fixed clearance = ownRadius + body.radius - grazeAllowance;
                const FixedVec2 box { clearance, clearance };
                const auto from = transform.worldToGrid(toWorld(body.position - box));
                const auto to = transform.worldToGrid(toWorld(body.position + box));
                for (int y = from.y; y <= to.y; ++y) {
                    for (int x = from.x; x <= to.x; ++x) {
                        const path::GridPos cell { x, y };
                        if (region.contains(cell) &&
                            (toFixed(transform.gridToWorldCenter(cell)) - body.position).length() < clearance) {
                            crowded[region.indexOf(cell)] = 1u;
                        }
                    }
                }
            }
            return crowded;
        }

        // What both kinds of route need to know about one unit and its target.
        struct Planner {
            const world::GameWorld& world;
            const model::Unit& unit;
            const model::IGameElement& target;
            const CollisionSystem& collision;

            const world::GridTransform& transform = world.gridTransform();
            const path::IGridQuery& grid = world.gridQuery();
            const Fixed tile = Fixed::fromFloat(transform.tileSize);
            const FixedVec2 position = toFixed(unit.getPosition());
            const path::GridPos start = transform.worldToGrid(unit.getPosition());
            const FixedVec2 targetCenter = toFixed(target.getPosition());
            const FixedVec2 half = target.bodyHalfExtents();
            const Fixed reach = unit.chaseStopDistance(target);
            const Fixed ownRadius = Fixed::fromFloat(unit.getCollisionRadius());
            const Crowd crowd = crowdAround(world, unit, target);

            FixedVec2 centerOf(const path::GridPos cell) const {
                return toFixed(transform.gridToWorldCenter(cell));
            }
            Fixed distanceToTarget(const FixedVec2& p) const {
                return (sim::clampToRect(p, targetCenter, half) - p).length();
            }
            path::GridPos cellOf(const FixedVec2& p) const {
                return transform.worldToGrid(toWorld(p));
            }

            // The spot reached by walking straight at the target from this cell. Path
            // cells keep whole tiles clear of buildings, so on coarse grids the last bit
            // of the way in (at most two tiles) has no cell of its own.
            std::optional<FixedVec2> spotFrom(const path::GridPos cell) const {
                const FixedVec2 center = centerOf(cell);
                const Fixed gap = distanceToTarget(center) - reach;
                if (gap <= Fixed {}) {
                    return center;
                }
                if (gap > tile + tile) {
                    return std::nullopt;
                }
                const FixedVec2 spot =
                    sim::stepToward(center, sim::clampToRect(center, targetCenter, half), gap);
                const auto isTerrain = [this](const path::GridPos c) { return world.isTileBlocked(c.x, c.y); };
                if (anyTileOnPath(center, spot, kPlannedMargin, tile, isTerrain)) {
                    return std::nullopt;
                }
                return spot;
            }

            std::optional<AttackRoute> toFreeSpot() const;
            std::optional<AttackRoute> toWeaponRange(std::optional<Fixed> maxWalk, int& cellsLeft) const;
        };

        std::optional<AttackRoute> Planner::toFreeSpot() const {
            const Fixed walkMargin = Fixed::fromInt(kWalkMargin);
            const FixedVec2 aroundUnit { walkMargin, walkMargin };
            const FixedVec2 aroundTarget { half.x + reach + walkMargin, half.y + reach + walkMargin };
            const auto unitLow = cellOf(position - aroundUnit);
            const auto unitHigh = cellOf(position + aroundUnit);
            const auto targetLow = cellOf(targetCenter - aroundTarget);
            const auto targetHigh = cellOf(targetCenter + aroundTarget);
            const GridRegion region = GridRegion::between(
                { std::min(unitLow.x, targetLow.x), std::min(unitLow.y, targetLow.y) },
                { std::max(unitHigh.x, targetHigh.x), std::max(unitHigh.y, targetHigh.y) });
            const auto crowded = crowdedCells(transform, region, crowd.standing, ownRadius);

            const auto extraCost = [&](const path::GridPos cell) {
                return crowded[region.indexOf(cell)] || grid.isBlockedStatic(cell)
                           ? GridSearch::kBlocked : 0;
            };
            const auto nearestFirst = [](const path::GridPos) { return 0; };
            std::optional<FixedVec2> spot;
            const auto isFreeSpot = [&](const path::GridPos cell) {
                spot = spotFrom(cell);
                return spot && !overlapsAny(crowd.reserved, *spot, ownRadius) &&
                       !overlapsAny(crowd.standing, *spot, ownRadius) &&
                       collision.canMoveUnitTo(world, unit, toWorld(*spot));
            };
            GridSearch search(region, start);
            const auto goal = search.run(extraCost, nearestFirst, isFreeSpot);
            if (!goal) {
                return std::nullopt;
            }
            return AttackRoute { search.pathTo(*goal), toWorld(*spot) };
        }

        std::optional<AttackRoute> Planner::toWeaponRange(
            const std::optional<Fixed> maxWalk, int& cellsLeft) const {
            path::GridPos low { 0, 0 };
            path::GridPos high { world.gridWidth() - 1, world.gridHeight() - 1 };
            int maxCost = std::numeric_limits<int>::max();
            if (maxWalk) {
                const int tiles = (*maxWalk / tile).toInt();
                maxCost = tiles * kStraightCost;
                low = { std::max(low.x, start.x - tiles), std::max(low.y, start.y - tiles) };
                high = { std::min(high.x, start.x + tiles), std::min(high.y, start.y + tiles) };
            }
            const GridRegion region = GridRegion::between(low, high);
            if (!region.contains(start)) {
                return std::nullopt;
            }

            // Standing units only make a cell expensive, since they may leave: about as
            // much as walking around a small group. With no other way, a unit queues.
            constexpr int kCrowdedCost = 2 * kStraightCost;
            const auto crowded = crowdedCells(transform, region, crowd.standing, ownRadius);
            const auto extraCost = [&](const path::GridPos cell) {
                if (grid.isBlockedStatic(cell)) {
                    return GridSearch::kBlocked;
                }
                return crowded[region.indexOf(cell)] ? kCrowdedCost : 0;
            };

            // Every goal lies in this box: weapon reach plus the two tiles of spotFrom.
            const Fixed outer = reach + tile + tile;
            const auto goalLow = cellOf(targetCenter - half - FixedVec2 { outer, outer });
            const auto goalHigh = cellOf(targetCenter + half + FixedVec2 { outer, outer });
            const auto toGoalBox = [&](const path::GridPos cell) {
                const int dx = std::max({ goalLow.x - cell.x, cell.x - goalHigh.x, 0 });
                const int dy = std::max({ goalLow.y - cell.y, cell.y - goalHigh.y, 0 });
                return path::openWalkCost(dx, dy);
            };

            std::optional<FixedVec2> spot;
            path::GridPos closest = start;
            const auto squaredDistance = [&](const path::GridPos cell) {
                const FixedVec2 center = centerOf(cell);
                const FixedVec2 gap = sim::clampToRect(center, targetCenter, half) - center;
                return std::int64_t { gap.x.raw() } * gap.x.raw() + std::int64_t { gap.y.raw() } * gap.y.raw();
            };
            std::int64_t closestDistance = squaredDistance(start);
            const auto isInReach = [&](const path::GridPos cell) {
                // A taken cell is no place to end up at: units sent after something out of
                // reach line up along the shore instead of pushing for the same spot.
                if (const auto distance = squaredDistance(cell);
                    distance < closestDistance && !crowded[region.indexOf(cell)]) {
                    closestDistance = distance;
                    closest = cell;
                }
                if (toGoalBox(cell) != 0) {
                    return false;
                }
                spot = spotFrom(cell);
                // Structures only: whoever stands there is dealt with on arrival.
                return spot.has_value() && collision.canApplyUnitSeparationTo(world, unit, toWorld(*spot));
            };

            GridSearch search(region, start);
            const auto goal = search.run(extraCost, toGoalBox, isInReach, maxCost);
            cellsLeft -= search.visited();
            if (goal) {
                return AttackRoute { search.pathTo(*goal), toWorld(*spot) };
            }
            if (maxWalk || closest == start) {
                return std::nullopt;
            }
            return AttackRoute { search.pathTo(closest), transform.gridToWorldCenter(closest), false };
        }
    }

    bool chaseCrossesTerrain(
        const world::GameWorld& world, const model::Unit& unit, const model::IGameElement& target) {
        const auto& transform = world.gridTransform();
        const auto isTerrain = [&world](const path::GridPos cell) {
            return world.isTileBlocked(cell.x, cell.y);
        };
        if (isTerrain(transform.worldToGrid(unit.getPosition()))) {
            return false;
        }
        return anyTileOnPath(toFixed(unit.getPosition()), chaseEnd(unit, target), kWalkedMargin,
                             Fixed::fromFloat(transform.tileSize), isTerrain);
    }

    bool isChaseClear(
        const world::GameWorld& world, const model::Unit& unit, const model::IGameElement& target) {
        return !anyTileOnPath(
            toFixed(unit.getPosition()), chaseEnd(unit, target), kWalkedMargin,
            Fixed::fromFloat(world.gridTransform().tileSize),
            [&world](const path::GridPos cell) { return world.gridQuery().isBlockedStatic(cell); });
    }

    std::optional<AttackRoute> planAttackRoute(
        const world::GameWorld& world,
        const model::Unit& unit,
        const model::IGameElement& target,
        const CollisionSystem& collision,
        const std::optional<sim::Fixed> maxWalk,
        int& cellsLeft) {
        const Planner planner { world, unit, target, collision };
        const bool queueing =
            dynamic_cast<const model::Building*>(&target) != nullptr &&
            planner.distanceToTarget(planner.position) <= planner.reach + Fixed::fromInt(kMaxStartDistance) &&
            !chaseCrossesTerrain(world, unit, target);
        return queueing ? planner.toFreeSpot() : planner.toWeaponRange(maxWalk, cellsLeft);
    }
}
