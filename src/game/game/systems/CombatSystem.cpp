#include "game/game/systems/CombatSystem.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

#include "core/data/DataRegistry.hpp"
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
        // Upper bound on the distance from a target's center to its body's edge
        // (half the diagonal of a hall, on cells of 64). Queries go by center, so they
        // are widened by this much before the per-target range check.
        constexpr float kMaxTargetBodyRadius = 300.0f;

        // Distance from center to center. For a unit that goes for flyers first, everything on the
        // ground comes after every flyer: this is more than any map is wide.
        float rankedDistanceSq(const model::Unit& unit, const model::IGameElement& target) {
            constexpr float kAfterFlyers = 1.0e9f;
            const bool later = unit.prefersAir() && target.movementDomain() != data::MovementDomain::Air;
            return queries::distanceSq(target.getPosition(), unit.getPosition()) + (later ? kAfterFlyers : 0.0f);
        }

        // Closest attackable enemy whose body starts within the unit's acquisition range. A building is
        // noticed by its edge: measured to the center, a unit stopped by the walls of
        // a large one never got close enough to see it. Candidates are still ranked
        // by center, so a unit in front of a building stays the closer target.
        //
        // An enemy behind water, a wall or a building comes after every enemy the unit can walk
        // straight up to, and only counts when the way around is short.
        std::shared_ptr<model::IGameElement> findClosestNoticed(
            const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision) {
            const float radius = unit.getAcquisitionRange();
            std::shared_ptr<model::IGameElement> bestTarget;
            std::shared_ptr<model::IGameElement> bestObstructed;
            float bestDistanceSq = std::numeric_limits<float>::max();
            float bestObstructedSq = std::numeric_limits<float>::max();
            const sim::Fixed noticeDistance = sim::Fixed::fromFloat(radius);

            for (auto candidate : world::queryRadius(
                     world, unit.getPosition(), radius + kMaxTargetBodyRadius)) {
                if (!candidate || !unit.canAttackTarget(candidate.get()) ||
                    unit.distanceToBody(*candidate) > noticeDistance || world.isOutOfSightAbove(unit, *candidate)) {
                    continue;
                }

                const float candidateDistanceSq = rankedDistanceSq(unit, *candidate);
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

        // The smaller share of its HP left; the older unit when it is the same.
        bool needsHealingMore(const model::Unit& a, const model::Unit& b) {
            const auto raw = [](const float hp) { return static_cast<std::int64_t>(sim::Fixed::fromFloat(hp).raw()); };
            // a.hp / a.max against b.hp / b.max without the division
            const auto shareA = raw(a.getHp()) * raw(b.getMaxHp());
            const auto shareB = raw(b.getHp()) * raw(a.getMaxHp());
            return shareA != shareB ? shareA < shareB : a.entityId().index < b.entityId().index;
        }

        bool isCloser(const model::Unit& from, const model::Unit& a, const model::Unit& b) {
            const auto distanceA = from.distanceToBody(a);
            const auto distanceB = from.distanceToBody(b);
            return distanceA != distanceB ? distanceA < distanceB : a.entityId().index < b.entityId().index;
        }

        // Someone on the way elsewhere would lead the healer away from its place.
        bool isWorthWalkingTo(const model::Unit& healer, const model::Unit& ally) {
            return !ally.isTraveling() &&
                   healer.distanceToBody(ally) <= sim::Fixed::fromFloat(healer.getAcquisitionRange());
        }

        // On a map with high ground: who shoots from up there shows itself to those it hits, and who still aims
        // at a place its side no longer sees lets go of it.
        void lookUp(const world::GameWorld& world) {
            constexpr float kRevealSeconds = 2.0f;
            if (world.levels().empty()) return;
            for (const auto& element : world.getElements()) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (!unit || unit->getAction() == model::ActionType::Dead) continue;
                const auto shooter = std::dynamic_pointer_cast<model::Unit>(world.resolve(unit->shotBy()));
                const bool justHit = shooter && world.areEnemies(unit->getTeamId(), shooter->getTeamId());
                if (justHit && world.isOutOfSightAbove(*unit, *shooter)) {
                    shooter->reveal(unit->getTeamId(), kRevealSeconds);
                }
                const auto* target = unit->getAction() == model::ActionType::Attack ? unit->attackTarget() : nullptr;
                if (target && target != shooter.get() && unit->canAttackTarget(target) && unit->isBetweenSwings() &&
                    unit->isInWeaponRange(*target) && world.isOutOfSightAbove(*unit, *target)) {
                    // Not from farther away: whoever is on the way up the ramp will see it again.
                    unit->endAttack();
                }
            }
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
        lookUp(world);
        handleHealers(world);
        handleAttackRetargets(world, collision);
        handleAttackMoveOrders(world, movement, collision);
        handlePatrolOrders(world, movement, collision);
        handleHoldPositionOrders(world);
        handleIdleAutoAcquire(world, collision, enemyAiPassive);
        forgetShots(world);
    }

    std::shared_ptr<model::IGameElement> CombatSystem::findClosestAcquireTarget(
        const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision) {
        auto target = findClosestNoticed(world, unit, collision);
        return target ? target : findShooter(world, unit, collision);
    }

    std::shared_ptr<model::IGameElement> CombatSystem::findHealTarget(
        const world::GameWorld& world, const model::Unit& healer, const bool mayWalk) {
        std::shared_ptr<model::Unit> weakest;   // of those in reach
        std::shared_ptr<model::Unit> closest;   // of the others
        const float noticed = std::max(healer.getAcquisitionRange(), healer.getAttackRange() + kMaxTargetBodyRadius);
        for (const auto& candidate : world::queryRadius(world, healer.getPosition(), noticed)) {
            const auto ally = std::dynamic_pointer_cast<model::Unit>(candidate);
            if (!ally || !healer.canHealTarget(ally.get())) {
                continue;
            }
            // More of them would only stand about.
            if (healer.canRepair() && queries::otherRepairers(world, *ally, healer) >=
                                          data::DataRegistry::global().repairRule().maxHelpers) {
                continue;
            }
            if (healer.isInWeaponRange(*ally)) {
                if (!weakest || needsHealingMore(*ally, *weakest)) {
                    weakest = ally;
                }
            } else if (mayWalk && isWorthWalkingTo(healer, *ally) &&
                       (!closest || isCloser(healer, *ally, *closest)) &&
                       !isChaseObstructed(world, healer, *ally)) {
                closest = ally;
            }
        }
        return weakest ? weakest : closest;
    }

    void CombatSystem::handleHealers(world::GameWorld& world) {
        for (const auto& element : world.getElements()) {
            const auto healer = std::dynamic_pointer_cast<model::Unit>(element);
            if (!healer || !healer->canHeal()) {
                continue;
            }
            // On hold it goes by handleHoldPositionOrders. A swing is always finished first.
            const bool swings = healer->getAction() == model::ActionType::Attack;
            if (swings ? !healer->isBetweenSwings() : !healer->isFreeToFight()) {
                continue;
            }

            const bool heals = swings && healer->isHealing();
            const auto* current = dynamic_cast<const model::Unit*>(healer->attackTarget());
            if (healer->canGather()) {
                // Workers repair what they are told to and then go back to what they did before.
                if (heals && !healer->canHealTarget(current)) {
                    healer->endAttack();
                }
                continue;
            }
            std::shared_ptr<model::IGameElement> ally;
            if (heals && healer->hasQueuedOrders()) {
                // Orders are waiting: it goes on once this one friend is well.
                if (healer->canHealTarget(current) &&
                    (healer->isInWeaponRange(*current) || isWorthWalkingTo(*healer, *current))) {
                    continue;
                }
            } else {
                ally = findHealTarget(world, *healer, true);
            }

            if (ally && !(swings && ally.get() == current)) {
                healer->healEngage(ally.get());
            } else if (!ally && heals) {
                healer->endAttack();
            }
        }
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
            if (!candidate || !unit.canAttackTarget(candidate.get()) || world.isOutOfSightAbove(unit, *candidate)) {
                continue;
            }

            const float candidateDistanceSq = rankedDistanceSq(unit, *candidate);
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

            auto target = unit->canHeal() && !unit->canGather() ? findHealTarget(world, *unit, false) : nullptr;
            if (!target) {
                target = findClosestHoldTarget(world, *unit);
            }
            if (target) {
                unit->holdEngage(target.get());
            }
        }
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
            const auto target = startsFights ? findClosestAcquireTarget(world, *unit, collision)
                                             : findShooter(world, *unit, collision);
            if (target) {
                unit->attack(target.get());
            }
        }
    }
}
