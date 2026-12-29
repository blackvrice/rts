#include "game/game/systems/MovementSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <core/manager/PathManager.hpp>
#include <core/model/Building.hpp>
#include <core/model/IGameElement.hpp>
#include <core/model/Unit.hpp>
#include <core/path/GridSearch.hpp>
#include <core/sim/SimClock.hpp>
#include <core/world/GameWorld.hpp>

#include "game/game/systems/AttackRoutePlanner.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/GiveWay.hpp"
#include "game/game/systems/StandingCrowd.hpp"
#include "game/game/systems/WalkGeometry.hpp"
#include "game/game/systems/WorkRoutePlanner.hpp"

namespace {
    using rts::core::manager::CollisionSystem;
    using rts::core::manager::PathOrderKind;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::world::GameWorld;
    namespace walk = rts::core::manager::walk;

    // Center distance between neighbouring standing spots: one unit body plus some air.
    constexpr int kFormationSpacing = 64;

    float distanceSq(const Vector2D& a, const Vector2D& b) {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        return dx * dx + dy * dy;
    }

    std::size_t unitWorldOrdinal(const GameWorld& world, const Unit& unit) {
        std::size_t ordinal = 0;
        for (const auto& element : world.getElements()) {
            if (auto candidate = std::dynamic_pointer_cast<Unit>(element)) {
                if (candidate.get() == &unit) {
                    return ordinal;
                }
            }
            ++ordinal;
        }

        return ordinal;
    }

    bool sameFormationCell(
        const rts::core::path::GridPos& a,
        const rts::core::path::GridPos& b) {
        return a.x == b.x && a.y == b.y;
    }

    bool cellReserved(
        const std::vector<rts::core::path::GridPos>& reserved,
        const rts::core::path::GridPos& cell) {
        return std::any_of(
            reserved.begin(),
            reserved.end(),
            [&cell](const rts::core::path::GridPos& reservedCell) {
                return sameFormationCell(reservedCell, cell);
            }
        );
    }

    bool isFormationUnit(
        const std::vector<std::shared_ptr<Unit>>& units,
        const rts::core::model::IGameElement& element) {
        return std::any_of(
            units.begin(),
            units.end(),
            [&element](const std::shared_ptr<Unit>& unit) {
                return unit && unit.get() == &element;
            }
        );
    }

    // `units` are all of one layer; what is in the other one does not take up room.
    bool occupiedByNonFormationElement(
        const GameWorld& world,
        const std::vector<std::shared_ptr<Unit>>& units,
        const rts::core::path::GridPos& cell) {
        const auto layer = units.front()->movementDomain();
        const auto& transform = world.gridTransform();
        for (const auto& element : world.getElements()) {
            const auto gameElement = std::dynamic_pointer_cast<rts::core::model::IGameElement>(element);
            if (!gameElement ||
                gameElement->getAction() == rts::core::model::ActionType::Dead ||
                gameElement->movementDomain() != layer ||
                isFormationUnit(units, *gameElement)) {
                continue;
            }

            if (sameFormationCell(transform.worldToGrid(gameElement->getPosition()), cell)) {
                return true;
            }
        }

        return false;
    }

    bool formationCellAvailable(
        const GameWorld& world,
        const std::vector<std::shared_ptr<Unit>>& units,
        const std::vector<rts::core::path::GridPos>& reserved,
        const rts::core::path::GridPos& cell) {
        const auto& grid = world.gridQuery();
        return grid.inBounds(cell) &&
               (units.front()->isFlying() || !grid.isBlockedStatic(cell)) &&
               !cellReserved(reserved, cell) &&
               !occupiedByNonFormationElement(world, units, cell);
    }

