#include "game/game/systems/AttackRoutePlanner.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <queue>
#include <utility>
#include <vector>

#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/sim/Fixed.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/CollisionSystem.hpp"

namespace rts::core::manager {
    namespace {
        using sim::Fixed;
        using sim::FixedVec2;

        // Room for the walk itself, both around the ring of attackers and around the
        // unit, which may first have to back off from what it is stuck on.
        constexpr int kWalkMargin = 192;
        // Farther out than this the unit is still traveling, not queueing for a spot.
        constexpr int kMaxStartDistance = 640;

        // Positions are stored as float; everything decided from them is Fixed.
        FixedVec2 toFixed(const model::Vector2D& p) {
            return { Fixed::fromFloat(p.x), Fixed::fromFloat(p.y) };
        }

        model::Vector2D toWorld(const FixedVec2& p) {
            return { p.x.toFloat(), p.y.toFloat() };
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

        // The cells around the target that one search may use.
        struct Region {
            path::GridPos origin;
            int width { 0 };
            int height { 0 };

            bool contains(const path::GridPos cell) const {
                return cell.x >= origin.x && cell.y >= origin.y &&
                       cell.x < origin.x + width && cell.y < origin.y + height;
            }
            std::size_t indexOf(const path::GridPos cell) const {
                return static_cast<std::size_t>(cell.y - origin.y) * static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(cell.x - origin.x);
            }
            path::GridPos cellAt(const std::size_t index) const {
                const auto w = static_cast<std::size_t>(width);
                return { origin.x + static_cast<int>(index % w), origin.y + static_cast<int>(index / w) };
            }
        };
    }

