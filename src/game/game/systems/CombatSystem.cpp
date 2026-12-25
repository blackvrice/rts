#include "game/game/systems/CombatSystem.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

#include "core/model/IGameElement.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/AttackRoutePlanner.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"

namespace rts::core::manager {
    namespace {
        constexpr float kAttackMoveAcquireRadius = 220.0f;
        // Upper bound on the distance from a target's center to its body's edge
        // (largest building footprint half-diagonal). Queries go by center, so they
        // are widened by this much before the per-target range check.
        constexpr float kMaxTargetBodyRadius = 200.0f;

        // Closest attackable enemy whose body starts within `radius`. A building is
        // noticed by its edge: measured to the center, a unit stopped by the walls of
        // a large one never got close enough to see it. Candidates are still ranked
        // by center, so a unit in front of a building stays the closer target.
        //
        // An enemy behind water, a wall or a building comes after every enemy the unit can walk
        // straight up to, and only counts when the way around is short.
        std::shared_ptr<model::IGameElement> findClosestTargetWithin(
            const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision,
            const float radius) {
            std::shared_ptr<model::IGameElement> bestTarget;
            std::shared_ptr<model::IGameElement> bestObstructed;
            float bestDistanceSq = std::numeric_limits<float>::max();
            float bestObstructedSq = std::numeric_limits<float>::max();
            const sim::Fixed noticeDistance = sim::Fixed::fromFloat(radius);

            for (auto candidate : world::queryRadius(
                     world, unit.getPosition(), radius + kMaxTargetBodyRadius)) {
                if (!candidate || !unit.canAttackTarget(candidate.get()) ||
                    unit.distanceToBody(*candidate) > noticeDistance) {
                    continue;
                }

                const float candidateDistanceSq = queries::distanceSq(
                    candidate->getPosition(),
                    unit.getPosition()
                );
                if (candidateDistanceSq >= bestDistanceSq) {
                    continue;
                }
                if (!isChaseObstructed(world, unit, *candidate)) {
                    bestDistanceSq = candidateDistanceSq;
                    bestTarget = candidate;
                } else if (candidateDistanceSq < bestObstructedSq) {
                    bestObstructedSq = candidateDistanceSq;
                    bestObstructed = candidate;
                }
            }
            if (bestTarget || !bestObstructed) {
                return bestTarget;
            }

            // Looking for the way around is a path search, so units take turns.
            constexpr std::uint64_t kLookIntervalTicks = sim::kLogicTickHz / 2;
            const bool looksNow =
                (world.currentTick() + unit.entityId().index) % kLookIntervalTicks == 0;
            int ignored = 0;  // a short walk is a small search
            return looksNow && planAttackRoute(
                       world, unit, *bestObstructed, collision, kMaxUnorderedWalk, ignored)
                       ? bestObstructed
                       : nullptr;
        }

        // The enemy whose shot hit `unit` in this tick, wherever it stands: an archer shoots
        // from farther away than most units look for enemies. The way around may not be longer
        // than for any other enemy the unit picks by itself.
        std::shared_ptr<model::IGameElement> findShooter(
            const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision) {
            auto shooter = world.resolve(unit.shotBy());
            if (!shooter || !unit.canAttackTarget(shooter.get())) {
                return nullptr;
            }
            int ignored = 0;  // a short walk is a small search
            const bool reachable =
                !isChaseObstructed(world, unit, *shooter) ||
                planAttackRoute(world, unit, *shooter, collision, kMaxUnorderedWalk, ignored);
            return reachable ? shooter : nullptr;
        }

