#include "game/game/systems/WorkRoutePlanner.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

#include "core/model/IGameElement.hpp"
#include "core/path/GridLine.hpp"
#include "core/path/GridSearch.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using model::WorkArea;
        using sim::Fixed;
        using sim::FixedVec2;
        using walk::toFixed;
        using walk::toWorld;

        Fixed tileSizeOf(const world::GameWorld& world) {
            return Fixed::fromFloat(world.gridTransform().tileSize);
        }

        bool isTerrainOnPath(const world::GameWorld& world, const FixedVec2& from, const FixedVec2& to,
                             const Fixed margin) {
            return walk::anyTileOnPath(from, to, margin, tileSizeOf(world), [&world](const path::GridPos cell) {
                return world.isTileBlocked(cell.x, cell.y);
            });
        }

        // Structures are not aligned to the grid on every map, so a worker may only get
        // within two tiles of its spot by whole free cells. The rest it walks straight.
        std::optional<FixedVec2> spotNear(const FixedVec2& cellCenter, const WorkArea& area, const Fixed tile) {
            const FixedVec2 spot = area.stopFrom(cellCenter);
            return (spot - cellCenter).length() <= tile + tile ? std::optional(spot) : std::nullopt;
        }

        // The cells spotNear can accept.
        path::GridRegion cellsAround(const world::GameWorld& world, const WorkArea& area) {
            const Fixed tile = tileSizeOf(world);
            const auto extent = [&](const Fixed half) {
                return std::max(area.reach, half + WorkArea::kTouch) + tile + tile;
            };
            const FixedVec2 box { extent(area.halfExtents.x), extent(area.halfExtents.y) };
            const auto& transform = world.gridTransform();
            return path::GridRegion::between(transform.worldToGrid(toWorld(area.center - box)),
                                             transform.worldToGrid(toWorld(area.center + box)));
        }
    }

    WorkRoutePlanner::WorkRoutePlanner(const world::GameWorld& world)
        : m_world(world) {
        for (const auto& element : world.getElements()) {
            const auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!gameElement || gameElement->getAction() == model::ActionType::Dead) {
                continue;
            }
            if (const auto half = gameElement->bodyHalfExtents(); half.x > Fixed {}) {
                m_structures.push_back({ toFixed(gameElement->getPosition()), half });
            }
        }
    }

    bool WorkRoutePlanner::isStructureOnPath(const FixedVec2& from, const FixedVec2& to, const Fixed margin,
                                             const FixedVec2* own) const {
        const auto contains = [&from](const FixedVec2& center, const FixedVec2& half) {
            const FixedVec2 away = from - center;
            return away.x.abs() < half.x && away.y.abs() < half.y;
        };
        return std::any_of(m_structures.begin(), m_structures.end(), [&](const Footprint& structure) {
            if ((own && structure.center == *own) || contains(structure.center, structure.halfExtents)) {
                return false;  // the target itself, or CollisionSystem is pushing the worker out
            }
            const FixedVec2 wide = structure.halfExtents + FixedVec2 { margin, margin };
            // Right next to a wall already: only the wall itself is in the way.
            return path::segmentCrossesRect(from, to, structure.center,
                                            contains(structure.center, wide) ? structure.halfExtents : wide);
        });
    }

    bool WorkRoutePlanner::isClear(const model::Vector2D& from, const WorkArea& area) const {
        const auto cell = m_world.gridTransform().worldToGrid(from);
        if (m_world.isTileBlocked(cell.x, cell.y)) {
            return true;
        }
        const FixedVec2 start = toFixed(from);
        const FixedVec2 stop = area.stopFrom(start);
        return stop == start || (!isTerrainOnPath(m_world, start, stop, walk::kWalkedMargin) &&
                                 !isStructureOnPath(start, stop, walk::kWalkedMargin, &area.center));
    }

    bool WorkRoutePlanner::isBlocked(const model::Vector2D& from, const path::GridPos next) const {
        return isStructureOnPath(toFixed(from), toFixed(m_world.gridTransform().gridToWorldCenter(next)),
                                 Fixed {}, nullptr);
    }

    std::optional<WorkRoute> WorkRoutePlanner::plan(const model::Vector2D& from,
                                                    const std::vector<WorkArea>& areas,
                                                    int& cellsLeft) const {
        const auto& transform = m_world.gridTransform();
        const Fixed tile = tileSizeOf(m_world);
        const auto region = path::GridRegion::between(
            { 0, 0 }, { m_world.gridWidth() - 1, m_world.gridHeight() - 1 });
        const auto start = transform.worldToGrid(from);
        if (!region.contains(start)) {
            return std::nullopt;
        }
        const auto centerOf = [&transform](const path::GridPos cell) {
            return toFixed(transform.gridToWorldCenter(cell));
        };

        std::vector<std::uint8_t> occupied;
        const auto firstTile = [&tile](const Fixed v) { return path::tileOf(v, tile); };
        const auto lastTile = [&tile](const Fixed v) { return path::tileOf(v - Fixed::fromRaw(1), tile); };
        const auto occupy = [&](const auto& isTaken) {
            occupied.assign(region.cellCount(), 0u);
            for (const auto& structure : m_structures) {
                const FixedVec2 low = structure.center - structure.halfExtents;
                const FixedVec2 high = structure.center + structure.halfExtents;
                for (int y = firstTile(low.y); y <= lastTile(high.y); ++y) {
                    for (int x = firstTile(low.x); x <= lastTile(high.x); ++x) {
                        if (region.contains({ x, y }) && isTaken(path::GridPos { x, y }, structure)) {
                            occupied[region.indexOf({ x, y })] = 1u;
                        }
                    }
                }
            }
        };
        // Every cell a footprint reaches into, however little.
        occupy([](const path::GridPos, const Footprint&) { return true; });
        // Off the grid, that can be all cells around a worker at the edge of a structure. From
        // there it may use those with a free center. No step between two of them cuts through a
        // footprint, because footprints are at least a tile wide.
        const bool startsAtEdge = occupied[region.indexOf(start)] != 0u;
        if (startsAtEdge) {
            occupy([&centerOf](const path::GridPos cell, const Footprint& structure) {
                const FixedVec2 away = centerOf(cell) - structure.center;
                return away.x.abs() < structure.halfExtents.x + walk::kPlannedMargin &&
                       away.y.abs() < structure.halfExtents.y + walk::kPlannedMargin;
            });
        }
        const auto extraCost = [&](const path::GridPos cell) {
            return m_world.isTileBlocked(cell.x, cell.y) || occupied[region.indexOf(cell)]
                       ? path::GridSearch::kBlocked : 0;
        };
        const auto isLegClear = [this](const FixedVec2& a, const FixedVec2& b, const FixedVec2* own) {
            return !isTerrainOnPath(m_world, a, b, walk::kPlannedMargin) &&
                   !isStructureOnPath(a, b, walk::kPlannedMargin, own);
        };

        std::vector<path::GridRegion> goals;
        goals.reserve(areas.size());
        for (const auto& area : areas) {
            goals.push_back(cellsAround(m_world, area));
        }
        const auto toNearestGoal = [&goals](const path::GridPos cell) {
            int nearest = std::numeric_limits<int>::max();
            for (const auto& goal : goals) {
                const int dx = std::max({ goal.origin.x - cell.x, cell.x - goal.origin.x - goal.width + 1, 0 });
                const int dy = std::max({ goal.origin.y - cell.y, cell.y - goal.origin.y - goal.height + 1, 0 });
                nearest = std::min(nearest, path::openWalkCost(dx, dy));
            }
            return nearest;
        };

        const auto squaredDistance = [&](const path::GridPos cell) {
            const FixedVec2 center = centerOf(cell);
            std::int64_t nearest = std::numeric_limits<std::int64_t>::max();
            for (const auto& area : areas) {
                nearest = std::min(nearest, walk::squaredDistance(area.center, center));
            }
            return nearest;
        };
        path::GridPos closest = start;
        std::int64_t closestDistance = squaredDistance(start);

        std::size_t reached = 0;
        const auto isInReach = [&](const path::GridPos cell) {
            if (const auto distance = squaredDistance(cell); distance < closestDistance) {
                closestDistance = distance;
                closest = cell;
            }
            const FixedVec2 center = centerOf(cell);
            for (std::size_t i = 0; i < areas.size(); ++i) {
                if (!goals[i].contains(cell)) {
                    continue;
                }
                const auto spot = spotNear(center, areas[i], tile);
                if (spot && isLegClear(center, *spot, &areas[i].center)) {
                    reached = i;
                    return true;
                }
            }
            return false;
        };

        path::GridSearch search(region, start);
        const auto goal = search.run(extraCost, toNearestGoal, isInReach);
        cellsLeft -= search.visited();
        if (!goal && closest == start) {
            return std::nullopt;
        }

        // Keep only the cells where the walk has to turn.
        const path::Path cells = search.pathTo(goal.value_or(closest));
        WorkRoute route { {}, goal ? std::optional(reached) : std::nullopt };
        if (cells.size() == 1) {
            route.cells = cells;  // clear from the middle of the worker's own tile, not from its edge
            return route;
        }
        FixedVec2 corner = toFixed(from);
        if (startsAtEdge && isBlocked(from, cells[1]) && !isBlocked(from, cells[0])) {
            route.cells.push_back(cells[0]);
            corner = centerOf(cells[0]);
        }
        for (std::size_t i = 1; i < cells.size(); ++i) {
            if (i + 1 < cells.size() && isLegClear(corner, centerOf(cells[i + 1]), nullptr)) {
                continue;
            }
            route.cells.push_back(cells[i]);
            corner = centerOf(cells[i]);
        }
        return route;
    }

    bool WorkRoutePlanner::canReach(const world::GameWorld& world, const model::Vector2D& from,
                                    const WorkArea& area) {
        const auto& transform = world.gridTransform();
        const auto start = transform.worldToGrid(from);
        const int ownRegion = world.terrainRegion(start.x, start.y);
        const auto target = transform.worldToGrid(toWorld(area.center));
        if (ownRegion == 0 || world.terrainRegion(target.x, target.y) == ownRegion) {
            return true;
        }
        // The thing itself may stand on blocked terrain, or be close enough to the shore.
        const Fixed tile = tileSizeOf(world);
        const auto around = cellsAround(world, area);
        for (std::size_t i = 0; i < around.cellCount(); ++i) {
            const auto cell = around.cellAt(i);
            if (world.terrainRegion(cell.x, cell.y) != ownRegion) {
                continue;
            }
            const FixedVec2 center = toFixed(transform.gridToWorldCenter(cell));
            const auto spot = spotNear(center, area, tile);
            if (spot && !isTerrainOnPath(world, center, *spot, walk::kPlannedMargin)) {
                return true;
            }
        }
        return false;
    }
}