    std::optional<Vector2D> findNearestFormationTarget(
        const GameWorld& world,
        const std::vector<std::shared_ptr<Unit>>& units,
        const std::vector<rts::core::path::GridPos>& reserved,
        const Vector2D& desiredTarget) {
        const auto& transform = world.gridTransform();
        const auto desiredCell = transform.worldToGrid(desiredTarget);

        std::optional<rts::core::path::GridPos> bestCell;
        float bestScore = std::numeric_limits<float>::max();
        constexpr int kMaxFormationSlotSearchRadius = 5;

        for (int radius = 0; radius <= kMaxFormationSlotSearchRadius; ++radius) {
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != radius) {
                        continue;
                    }

                    const rts::core::path::GridPos candidate {
                        desiredCell.x + dx,
                        desiredCell.y + dy
                    };
                    if (!formationCellAvailable(world, units, reserved, candidate)) {
                        continue;
                    }

                    const Vector2D candidateWorld = transform.gridToWorldCenter(candidate);
                    const float score =
                        distanceSq(candidateWorld, desiredTarget) +
                        static_cast<float>(radius) * transform.tileSize;
                    if (score < bestScore) {
                        bestScore = score;
                        bestCell = candidate;
                    }
                }
            }

            if (bestCell.has_value()) {
                break;
            }
        }

        if (!bestCell) {
            return std::nullopt;
        }

        return transform.gridToWorldCenter(*bestCell);
    }

    std::vector<std::shared_ptr<Unit>> sortedFormationUnits(
        const GameWorld& world,
        const rts::core::manager::SelectionSystem::SelectedList& selected) {
        std::vector<std::shared_ptr<Unit>> units;
        units.reserve(selected.size());

        for (const auto& weak : selected) {
            auto unit = std::dynamic_pointer_cast<Unit>(weak.lock());
            if (unit && unit->getAction() != rts::core::model::ActionType::Dead) {
                units.push_back(std::move(unit));
            }
        }

        std::stable_sort(
            units.begin(),
            units.end(),
            [&world](const std::shared_ptr<Unit>& lhs, const std::shared_ptr<Unit>& rhs) {
                const auto left = lhs->getPosition();
                const auto right = rhs->getPosition();
                constexpr float kSortEpsilon = 0.001f;
                if (std::abs(left.y - right.y) > kSortEpsilon) {
                    return left.y < right.y;
                }
                if (std::abs(left.x - right.x) > kSortEpsilon) {
                    return left.x < right.x;
                }
                return unitWorldOrdinal(world, *lhs) < unitWorldOrdinal(world, *rhs);
            }
        );

        return units;
    }

    std::vector<rts::core::manager::MovementSystem::FormationTarget> buildFormationTargets(
        const GameWorld& world,
        const std::vector<std::shared_ptr<Unit>>& units,
        const Vector2D& target) {
        std::vector<rts::core::manager::MovementSystem::FormationTarget> assignments;
        assignments.reserve(units.size());

        if (units.empty()) {
            return assignments;
        }

        if (units.size() == 1) {
            assignments.push_back({units.front(), target});
            return assignments;
        }

        const float spacing = std::max(static_cast<float>(kFormationSpacing),
                                       world.gridTransform().tileSize);
        const int columns = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(units.size()))));
        const int rows = static_cast<int>((units.size() + static_cast<std::size_t>(columns) - 1) /
                                          static_cast<std::size_t>(columns));
        std::vector<rts::core::path::GridPos> reservedCells;
        reservedCells.reserve(units.size());

        for (std::size_t index = 0; index < units.size(); ++index) {
            const int row = static_cast<int>(index) / columns;
            const int column = static_cast<int>(index) % columns;
            const float offsetX = (static_cast<float>(column) - (static_cast<float>(columns) - 1.0f) * 0.5f) * spacing;
            const float offsetY = (static_cast<float>(row) - (static_cast<float>(rows) - 1.0f) * 0.5f) * spacing;
            const Vector2D desiredTarget { target.x + offsetX, target.y + offsetY };

            auto assignedTarget = findNearestFormationTarget(world, units, reservedCells, desiredTarget);
            if (!assignedTarget) {
                // If no nearby slot is clean, preserve the requested formation point and
                // let the normal path failure/approach logic decide how to recover.
                assignedTarget = desiredTarget;
            } else {
                reservedCells.push_back(world.gridTransform().worldToGrid(*assignedTarget));
            }

            assignments.push_back({ units[index], *assignedTarget });
        }

        return assignments;
    }

    bool sameCell(const rts::core::path::GridPos& a, const rts::core::path::GridPos& b) {
        return a.x == b.x && a.y == b.y;
    }

    const char* pathOrderKindName(const PathOrderKind kind) {
        switch (kind) {
            case PathOrderKind::Move:
                return "Move";
            case PathOrderKind::AttackMove:
                return "AttackMove";
            case PathOrderKind::Patrol:
                return "Patrol";
        }

        return "Unknown";
    }

    // Idle, on hold, or hitting something without having to walk up to it.
    bool standsStill(const Unit& unit) {
        switch (unit.getAction()) {
            case rts::core::model::ActionType::Idle:
            case rts::core::model::ActionType::Hold:
                return true;
            case rts::core::model::ActionType::Attack: {
                const auto* target = unit.attackTarget();
                return target && unit.fightsInPlace(*target);
            }
            default:
                return false;
        }
    }

    // The units that stand around on the ground, except for those `isLeaving` accepts.
    template <typename IsLeaving>
    std::vector<rts::core::manager::UnitBody> standingUnits(
        const GameWorld& world, const IsLeaving& isLeaving) {
        std::vector<rts::core::manager::UnitBody> bodies;
        for (const auto& element : world.getElements()) {
            const auto unit = std::dynamic_pointer_cast<Unit>(element);
            if (unit && !unit->isFlying() && standsStill(*unit) && !isLeaving(*unit)) {
                bodies.push_back({ walk::toFixed(unit->getPosition()),
                                   rts::core::sim::Fixed::fromFloat(unit->getCollisionRadius()) });
            }
        }
        return bodies;
    }

    // `crowded` are the cells where a unit would touch one that stands around. That one may
    // never leave, so another way is better, even a much longer one. With no other way, units queue
    // up behind it.
    rts::core::path::PathOptions movementPathOptions(const std::vector<std::uint8_t>* crowded = nullptr) {
        rts::core::path::PathOptions options;
        options.avoid = crowded;
        options.avoidCost = 100;
        // Gameplay movement allows diagonals for natural paths, but PathManager still
        // rejects diagonal corner-cutting through blocked side cells.
        options.allowDiagonal = true;
        options.useDynamicBlocking = true;
        options.preventDiagonalCornerCutting = true;
        return options;
    }

    bool finalTargetBlockedByHit(
        const Unit& unit,
        const CollisionSystem& collision,
        const CollisionSystem::CollisionHit& hit) {
        if (!hit.hasCenter) {
            return false;
        }

        const float stopDistance = collision.movingUnitRadius() + hit.radius + 1.0f;
        return distanceSq(unit.finalTargetWorld(), hit.center) <= stopDistance * stopDistance;
    }

    // The `isFree` cell nearest to `target` on the land that `start` is on; of equally near ones,
    // such as the four sides of a building, the one nearest to `start`. That one itself
    // counts as free, so a unit that is already as close as it gets stays there.
    template <typename IsFree>
    std::optional<rts::core::path::GridPos> nearestFreeCell(
        const GameWorld& world,
        const rts::core::path::GridPos& start,
        const Vector2D& target,
        const IsFree& isFree) {
        const int land = world.terrainRegion(start.x, start.y);  // 0: pushed into blocked terrain
        const auto centerOf = [&world](const rts::core::path::GridPos& cell) {
            return walk::toFixed(world.gridTransform().gridToWorldCenter(cell));
        };
        const auto wanted = walk::toFixed(target);
        const auto from = centerOf(start);

        std::optional<rts::core::path::GridPos> nearest;
        std::pair nearestDistance { std::numeric_limits<std::int64_t>::max(), std::int64_t { 0 } };
        for (int y = 0; y < world.gridHeight(); ++y) {
            for (int x = 0; x < world.gridWidth(); ++x) {
                const rts::core::path::GridPos cell { x, y };
                const auto center = centerOf(cell);
                const std::pair distance { walk::squaredDistance(center, wanted),
                                           walk::squaredDistance(center, from) };
                if (distance >= nearestDistance ||
                    (land != 0 && world.terrainRegion(x, y) != land) ||
                    (cell != start && !isFree(cell))) {
                    continue;
                }
                nearestDistance = distance;
                nearest = cell;
            }
        }
        return nearest;
    }

    std::optional<rts::core::path::GridPos> findAvoidanceCell(
        GameWorld& world,
        const Unit& unit,
        const Vector2D& safePosition,
        const CollisionSystem& collision,
        const CollisionSystem::CollisionHit& hit) {
        if (!hit.hasCenter) {
            return std::nullopt;
        }

        const auto& transform = world.gridTransform();
        const auto blockerCell = transform.worldToGrid(hit.center);
        const auto safeCell = transform.worldToGrid(safePosition);
        const auto finalTarget = unit.finalTargetWorld();

        std::optional<rts::core::path::GridPos> bestCell;
        float bestScore = std::numeric_limits<float>::max();

        for (int radius = 1; radius <= 3; ++radius) {
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != radius) {
                        continue;
                    }

                    const rts::core::path::GridPos candidate {
                        blockerCell.x + dx,
                        blockerCell.y + dy
                    };

                    if (sameCell(candidate, safeCell) ||
                        !world.gridQuery().inBounds(candidate) ||
                        world.gridQuery().isBlockedStatic(candidate)) {
                        continue;
                    }

                    const auto candidateWorld = transform.gridToWorldCenter(candidate);
                    if (!collision.canMoveUnitTo(world, unit, candidateWorld)) {
                        continue;
                    }

                    // Prefer a nearby side-step that still keeps the unit moving toward the clicked target.
                    const float score =
                        distanceSq(safePosition, candidateWorld) * 0.7f +
                        distanceSq(candidateWorld, finalTarget) * 0.3f;

                    if (score < bestScore) {
                        bestScore = score;
                        bestCell = candidate;
                    }
                }
            }

            if (bestCell.has_value()) {
                break;
            }
        }

        return bestCell;
    }

    bool issueAvoidancePath(
        GameWorld& world,
        Unit& unit,
        const Vector2D& safePosition,
        const CollisionSystem& collision,
        const CollisionSystem::CollisionHit& hit) {
        const auto avoidCell = findAvoidanceCell(world, unit, safePosition, collision, hit);
        if (!avoidCell) {
            return false;
        }

        const auto& transform = world.gridTransform();
        const auto startCell = transform.worldToGrid(safePosition);
        const auto goalCell = transform.worldToGrid(unit.finalTargetWorld());

        rts::core::path::Path path;
        path.push_back(startCell);
        path.push_back(*avoidCell);

        auto options = movementPathOptions();

        if (auto tail = world.path().findPath(
                world.gridQuery(),
                world.collisionVersion(),
                *avoidCell,
                goalCell,
                options)) {
            path.insert(path.end(), std::next(tail->begin()), tail->end());
        } else {
            return false;
        }

        if (unit.isAttackMoveActive()) {
            unit.setAttackMoveTargetWithPath(path, unit.finalTargetWorld());
        } else if (unit.isPatrolActive()) {
            unit.setPatrolTargetWithPath(path, unit.finalTargetWorld());
        } else {
            unit.setMoveTargetWithPath(path, unit.finalTargetWorld());
        }
        return true;
    }

    // Where a push leads. Against water or a wall the unit slides along: pinned to the
    // spot, it would block everyone behind it at a corner of the terrain.
    Vector2D alongTerrain(const GameWorld& world, const Unit& unit, const Vector2D& push) {
        const Vector2D from = unit.getPosition();
        const Vector2D pushed = from + push;
        if (!CollisionSystem::entersBlockedTerrain(world, unit, from, pushed)) {
            return pushed;
        }
        const Vector2D sideways { pushed.x, from.y };
        return CollisionSystem::entersBlockedTerrain(world, unit, from, sideways)
                   ? Vector2D { from.x, pushed.y } : sideways;
    }

    bool applyUnitSeparation(
        const GameWorld& world,
        Unit& unit,
        const CollisionSystem& collision) {
        bool moved = false;

        // First evict the unit from any building/resource footprint it overlaps. The
        // push points outward and only reduces penetration, so it is applied directly
        // (not gated) — a unit deep inside a structure escapes over several ticks
        // instead of being permanently stuck.
        if (const auto escape = collision.structureEscapePush(world, unit, unit.getPosition())) {
            unit.setPosition(unit.getPosition() + *escape);
            moved = true;
        }

        const auto push = collision.localAvoidancePush(world, unit, unit.getPosition());
        if (push) {
            const auto pushedPosition = alongTerrain(world, unit, *push);
            // Unit-unit overlaps resolve over several ticks; requiring one push to
            // fully clear the collision would keep fully stacked units permanently stuck.
            if (collision.canApplyUnitSeparationTo(world, unit, pushedPosition)) {
                unit.setPosition(pushedPosition);
                moved = true;
            }
        }

        return moved;
    }

    std::optional<rts::core::manager::AttackRoute> findAttackRoute(
        const GameWorld& world,
        const Unit& unit,
        const rts::core::model::IGameElement& target,
        const CollisionSystem& collision,
        int& cellsLeft) {
        // Only a direct order is worth a long way around.
        const bool ordered = !unit.isAttackMoveActive() && !unit.isPatrolActive();
        return rts::core::manager::planAttackRoute(
            world, unit, target, collision,
            ordered ? std::nullopt : std::optional(rts::core::manager::kMaxUnorderedWalk),
            cellsLeft);
    }

    // An attacker got stuck: behind the others hitting the same building, or in a jam
    // on its route.
    void rerouteStuckAttacker(
        const GameWorld& world,
        Unit& unit,
        const CollisionSystem& collision,
        int& cellsLeft) {
        const auto* target = unit.attackTarget();
        const auto route =
            target ? findAttackRoute(world, unit, *target, collision, cellsLeft) : std::nullopt;
        if (!route) {
            unit.clearAttackRoute();  // no room right now; try again after another blocked spell
            return;
        }
        // No way leads to the target, and the others took the room closest to it.
        if (!route->inReach) {
            unit.endAttack();
            return;
        }
        unit.setAttackRoute(route->cells, route->spot);
    }

    // True when the units standing around `unit` fill the way to its spot: there is no gap
    // it would fit through from one to the next, and the last one is near the spot. The unit
    // is then at the edge of the crowd it was sent to join. A friend standing in a pass far
    // from the spot does not count, and neither does anyone still on the move.
    bool crowdReachesSpot(const GameWorld& world, const Unit& unit) {
        using rts::core::manager::UnitBody;
        auto standing = standingUnits(world, [&unit](const Unit& other) { return &other == &unit; });

        const auto spot = walk::toFixed(unit.finalTargetWorld());
        const auto ownRadius = rts::core::sim::Fixed::fromFloat(unit.getCollisionRadius());
        std::vector<UnitBody> reached { { walk::toFixed(unit.getPosition()), ownRadius } };
        for (std::size_t next = 0; next < reached.size(); ++next) {
            const UnitBody from = reached[next];
            const auto firstLinked = std::partition(standing.begin(), standing.end(), [&](const UnitBody& to) {
                return (to.position - from.position).length() >= from.radius + to.radius + ownRadius + ownRadius;
            });
            for (auto it = firstLinked; it != standing.end(); ++it) {
                if ((it->position - spot).length() <= Unit::kArrivalRadius) {
                    return true;
                }
                reached.push_back(*it);
            }
            standing.erase(firstLinked, standing.end());
        }
        return false;
    }

    // Attackers chase in a straight line. This puts one on a route when the line leads
    // through water, a wall or a building, and takes it off again once the line is clear.
    // Returns false when the unit has to wait a tick for its turn to plan.
    bool steerChase(
        const GameWorld& world,
        Unit& unit,
        const CollisionSystem& collision,
        int& cellsLeft) {
        const auto* target = unit.attackTarget();
        if (!target || target->getAction() == rts::core::model::ActionType::Dead ||
            unit.fightsInPlace(*target)) {
            return true;
        }

        const bool onRoute = unit.hasAttackRoute();
        if (!onRoute) {
            if (!rts::core::manager::isChaseObstructed(world, unit, *target)) {
                return true;
            }
        } else {
            if (unit.attackedBuilding()) {
                return true;  // it stays where the route leads
            }
            if (rts::core::manager::isChaseClear(world, unit, *target)) {
                unit.clearAttackRoute();
                return true;
            }
            constexpr std::uint64_t kReplanIntervalTicks = rts::core::sim::kLogicTickHz / 2;
            if (!unit.isAttackRouteOutdated() ||
                (world.currentTick() + unit.entityId().index) % kReplanIntervalTicks != 0) {
                return true;
            }
        }

        if (cellsLeft <= 0) {
            return onRoute;
        }
        if (auto route = findAttackRoute(world, unit, *target, collision, cellsLeft)) {
            // The straight way in may be clear from the middle of the unit's own cell only.
            // Routes leave out their first cell, so it goes in twice.
            if (route->cells.size() == 1) {
                route->cells.push_back(route->cells.front());
            }
            unit.setAttackRoute(route->cells, route->spot);
        } else {
            unit.endAttack();  // out of reach, and as close as it gets
        }
        return true;
    }

    // Workers walk straight to their job. This puts one on a route when something is in
    // the way, and takes it off again once the rest is clear. Returns false when the
    // worker has to wait a tick for its turn to plan, or has given up its job.
    bool steerWorker(
        const GameWorld& world,
        Unit& worker,
        const rts::core::manager::WorkRoutePlanner& routes,
        int& cellsLeft) {
        const auto job = worker.workAhead();
        if (!job) {
            return true;
        }
        if (routes.isClear(worker.getPosition(), *job)) {
            worker.clearWorkRoute();
            return true;
        }

        const bool onRoute = worker.hasWorkRoute();
        constexpr std::uint64_t kReplanIntervalTicks = rts::core::sim::kLogicTickHz / 2;
        if (onRoute &&
            ((world.currentTick() + worker.entityId().index) % kReplanIntervalTicks != 0 ||
             !routes.isBlocked(worker.getPosition(), worker.nextWorkRouteCell()))) {
            return true;
        }
        if (cellsLeft <= 0) {
            return onRoute;
        }

        // Any of the player's drop-offs will do, and the assigned one is only the
        // closest as the crow flies.
        std::vector<rts::core::model::WorkArea> areas { *job };
        std::vector<std::shared_ptr<rts::core::model::Building>> dropOffs;
        if (worker.isReturningCargo()) {
            dropOffs = rts::core::manager::queries::dropOffsOf(world, worker.getTeamId());
            areas.clear();
            for (const auto& dropOff : dropOffs) {
                areas.push_back(rts::core::manager::queries::dropOffArea(*dropOff));
            }
        }
        const auto route = routes.plan(worker.getPosition(), areas, cellsLeft);
        if (route && route->target) {
            if (!dropOffs.empty()) {
                worker.redirectToDropOff(dropOffs[*route->target].get());
            }
            worker.setWorkRoute(route->cells);
            return true;
        }

        if (worker.isConverting()) {
            worker.loseWayToConversion();
            return false;
        }

        // No way there: go as far as possible, like units sent after a target out of reach.
        if (route) {
            rts::core::path::Path cells { world.gridTransform().worldToGrid(worker.getPosition()) };
            cells.insert(cells.end(), route->cells.begin(), route->cells.end());
            worker.setMoveTargetWithPath(cells, world.gridTransform().gridToWorldCenter(cells.back()));
        } else {
            worker.stop();
        }
        return false;
    }

    const char* pathFailureReason(
        GameWorld& world,
        const rts::core::path::GridPos& start,
        const rts::core::path::GridPos& goal) {
        const auto& grid = world.gridQuery();
        if (!grid.inBounds(start)) {
            return "start_out_of_bounds";
        }
        if (!grid.inBounds(goal)) {
            return "goal_out_of_bounds";
        }
        if (grid.isBlockedStatic(goal)) {
            return "goal_static_blocked";
        }
        if (grid.isBlockedDynamic(goal)) {
            return "goal_dynamic_blocked";
        }
        return "no_path";
    }

    void logPathFailure(
        const PathOrderKind kind,
        const rts::core::path::GridPos& start,
        const rts::core::path::GridPos& goal,
        const Vector2D& target,
        const char* reason) {
        std::cerr << "[MovementSystem] Path order failed"
                  << " kind=" << pathOrderKindName(kind)
                  << " reason=" << reason
                  << " start=(" << start.x << "," << start.y << ")"
                  << " goal=(" << goal.x << "," << goal.y << ")"
                  << " target=(" << target.x << "," << target.y << ")"
                  << '\n';
    }

    // Outcome of resolving a path request: either a usable path (direct or via an
    // approach cell) to finalTarget, or unresolved.
    struct PathPlan {
        bool resolved { false };
        rts::core::path::Path path;
        Vector2D finalTarget {};
        // Where the unit has to stand before it can walk the path at all.
        std::optional<Vector2D> stepOut {};
    };

    // For a unit against a wall with every cell around it in the clearance of some building:
    // one that was refitted or converted there, in a base built close together. No step from
    // there is allowed, so it comes out at the nearest cell with a way to the goal.
    PathPlan planOutOfBuildings(
        const GameWorld& world,
        const rts::core::path::GridPos& start,
        const rts::core::path::GridPos& goal,
        const Vector2D& finalTarget) {
        namespace path = rts::core::path;
        constexpr int kFarthestCells = 10;
        const auto& transform = world.gridTransform();
        const auto from = walk::toFixed(transform.gridToWorldCenter(start));
        std::optional<path::GridPos> closest;
        std::int64_t closestDistance = 0;

        // From the goal, so that every cell it finds leads there.
        path::GridSearch search(
            path::GridRegion::between({ 0, 0 }, { world.gridWidth() - 1, world.gridHeight() - 1 }), goal);
        search.run(
            [&](const path::GridPos cell) {
                return world.gridQuery().isBlockedStatic(cell) ? path::GridSearch::kBlocked : 0;
            },
            [&](const path::GridPos cell) {
                return path::openWalkCost(std::abs(start.x - cell.x), std::abs(start.y - cell.y));
            },
            [&](const path::GridPos cell) {
                if (std::abs(cell.x - start.x) <= kFarthestCells && std::abs(cell.y - start.y) <= kFarthestCells) {
                    const auto distance = walk::squaredDistance(walk::toFixed(transform.gridToWorldCenter(cell)), from);
                    if (!closest || distance < closestDistance) {
                        closestDistance = distance;
                        closest = cell;
                    }
                }
                return false;
            });
        if (!closest) {
            return PathPlan { false, {}, finalTarget };
        }
        auto way = search.pathTo(*closest);
        std::ranges::reverse(way);
        return PathPlan { true, std::move(way), finalTarget, transform.gridToWorldCenter(*closest) };
    }

    // For a unit that is shut in, or whose goal is. Other units do not count as obstacles
    // here, because they move on. Leads as close to the goal as buildings let it.
    PathPlan planPastUnits(
        const GameWorld& world,
        const rts::core::path::GridPos& start,
        const rts::core::path::GridPos& goal,
        const Vector2D& finalTarget) {
        namespace path = rts::core::path;
        const auto& transform = world.gridTransform();
        const auto goalCenter = walk::toFixed(transform.gridToWorldCenter(goal));
        const auto distanceToGoal = [&](const path::GridPos cell) {
            return walk::squaredDistance(walk::toFixed(transform.gridToWorldCenter(cell)), goalCenter);
        };
        path::GridPos closest = start;
        std::int64_t closestDistance = distanceToGoal(start);

        path::GridSearch search(
            path::GridRegion::between({ 0, 0 }, { world.gridWidth() - 1, world.gridHeight() - 1 }), start);
        const auto reached = search.run(
            [&](const path::GridPos cell) {
                return world.gridQuery().isBlockedStatic(cell) ? path::GridSearch::kBlocked : 0;
            },
            [&](const path::GridPos cell) {
                return path::openWalkCost(std::abs(goal.x - cell.x), std::abs(goal.y - cell.y));
            },
            [&](const path::GridPos cell) {
                if (const auto distance = distanceToGoal(cell); distance < closestDistance) {
                    closestDistance = distance;
                    closest = cell;
                }
                return cell == goal;
            });
        if (reached) {
            return PathPlan { true, search.pathTo(*reached), finalTarget };
        }
        if (closest == start) {
            return world.gridQuery().isBlockedStatic(start) ? planOutOfBuildings(world, start, goal, finalTarget)
                                                            : PathPlan { false, {}, finalTarget };
        }
        return PathPlan { true, search.pathTo(closest), transform.gridToWorldCenter(closest) };
    }

    // Pure path resolution: reads only the world grid (and the thread-safe path
    // cache) and never touches unit state, so a batch of these can run on worker
    // threads in parallel. The result is applied later, single-threaded, in a fixed
    // order — keeping the simulation deterministic regardless of worker interleaving.
    //
    // One search can cover the whole map, so this never tries goals one after another:
    // that once stalled the game for seconds.
    PathPlan resolvePathPlan(
        GameWorld& world,
        const Vector2D& unitPos,
        const bool flying,
        const Vector2D& target,
        const rts::core::path::PathOptions& options) {
        const auto& transform = world.gridTransform();
        const auto& grid = world.gridQuery();
        const auto start = transform.worldToGrid(unitPos);
        const auto targetCell = transform.worldToGrid(target);
        const PathPlan unresolved { false, {}, target };
        if (!grid.inBounds(start) || !grid.inBounds(targetCell)) {
            return unresolved;
        }
        if (flying) {
            return PathPlan { true, { start }, target };  // straight there
        }

        const auto isFree = [&](const rts::core::path::GridPos& cell) {
            const auto index = static_cast<std::size_t>(cell.y) * static_cast<std::size_t>(world.gridWidth()) +
                               static_cast<std::size_t>(cell.x);
            return !grid.isBlockedStatic(cell) && !grid.isBlockedDynamic(cell) &&
                   !(options.avoid && (*options.avoid)[index]);
        };

        // Inside a building, in another unit's place or across water: go next to it.
        const int land = world.terrainRegion(start.x, start.y);
        const bool canStandThere = start == targetCell ||
            (isFree(targetCell) &&
             (land == 0 || world.terrainRegion(targetCell.x, targetCell.y) == land));
        const auto goal = canStandThere ? std::optional(targetCell) : nearestFreeCell(world, start, target, isFree);
        if (!goal) {
            return unresolved;
        }
        const Vector2D finalTarget = canStandThere ? target : transform.gridToWorldCenter(*goal);

        const auto path = world.path().findPath(grid, world.collisionVersion(), start, *goal, options);
        if (path && !path->empty()) {
            return PathPlan { true, *path, finalTarget };
        }
        return planPastUnits(world, start, *goal, finalTarget);
    }

    // Applies a resolved plan to the unit. Mutates unit state, so it must run
    // single-threaded (after the parallel resolve phase).
    void applyPathPlan(
        GameWorld& world,
        Unit& unit,
        const Vector2D& target,
        PathOrderKind kind,
        std::optional<Vector2D> patrolStart,
        bool refresh,
        const PathPlan& plan) {
        const Vector2D from = patrolStart.value_or(unit.getPosition());

        // A fresh order halts current motion before re-pathing; a periodic replan
        // lets the unit keep gliding on its existing path until the new one is set,
        // so there is no per-interval stutter.
        if (!refresh && (kind != PathOrderKind::Patrol || patrolStart.has_value())) {
            unit.stop();
        }

        if (plan.resolved) {
            if (plan.stepOut) unit.setPosition(*plan.stepOut);
            switch (kind) {
                case PathOrderKind::Move:
                    unit.setMoveTargetWithPath(plan.path, plan.finalTarget);
                    break;
                case PathOrderKind::AttackMove:
                    unit.setAttackMoveTargetWithPath(plan.path, plan.finalTarget);
                    break;
                case PathOrderKind::Patrol:
                    if (patrolStart.has_value()) {
                        unit.setPatrolRouteWithPath(plan.path, plan.finalTarget, from, target);
                    } else {
                        unit.setPatrolTargetWithPath(plan.path, plan.finalTarget);
                    }
                    break;
            }
            return;
        }

        // A failed periodic replan is silent: the unit keeps its current path.
        if (!refresh) {
            const auto& transform = world.gridTransform();
            const auto start = transform.worldToGrid(unit.getPosition());
            const auto goal = transform.worldToGrid(target);
            logPathFailure(kind, start, goal, target, pathFailureReason(world, start, goal));
            unit.stop();
        }
    }

    // Takes the target by value: applyPathPlan() stops the unit first, and a
    // caller-supplied reference into the unit's own order state would be cleared.
    bool issuePathOrder(
        GameWorld& world,
        Unit& unit,
        const Vector2D target,
        PathOrderKind kind,
        std::optional<Vector2D> patrolStart = std::nullopt,
        bool refresh = false) {
        const auto options = movementPathOptions();
        const PathPlan plan = resolvePathPlan(world, unit.getPosition(), unit.isFlying(), target, options);
        applyPathPlan(world, unit, target, kind, patrolStart, refresh, plan);
        return plan.resolved;
    }

    // Resolved A* request bound to a unit; the unitPos snapshot lets the parallel
    // resolve avoid touching the unit at all.
    struct PathJob {
        std::weak_ptr<Unit> unit;
        Vector2D unitPos {};
        bool flying { false };
        Vector2D target {};
        PathOrderKind kind { PathOrderKind::Move };
        std::optional<Vector2D> patrolStart {};
        bool refresh { false };
        PathPlan plan {};
    };

    axiontela::u32 pathPoolWorkerCount() {
        const unsigned hardware = std::thread::hardware_concurrency();
        // Reserve a core for the logic thread (and render/audio); fall back to
        // single-threaded resolution on low-core machines.
        if (hardware <= 2) {
            return 0;
        }
        return static_cast<axiontela::u32>(hardware - 1);
    }
}