        void forgetShots(const world::GameWorld& world) {
            for (const auto& element : world.getElements()) {
                if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                    unit->forgetShot();
                }
            }
        }
    }

    void CombatSystem::update(
        world::GameWorld& world, MovementSystem& movement, const CollisionSystem& collision,
        const bool enemyAiPassive) const {
        handleAttackRetargets(world, collision);
        handleAttackMoveOrders(world, movement, collision);
        handlePatrolOrders(world, movement, collision);
        handleHoldPositionOrders(world);
        handleIdleAutoAcquire(world, collision, enemyAiPassive);
        forgetShots(world);
    }

    std::shared_ptr<model::IGameElement> CombatSystem::findClosestAcquireTarget(
        const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision) {
        auto target = findClosestTargetWithin(
            world, unit, collision, std::max(kAttackMoveAcquireRadius, unit.getAttackRange()));
        return target ? target : findShooter(world, unit, collision);
    }

    void CombatSystem::handleAttackMoveOrders(
        world::GameWorld& world, MovementSystem& movement, const CollisionSystem& collision) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->isAttackMoveActive()) {
                continue;
            }

            if (unit->isAttackMoveSearching()) {
                if (auto target = findClosestAcquireTarget(world, *unit, collision)) {
                    unit->attackMoveEngage(target.get());
                    continue;
                }
            }

            if (unit->needsAttackMoveResume()) {
                movement.issueAttackMove(world, *unit, unit->attackMoveTarget());
            } else if (unit->getAction() == model::ActionType::Idle) {
                unit->stop();
            }
        }
    }

    void CombatSystem::handleAttackRetargets(
        world::GameWorld& world, const CollisionSystem& collision) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->needsAttackRetarget()) {
                continue;
            }

            // A queued command takes precedence over auto-retargeting: once the
            // direct attack target dies, fall through to the next queued order.
            if (unit->hasQueuedOrders()) {
                unit->clearAttackRetarget();
                continue;
            }

            if (auto target = findClosestAcquireTarget(world, *unit, collision)) {
                unit->attack(target.get());
            } else {
                unit->clearAttackRetarget();
            }
        }
    }

    void CombatSystem::handlePatrolOrders(
        world::GameWorld& world, MovementSystem& movement, const CollisionSystem& collision) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->isPatrolActive()) {
                continue;
            }

            if (unit->isPatrolSearching()) {
                if (auto target = findClosestAcquireTarget(world, *unit, collision)) {
                    unit->patrolEngage(target.get());
                    continue;
                }
            }

            if (unit->needsPatrolResume()) {
                movement.issuePatrol(world, *unit, unit->patrolDestination());
            }
        }
    }

    std::shared_ptr<model::IGameElement> CombatSystem::findClosestHoldTarget(
        const world::GameWorld& world, const model::Unit& unit) {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();
        // Range is gated per candidate, to the edge of that target's body, so the
        // query is widened by the largest footprint reach to still surface a big
        // building whose center sits past weapon range.
        const float queryRadius = unit.getAttackRange() + kMaxTargetBodyRadius;

        for (auto candidate : world::queryRadius(world, unit.getPosition(), queryRadius)) {
            if (!candidate || !unit.canAttackTarget(candidate.get())) {
                continue;
            }

            const float candidateDistanceSq = queries::distanceSq(
                candidate->getPosition(),
                unit.getPosition()
            );
            if (candidateDistanceSq < bestDistanceSq && unit.isInWeaponRange(*candidate)) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = candidate;
            }
        }

        return bestTarget;
    }

    void CombatSystem::handleHoldPositionOrders(world::GameWorld& world) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->isHoldingPosition()) {
                continue;
            }

            if (auto target = findClosestHoldTarget(world, *unit)) {
                unit->holdEngage(target.get());
            }
        }
    }

    std::shared_ptr<model::IGameElement> CombatSystem::findClosestIdleTarget(
        const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision) {
        // An idle unit watches its full sight radius for enemies to engage, with
        // the shared acquire radius and its own weapon range as lower bounds so a
        // long-range or wide-sighted unit still reaches what it can perceive.
        const float sightWorld = unit.getSightRange() * world.gridTransform().tileSize;
        return findClosestTargetWithin(
            world, unit, collision,
            std::max({ kAttackMoveAcquireRadius, unit.getAttackRange(), sightWorld }));
    }

    void CombatSystem::handleIdleAutoAcquire(
        world::GameWorld& world, const CollisionSystem& collision, const bool enemyAiPassive) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            // Only genuinely idle, combat-capable units acquire on their own.
            // Move/Attack/Hold/Gather/Build all report a non-Idle action, so a unit
            // carrying out any explicit order is skipped here. Workers keep mining,
            // and units already steered by another pass (attack-move, patrol,
            // post-kill retarget, or a queued order) are left to that pass.
            if (!unit || unit->getAction() != model::ActionType::Idle) {
                continue;
            }
            if (!unit->autoAcquiresTargets() ||
                unit->isAttackMoveActive() ||
                unit->isPatrolActive() ||
                unit->needsAttackRetarget() ||
                unit->hasQueuedOrders()) {
                continue;
            }
            // Passive mode (MatchConfig debug switch): AI players never engage on
            // their own, but their units fight back, as they do when hit in melee.
            const bool startsFights = !enemyAiPassive || !world.isAiControlled(unit->getTeamId());
            auto target = startsFights ? findClosestIdleTarget(world, *unit, collision) : nullptr;
            if (!target) {
                target = findShooter(world, *unit, collision);
            }
            if (target) {
                unit->attack(target.get());
            }
        }
    }
}