    std::optional<AttackRoute> planAttackRoute(
        const world::GameWorld& world,
        const model::Unit& unit,
        const model::Building& target,
        const CollisionSystem& collision) {
        const auto& transform = world.gridTransform();
        const auto& grid = world.gridQuery();
        const auto cellCenter = [&transform](const path::GridPos cell) {
            return toFixed(transform.gridToWorldCenter(cell));
        };

        const FixedVec2 position = toFixed(unit.getPosition());
        const FixedVec2 targetCenter = toFixed(target.getPosition());
        const FixedVec2 half = target.attackHalfExtents();
        const Fixed reach = unit.chaseStopDistance(target);
        const Fixed ownRadius = Fixed::fromFloat(unit.getCollisionRadius());
        const Fixed tile = Fixed::fromFloat(transform.tileSize);
        const auto distanceToTarget = [&](const FixedVec2& p) {
            return (sim::clampToRect(p, targetCenter, half) - p).length();
        };
        if (distanceToTarget(position) > reach + Fixed::fromInt(kMaxStartDistance)) {
            return std::nullopt;
        }

        // Units standing still are obstacles. Units on their own attack route only
        // reserve the spot they are walking to; other travelers will be gone soon.
        std::vector<Body> standing;
        std::vector<Body> reserved;
        for (const auto& element : world.getElements()) {
            const auto other = std::dynamic_pointer_cast<model::Unit>(element);
            if (!other || other.get() == &unit) {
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
                reserved.push_back({ toFixed(other->finalTargetWorld()), radius });
            } else {
                standing.push_back({ toFixed(other->getPosition()), radius });
            }
        }

        const path::GridPos start = transform.worldToGrid(unit.getPosition());
        const Fixed walkMargin = Fixed::fromInt(kWalkMargin);
        const FixedVec2 aroundUnit { walkMargin, walkMargin };
        const FixedVec2 aroundTarget { half.x + reach + walkMargin, half.y + reach + walkMargin };
        const auto unitLow = transform.worldToGrid(toWorld(position - aroundUnit));
        const auto unitHigh = transform.worldToGrid(toWorld(position + aroundUnit));
        const auto targetLow = transform.worldToGrid(toWorld(targetCenter - aroundTarget));
        const auto targetHigh = transform.worldToGrid(toWorld(targetCenter + aroundTarget));
        const path::GridPos origin {
            std::min(unitLow.x, targetLow.x), std::min(unitLow.y, targetLow.y) };
        const Region region {
            origin,
            std::max(unitHigh.x, targetHigh.x) - origin.x + 1,
            std::max(unitHigh.y, targetHigh.y) - origin.y + 1
        };
        const std::size_t cellCount =
            static_cast<std::size_t>(region.width) * static_cast<std::size_t>(region.height);

        // Cells whose center would put this unit's body into a standing one. Cell
        // centers miss the real gaps by up to half a tile, which would wall in a unit
        // that only has to step back, so a graze is let through: separation pushes
        // the two bodies apart as the unit passes.
        const Fixed grazeAllowance = tile / Fixed::fromInt(4);
        std::vector<std::uint8_t> crowded(cellCount, 0u);
        for (const auto& body : standing) {
            const Fixed clearance = ownRadius + body.radius - grazeAllowance;
            const FixedVec2 box { clearance, clearance };
            const auto from = transform.worldToGrid(toWorld(body.position - box));
            const auto to = transform.worldToGrid(toWorld(body.position + box));
            for (int y = from.y; y <= to.y; ++y) {
                for (int x = from.x; x <= to.x; ++x) {
                    const path::GridPos cell { x, y };
                    if (region.contains(cell) &&
                        (cellCenter(cell) - body.position).length() < clearance) {
                        crowded[region.indexOf(cell)] = 1u;
                    }
                }
            }
        }
        const auto canEnter = [&](const path::GridPos cell) {
            return region.contains(cell) && grid.inBounds(cell) &&
                   !crowded[region.indexOf(cell)] && !grid.isBlockedStatic(cell);
        };

        // The spot reached by walking straight at the wall from this cell. Path
        // cells keep whole tiles clear of buildings, so on coarse grids the last bit
        // of the way in (at most two tiles) has no cell of its own.
        const auto fightingSpotFrom = [&](const path::GridPos cell) -> std::optional<FixedVec2> {
            FixedVec2 spot = cellCenter(cell);
            const Fixed gap = distanceToTarget(spot) - reach;
            if (gap > tile + tile) {
                return std::nullopt;
            }
            if (gap > Fixed {}) {
                spot = sim::stepToward(spot, sim::clampToRect(spot, targetCenter, half), gap);
            }
            if (overlapsAny(reserved, spot, ownRadius) || overlapsAny(standing, spot, ownRadius) ||
                !collision.canMoveUnitTo(world, unit, toWorld(spot))) {
                return std::nullopt;
            }
            return spot;
        };

        // Dijkstra outward from the unit; the first fighting spot reached is the
        // nearest one on foot. Equal costs are ordered by cell index, so the result
        // never depends on how the queue breaks ties.
        constexpr int kUnvisited = std::numeric_limits<int>::max();
        constexpr int kStraightCost = 10;
        constexpr int kDiagonalCost = 14;
        constexpr std::array<path::GridPos, 8> kSteps {{
            { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 }
        }};
        std::vector<int> cost(cellCount, kUnvisited);
        std::vector<std::size_t> previous(cellCount, cellCount);
        using Entry = std::pair<int, std::size_t>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
        const std::size_t startIndex = region.indexOf(start);
        cost[startIndex] = 0;
        open.push({ 0, startIndex });

        while (!open.empty()) {
            const auto [entryCost, index] = open.top();
            open.pop();
            if (entryCost != cost[index]) {
                continue;  // superseded by a cheaper way in
            }
            const path::GridPos cell = region.cellAt(index);

            // The start cell is where the unit is already stuck, so it never counts.
            if (index != startIndex) {
                if (const auto spot = fightingSpotFrom(cell)) {
                    AttackRoute route;
                    route.spot = toWorld(*spot);
                    for (std::size_t i = index; i != cellCount; i = previous[i]) {
                        route.cells.push_back(region.cellAt(i));
                    }
                    std::reverse(route.cells.begin(), route.cells.end());
                    return route;
                }
            }

            for (const auto& step : kSteps) {
                const path::GridPos next { cell.x + step.x, cell.y + step.y };
                const bool diagonal = step.x != 0 && step.y != 0;
                if (!canEnter(next) ||
                    (diagonal && (!canEnter({ next.x, cell.y }) || !canEnter({ cell.x, next.y })))) {
                    continue;
                }
                const int nextCost = entryCost + (diagonal ? kDiagonalCost : kStraightCost);
                const std::size_t nextIndex = region.indexOf(next);
                if (nextCost < cost[nextIndex]) {
                    cost[nextIndex] = nextCost;
                    previous[nextIndex] = index;
                    open.push({ nextCost, nextIndex });
                }
            }
        }

        return std::nullopt;
    }
}