namespace rts::core::manager {
    MovementSystem::MovementSystem()
        : m_pathPool(pathPoolWorkerCount()) {
    }

    void MovementSystem::update(
        world::GameWorld& world,
        float dt,
        const CollisionSystem& collision) {
        // Periodically re-plan traveling units so paths track the changing world
        // (new/destroyed buildings, congestion). Replans are queued separately and
        // only fill the path budget left over by real orders.
        m_repathTimer += dt;
        if (m_repathTimer >= kRepathInterval) {
            m_repathTimer = 0.0f;
            enqueuePeriodicRepaths(world);
        }

        // Resolve this tick's queued path requests (real orders first, then replans)
        // in parallel on the thread pool, then apply them in a fixed order.
        processPathBatch(world);

        bool worldCollisionChanged = false;
        int routeCellsLeft = kRouteCellsPerTick;
        std::optional<WorkRoutePlanner> workRoutes;  // made for the first worker that needs it
        const GiveWay giveWay(world, collision);
        for (const auto& element : world.getElements()) {
            if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                const auto previousPosition = unit->getPosition();
                bool separatedFromUnits = false;
                if (unit->getAction() == model::ActionType::Move ||
                    unit->getAction() == model::ActionType::Patrol) {
                    unit->updateMove(dt, world.gridTransform());
                    if (!unit->isFlying()) {
                        giveWay.keepRight(*unit);
                    }
                } else if (unit->getAction() == model::ActionType::Idle) {
                    separatedFromUnits = !unit->isFlying() && giveWay.stepAside(*unit, dt);
                } else if (unit->getAction() == model::ActionType::Attack) {
                    if (steerChase(world, *unit, collision, routeCellsLeft)) {
                        unit->updateAttack(dt, world.gridTransform());
                    }
                } else if (unit->getAction() == model::ActionType::Gather ||
                           unit->getAction() == model::ActionType::Build ||
                           unit->getAction() == model::ActionType::Train) {
                    if (!workRoutes) {
                        workRoutes.emplace(world);
                    }
                    if (steerWorker(world, *unit, *workRoutes, routeCellsLeft)) {
                        unit->updateWork(dt, world.gridTransform());
                    }
                } else {
                    unit->tick(dt);
                }

                if (unit->getAction() != model::ActionType::Dead && !separatedFromUnits) {
                    separatedFromUnits = applyUnitSeparation(world, *unit, collision);
                }

                // Movement is speculative until the collision system accepts the next
                // position. Gather/Build workers deliberately approach a structure's
                // footprint edge (bounded by their interact range), so they are exempt
                // from the revert that would otherwise stop them short of the building.
                const auto act = unit->getAction();
                const bool obeysCollision = unit->isReshaping() ||
                                            (act != model::ActionType::Dead &&
                                             act != model::ActionType::Gather &&
                                             act != model::ActionType::Build &&
                                             act != model::ActionType::Train);
                if (obeysCollision &&
                    CollisionSystem::entersBlockedTerrain(world, *unit, previousPosition, unit->getPosition())) {
                    // Pushed off its path, the unit would cut a corner. It gets a new path
                    // from where it stands: attackers when stuck, others periodically.
                    unit->setPosition(previousPosition);
                } else if (obeysCollision) {
                    const auto hit = collision.findMoveBlocker(world, *unit, unit->getPosition());
                    if (hit.has_value() && !(separatedFromUnits && hit->isUnit)) {
                        unit->setPosition(previousPosition);
                        // Units standing around were pushed there and just stay. They have
                        // nowhere to go: a new unit would walk to the corner of the map.
                        const bool standing = act == model::ActionType::Idle ||
                                              act == model::ActionType::Hold || unit->isReshaping();
                        // An avoidance path is a plain move, so it would replace the attack
                        // order. Attackers wait for an attack route instead, and those on
                        // one wait for a new one.
                        if (!standing && act != model::ActionType::Attack) {
                            if (finalTargetBlockedByHit(*unit, collision, *hit)) {
                                unit->stop();
                                continue;
                            }

                            if (!issueAvoidancePath(world, *unit, previousPosition, collision, *hit)) {
                                unit->stop();
                            }
                        }
                    }
                }

                unit->trackMoveProgress();
                // Twice a second is plenty, and it spreads the cost of looking.
                constexpr int kCrowdCheckTicks = sim::kLogicTickHz / 2;
                if (unit->isMoveJammed() && unit->lingerTicks() % kCrowdCheckTicks == 0 &&
                    crowdReachesSpot(world, *unit)) {
                    unit->settle();
                }
                if (unit->needsAttackRoute() && !unit->isFlying() && routeCellsLeft > 0) {
                    rerouteStuckAttacker(world, *unit, collision, routeCellsLeft);
                }

                const auto currentPosition = unit->getPosition();
                if (!unit->isFlying() &&
                    (currentPosition.x != previousPosition.x ||
                     currentPosition.y != previousPosition.y)) {
                    worldCollisionChanged = true;
                }
                continue;
            }

            if (auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element)) {
                gameElement->tick(dt);
            }
        }

        if (worldCollisionChanged) {
            world.onCollisionChanged();
        }
    }

    std::vector<MovementSystem::FormationTarget> MovementSystem::formationTargets(
        world::GameWorld& world,
        const SelectionSystem::SelectedList& selected,
        const model::Vector2D& target) const {
        // Flyers hover above the others, so each layer lines up around the target by itself.
        auto units = sortedFormationUnits(world, selected);
        const auto firstFlyer = std::stable_partition(
            units.begin(), units.end(), [](const auto& unit) { return !unit->isFlying(); });
        auto targets = buildFormationTargets(world, { units.begin(), firstFlyer }, target);
        auto above = buildFormationTargets(world, { firstFlyer, units.end() }, target);
        targets.insert(targets.end(), std::make_move_iterator(above.begin()), std::make_move_iterator(above.end()));
        return targets;
    }

    void MovementSystem::issueMove(
        world::GameWorld& world,
        const SelectionSystem::SelectedList& selected,
        const model::Vector2D& target,
        bool clearQueuedOrders) {
        const auto assignments = formationTargets(world, selected, target);
        for (const auto& weak : selected) {
            if (auto element = weak.lock()) {
                if (element->getAction() == model::ActionType::Dead) {
                    continue;
                }

                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (!unit) {
                    element->stop();
                    element->moveTo(target);
                    continue;
                }
            }
        }

        for (const auto& assignment : assignments) {
            if (!assignment.unit || assignment.unit->getAction() == model::ActionType::Dead) {
                continue;
            }

            if (clearQueuedOrders) {
                assignment.unit->clearOrderQueue();
            }
            enqueuePathRequest(world, assignment.unit, assignment.target, PathOrderKind::Move);
        }
    }

    void MovementSystem::issueMove(
        world::GameWorld& world,
        model::Unit& unit,
        const model::Vector2D& target,
        bool clearQueuedOrders) {
        if (unit.getAction() == model::ActionType::Dead) {
            return;
        }

        if (clearQueuedOrders) {
            unit.clearOrderQueue();
        }
        if (auto handle = findUnitHandle(world, unit)) {
            enqueuePathRequest(world, handle, target, PathOrderKind::Move);
        } else {
            issuePathOrder(world, unit, target, PathOrderKind::Move);
        }
    }

    void MovementSystem::issueAttackMove(
        world::GameWorld& world,
        const SelectionSystem::SelectedList& selected,
        const model::Vector2D& target) {
        for (const auto& assignment : formationTargets(world, selected, target)) {
            if (assignment.unit && assignment.unit->getAction() != model::ActionType::Dead) {
                enqueuePathRequest(world, assignment.unit, assignment.target, PathOrderKind::AttackMove);
            }
        }
    }

    void MovementSystem::issueAttackMove(
        world::GameWorld& world,
        model::Unit& unit,
        const model::Vector2D& target) {
        if (unit.getAction() == model::ActionType::Dead) {
            return;
        }

        if (auto handle = findUnitHandle(world, unit)) {
            enqueuePathRequest(world, handle, target, PathOrderKind::AttackMove);
        } else {
            issuePathOrder(world, unit, target, PathOrderKind::AttackMove);
        }
    }

    void MovementSystem::issueRally(
        world::GameWorld& world,
        model::Unit& unit,
        const model::Vector2D& rally,
        const bool attackMove) {
        // Spots other units stand on, are walking to, or have just been sent to.
        // Positions are stored as float; everything decided from them here is Fixed.
        const auto toFixed = [](const model::Vector2D& p) {
            return sim::FixedVec2 { sim::Fixed::fromFloat(p.x), sim::Fixed::fromFloat(p.y) };
        };
        const auto toWorld = [](const sim::FixedVec2& p) {
            return model::Vector2D { p.x.toFloat(), p.y.toFloat() };
        };
        struct TakenSpot { sim::FixedVec2 position; sim::Fixed radius; };
        std::vector<TakenSpot> taken;
        for (const auto& element : world.getElements()) {
            const auto other = std::dynamic_pointer_cast<model::Unit>(element);
            if (!other || other.get() == &unit || other->isFlying() != unit.isFlying() ||
                other->getAction() == model::ActionType::Dead) {
                continue;
            }
            const bool traveling = other->getAction() == model::ActionType::Move ||
                                   other->getAction() == model::ActionType::Patrol;
            taken.push_back({
                toFixed(traveling ? other->finalTargetWorld() : other->getPosition()),
                sim::Fixed::fromFloat(other->getCollisionRadius()) });
        }
        for (const auto& request : m_pathRequests) {
            const auto other = request.unit.lock();
            if (other && other.get() != &unit && other->isFlying() == unit.isFlying()) {
                taken.push_back({ toFixed(request.target),
                                  sim::Fixed::fromFloat(other->getCollisionRadius()) });
            }
        }

        const sim::Fixed ownRadius = sim::Fixed::fromFloat(unit.getCollisionRadius());
        const auto isFree = [&](const sim::FixedVec2& spot) {
            const auto cell = world.gridTransform().worldToGrid(toWorld(spot));
            if (!world.gridQuery().inBounds(cell) ||
                (!unit.isFlying() && world.gridQuery().isBlockedStatic(cell))) {
                return false;
            }
            return std::none_of(taken.begin(), taken.end(), [&](const TakenSpot& other) {
                return (spot - other.position).length() < ownRadius + other.radius;
            });
        };

        // Nearest free spot, ring by ring. With no room at all the unit still heads
        // for the point itself and settles where the crowd stops it.
        const sim::FixedVec2 look = toFixed(rally) - toFixed(unit.getPosition());
        model::Vector2D target = rally;
        constexpr int kMaxRings = 5;
        const sim::FixedVec2 center = toFixed(rally);
        const sim::Fixed spacing = std::max(
            sim::Fixed::fromInt(kFormationSpacing),
            sim::Fixed::fromFloat(world.gridTransform().tileSize));
        bool found = false;
        for (int ring = 0; ring <= kMaxRings && !found; ++ring) {
            std::array<std::int32_t, 3> bestRank {};
            for (int dy = -ring; dy <= ring; ++dy) {
                for (int dx = -ring; dx <= ring; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != ring) {
                        continue;
                    }
                    const sim::FixedVec2 spot = center + sim::FixedVec2 {
                        sim::Fixed::fromInt(dx) * spacing,
                        sim::Fixed::fromInt(dy) * spacing
                    };
                    const auto rank = walk::nearnessRank(spot, center, look);
                    if ((!found || rank < bestRank) && isFree(spot)) {
                        bestRank = rank;
                        target = toWorld(spot);
                        found = true;
                    }
                }
            }
        }

        if (attackMove) {
            issueAttackMove(world, unit, target);
        } else {
            issueMove(world, unit, target, false);
        }
    }

    void MovementSystem::issuePatrol(
        world::GameWorld& world,
        const SelectionSystem::SelectedList& selected,
        const model::Vector2D& target) {
        for (const auto& assignment : formationTargets(world, selected, target)) {
            if (assignment.unit && assignment.unit->getAction() != model::ActionType::Dead) {
                enqueuePathRequest(world, assignment.unit, assignment.target, PathOrderKind::Patrol, assignment.unit->getPosition());
            }
        }
    }

    void MovementSystem::issuePatrol(
        world::GameWorld& world,
        model::Unit& unit,
        const model::Vector2D& target) {
        if (unit.getAction() == model::ActionType::Dead) {
            return;
        }

        if (auto handle = findUnitHandle(world, unit)) {
            enqueuePathRequest(world, handle, target, PathOrderKind::Patrol);
        } else {
            issuePathOrder(world, unit, target, PathOrderKind::Patrol);
        }
    }

    void MovementSystem::cancelQueuedPath(model::Unit& unit) {
        unit.setPathRequest(0);
    }

    void MovementSystem::cancelQueuedPaths(const SelectionSystem::SelectedList& selected) {
        for (const auto& weak : selected) {
            if (auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock())) {
                cancelQueuedPath(*unit);
            }
        }
    }

    void MovementSystem::reset() {
        m_pathRequests.clear();
        m_repathRequests.clear();
        m_nextPathRequestId = 1;
        m_repathTimer = 0.0f;
    }

    nlohmann::json MovementSystem::saveState(const world::GameWorld& world) const {
        using json = nlohmann::json;
        // Pointer -> EntityId for every live unit (requests hold weak pointers).
        std::unordered_map<const model::Unit*, ecs::EntityId> ids;
        for (const auto& element : world.getElements()) {
            if (auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                unit && unit->getAction() != model::ActionType::Dead) {
                ids[unit.get()] = unit->entityId();
            }
        }
        const auto idJson = [](const ecs::EntityId id) {
            return json { { "index", id.index }, { "generation", id.generation } };
        };
        const auto requestsJson = [&](const std::deque<PathRequest>& queue) {
            json out = json::array();
            for (const auto& request : queue) {
                const auto unit = request.unit.lock();
                const auto it = unit ? ids.find(unit.get()) : ids.end();
                if (it == ids.end()) continue;  // dead/gone: the batch would skip it
                json r {
                    { "id", request.id },
                    { "unit", idJson(it->second) },
                    { "target", { { "x", request.target.x }, { "y", request.target.y } } },
                    { "kind", static_cast<int>(request.kind) },
                    { "refresh", request.refresh }
                };
                if (request.patrolStart) {
                    r["patrolStart"] = { { "x", request.patrolStart->x }, { "y", request.patrolStart->y } };
                }
                out.push_back(std::move(r));
            }
            return out;
        };
        json latest = json::array();
        for (const auto& element : world.getElements()) {
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                unit && unit->pathRequest() != 0 && ids.contains(unit.get())) {
                latest.push_back({ { "unit", idJson(unit->entityId()) }, { "request", unit->pathRequest() } });
            }
        }
        return json {
            { "requests", requestsJson(m_pathRequests) },
            { "repaths", requestsJson(m_repathRequests) },
            { "latest", latest },
            { "nextRequestId", m_nextPathRequestId },
            { "repathTimer", m_repathTimer }
        };
    }

    void MovementSystem::restoreState(world::GameWorld& world, const nlohmann::json& state) {
        using json = nlohmann::json;
        reset();
        const auto unitFrom = [&world](const json& j) -> std::shared_ptr<model::Unit> {
            const ecs::EntityId id {
                j.value("index", ecs::InvalidEntityId.index),
                j.value("generation", ecs::InvalidEntityId.generation)
            };
            return std::dynamic_pointer_cast<model::Unit>(world.resolve(id));
        };
        const auto vecFrom = [](const json& j) {
            return model::Vector2D { j.value("x", 0.0f), j.value("y", 0.0f) };
        };
        const auto readQueue = [&](const json& list, std::deque<PathRequest>& queue) {
            for (const auto& r : list) {
                auto unit = unitFrom(r.value("unit", json::object()));
                if (!unit) continue;
                PathRequest request;
                request.id = r.value<std::uint64_t>("id", 0);
                request.unit = unit;
                request.target = vecFrom(r.value("target", json::object()));
                request.kind = static_cast<PathOrderKind>(r.value("kind", 0));
                request.refresh = r.value("refresh", false);
                if (r.contains("patrolStart")) {
                    request.patrolStart = vecFrom(r["patrolStart"]);
                }
                queue.push_back(std::move(request));
            }
        };
        readQueue(state.value("requests", json::array()), m_pathRequests);
        readQueue(state.value("repaths", json::array()), m_repathRequests);
        for (const auto& entry : state.value("latest", json::array())) {
            if (auto unit = unitFrom(entry.value("unit", json::object()))) {
                unit->setPathRequest(entry.value<std::uint64_t>("request", 0));
            }
        }
        m_nextPathRequestId = state.value<std::uint64_t>("nextRequestId", 1);
        m_repathTimer = state.value("repathTimer", 0.0f);
    }

    std::shared_ptr<model::Unit> MovementSystem::findUnitHandle(
        world::GameWorld& world,
        model::Unit& unit) const {
        for (const auto& element : world.getElements()) {
            auto candidate = std::dynamic_pointer_cast<model::Unit>(element);
            if (candidate && candidate.get() == &unit) {
                return candidate;
            }
        }

        return nullptr;
    }

    void MovementSystem::enqueuePathRequest(
        world::GameWorld&,
        const std::shared_ptr<model::Unit>& unit,
        const model::Vector2D& target,
        const PathOrderKind kind,
        std::optional<model::Vector2D> patrolStart) {
        if (!unit || unit->getAction() == model::ActionType::Dead) {
            return;
        }

        // Copy before stop(): callers may pass a reference to the unit's own order
        // state (e.g. attackMoveTarget() when resuming attack-move), which stop()
        // clears. Reading it afterwards sent resumed units to world (0,0).
        const model::Vector2D requestedTarget = target;

        const auto id = m_nextPathRequestId++;
        unit->setPathRequest(id);

        // Cancel the current motion immediately; A* work itself is spread across ticks.
        if (kind != PathOrderKind::Patrol || patrolStart.has_value()) {
            unit->stop();
        }

        m_pathRequests.push_back(PathRequest {
            .id = id,
            .unit = unit,
            .target = requestedTarget,
            .kind = kind,
            .patrolStart = patrolStart
        });
    }

    void MovementSystem::processPathBatch(world::GameWorld& world) {
        if (m_pathRequests.empty() && m_repathRequests.empty()) {
            return;
        }

        // Units with an order still waiting for its path are about to leave. Seen as standing,
        // they would send the first ones of their group around it. One grid serves all units,
        // so it is made for the widest, like the clearance GameWorld keeps around structures.
        constexpr auto kWidestUnitRadius = sim::Fixed::fromInt(28);
        const auto crowded = crowdedCells(
            world.gridTransform(),
            path::GridRegion::between({ 0, 0 }, { world.gridWidth() - 1, world.gridHeight() - 1 }),
            standingUnits(world, [](const model::Unit& unit) {
                return unit.pathRequest() != 0;
            }),
            kWidestUnitRadius,
            sim::Fixed {});

        std::vector<PathJob> jobs;

        // Drains up to `maxCount` live requests from a queue into `jobs`, snapshotting
        // each unit's position (the resolve phase must not touch units). Mirrors the
        // old per-queue gating: skip dead/superseded units, and for replans skip any
        // unit no longer traveling.
        const auto collect = [&](std::deque<PathRequest>& queue,
                                 std::size_t maxCount,
                                 bool requireTraveling) {
            std::size_t taken = 0;
            while (taken < maxCount && !queue.empty()) {
                auto request = queue.front();
                queue.pop_front();

                auto unit = request.unit.lock();
                if (!unit) {
                    continue;
                }
                if (unit->getAction() == model::ActionType::Dead) {
                    unit->setPathRequest(0);
                    continue;
                }
                if (unit->pathRequest() != request.id) {
                    continue;  // cancelled, or superseded by a newer request
                }
                unit->setPathRequest(0);

                if (requireTraveling) {
                    const auto action = unit->getAction();
                    if (action != model::ActionType::Move &&
                        action != model::ActionType::Patrol) {
                        continue;
                    }
                }

                jobs.push_back(PathJob {
                    .unit = unit,
                    .unitPos = unit->getPosition(),
                    .flying = unit->isFlying(),
                    .target = request.target,
                    .kind = request.kind,
                    .patrolStart = request.patrolStart,
                    .refresh = request.refresh,
                    .plan = {}
                });
                ++taken;
            }
        };

        // Real orders claim their budget first; replans fill what is left.
        collect(m_pathRequests, kMaxPathRequestsPerTick, false);
        collect(m_repathRequests, kMaxRepathRequestsPerTick, true);
        if (jobs.empty()) {
            return;
        }

        const auto options = movementPathOptions(&crowded);

        // Resolve every request in parallel (pure grid reads; no unit mutation), then
        // apply results in `jobs` order — so the outcome is independent of how the
        // worker threads interleave and the simulation stays deterministic.
        if (jobs.size() > 1 && m_pathPool.workerCount() > 0) {
            axiontela::JobGroup group;
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                m_pathPool.submit(group, [&jobs, i, &world, &options] {
                    jobs[i].plan =
                        resolvePathPlan(world, jobs[i].unitPos, jobs[i].flying, jobs[i].target, options);
                });
            }
            group.wait();
        } else {
            for (auto& job : jobs) {
                job.plan = resolvePathPlan(world, job.unitPos, job.flying, job.target, options);
            }
        }

        for (auto& job : jobs) {
            auto unit = job.unit.lock();
            if (!unit) {
                continue;
            }
            applyPathPlan(world, *unit, job.target, job.kind, job.patrolStart, job.refresh, job.plan);
        }
    }

    void MovementSystem::enqueuePeriodicRepaths(world::GameWorld& world) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->isFlying()) {
                continue;  // nothing gets in the way of a flyer
            }

            // Only re-plan units that are actually traveling a path. Gather/Build/
            // Attack/Hold/Idle units are steered by their own logic, not a path tail.
            const auto action = unit->getAction();
            if (action != model::ActionType::Move &&
                action != model::ActionType::Patrol) {
                continue;
            }

            // Leave any unit that already has a pending order or replan alone, so a
            // replan never clobbers a freshly issued command.
            if (unit->pathRequest() != 0) {
                continue;
            }

            PathOrderKind kind = PathOrderKind::Move;
            if (unit->isPatrolActive()) {
                kind = PathOrderKind::Patrol;
            } else if (unit->isAttackMoveActive()) {
                kind = PathOrderKind::AttackMove;
            }

            const auto id = m_nextPathRequestId++;
            unit->setPathRequest(id);
            m_repathRequests.push_back(PathRequest {
                .id = id,
                .unit = unit,
                .target = unit->finalTargetWorld(),
                .kind = kind,
                .patrolStart = std::nullopt,
                .refresh = true
            });
        }
    }

}
