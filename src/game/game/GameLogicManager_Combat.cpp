#include "GameLogicManagerInternal.hpp"

namespace rts::core::manager {
    using namespace glm_detail;

    std::shared_ptr<model::IGameElement> GameLogicManager::findClosestAttackMoveTarget(
        const model::Unit& unit) const {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();
        const float acquireRadius = std::max(kAttackMoveAcquireRadius, unit.getAttackRange());
        const float acquireRadiusSq = acquireRadius * acquireRadius;

        for (auto candidate : world::queryRadius(m_world, unit.getPosition(), acquireRadius)) {
            if (!candidate || !unit.canAttackTarget(candidate.get())) {
                continue;
            }

            const float candidateDistanceSq = distanceSq(
                candidate->getPosition(),
                unit.getPosition()
            );
            if (candidateDistanceSq <= acquireRadiusSq &&
                candidateDistanceSq < bestDistanceSq) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = candidate;
            }
        }

        return bestTarget;
    }

    void GameLogicManager::handleAttackMoveOrders() {
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->isAttackMoveActive()) {
                continue;
            }

            if (unit->isAttackMoveSearching()) {
                if (auto target = findClosestAttackMoveTarget(*unit)) {
                    unit->attackMoveEngage(target.get());
                    continue;
                }
            }

            if (unit->needsAttackMoveResume()) {
                m_movement.issueAttackMove(m_world, *unit, unit->attackMoveTarget());
            } else if (unit->getAction() == model::ActionType::Idle) {
                unit->stop();
            }
        }
    }

    void GameLogicManager::handleAttackRetargets() {
        for (const auto& element : m_world.getElements()) {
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

            if (auto target = findClosestAttackMoveTarget(*unit)) {
                unit->attack(target.get());
            } else {
                unit->clearAttackRetarget();
            }
        }
    }

    std::shared_ptr<model::IGameElement> GameLogicManager::findClosestPatrolTarget(
        const model::Unit& unit) const {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();
        const float acquireRadius = std::max(kAttackMoveAcquireRadius, unit.getAttackRange());
        const float acquireRadiusSq = acquireRadius * acquireRadius;

        for (auto candidate : world::queryRadius(m_world, unit.getPosition(), acquireRadius)) {
            if (!candidate || !unit.canAttackTarget(candidate.get())) {
                continue;
            }

            const float candidateDistanceSq = distanceSq(
                candidate->getPosition(),
                unit.getPosition()
            );
            if (candidateDistanceSq <= acquireRadiusSq &&
                candidateDistanceSq < bestDistanceSq) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = candidate;
            }
        }

        return bestTarget;
    }

    void GameLogicManager::handlePatrolOrders() {
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->isPatrolActive()) {
                continue;
            }

            if (unit->isPatrolSearching()) {
                if (auto target = findClosestPatrolTarget(*unit)) {
                    unit->patrolEngage(target.get());
                    continue;
                }
            }

            if (unit->needsPatrolResume()) {
                m_movement.issuePatrol(m_world, *unit, unit->patrolDestination());
            }
        }
    }

    std::shared_ptr<model::IGameElement> GameLogicManager::findClosestHoldTarget(
        const model::Unit& unit) const {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();
        // Range is gated per-candidate (weapon range + that target's body radius),
        // so the query is widened by the largest footprint reach to still surface a
        // big building whose center sits just past weapon range.
        const float queryRadius = unit.getAttackRange() + kMaxTargetHitRadius;

        for (auto candidate : world::queryRadius(m_world, unit.getPosition(), queryRadius)) {
            if (!candidate || !unit.canAttackTarget(candidate.get())) {
                continue;
            }

            const float effectiveRange = unit.getAttackRange() + candidate->attackHitRadius();
            const float candidateDistanceSq = distanceSq(
                candidate->getPosition(),
                unit.getPosition()
            );
            if (candidateDistanceSq <= effectiveRange * effectiveRange &&
                candidateDistanceSq < bestDistanceSq) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = candidate;
            }
        }

        return bestTarget;
    }

    void GameLogicManager::handleHoldPositionOrders() {
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() == model::ActionType::Dead ||
                !unit->isHoldingPosition()) {
                continue;
            }

            if (auto target = findClosestHoldTarget(*unit)) {
                unit->holdEngage(target.get());
            }
        }
    }

    std::shared_ptr<model::IGameElement> GameLogicManager::findClosestIdleTarget(
        const model::Unit& unit) const {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();
        // An idle unit watches its full sight radius for enemies to engage, with
        // the shared acquire radius and its own weapon range as lower bounds so a
        // long-range or wide-sighted unit still reaches what it can perceive.
        const float sightWorld = unit.getSightRange() * m_world.gridTransform().tileSize;
        const float acquireRadius = std::max(
            { kAttackMoveAcquireRadius, unit.getAttackRange(), sightWorld });
        const float acquireRadiusSq = acquireRadius * acquireRadius;

        for (auto candidate : world::queryRadius(m_world, unit.getPosition(), acquireRadius)) {
            if (!candidate || !unit.canAttackTarget(candidate.get())) {
                continue;
            }

            const float candidateDistanceSq = distanceSq(
                candidate->getPosition(),
                unit.getPosition()
            );
            if (candidateDistanceSq <= acquireRadiusSq &&
                candidateDistanceSq < bestDistanceSq) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = candidate;
            }
        }

        return bestTarget;
    }

    void GameLogicManager::handleIdleAutoAcquire() {
        for (const auto& element : m_world.getElements()) {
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
            // Passive (portfolio) mode: the enemy never engages on its own; only
            // the player's idle units auto-acquire nearby threats.
            if (kAiPassive && unit->getTeamId() == model::TeamId::Enemy) {
                continue;
            }

            if (auto target = findClosestIdleTarget(*unit)) {
                unit->attack(target.get());
            }
        }
    }

    void GameLogicManager::handleAttackCommand(const command::AttackCommand& cmd) {
        auto lock = m_world.acquireWriteLock();
        if (inputLocked()) return;

        if (!cmd.hasWorldTarget()) {
            return;
        }

        int attackerTeam = model::TeamId::Neutral;
        for (const auto& weak : m_selection.selected()) {
            if (auto unit = weak.lock(); unit && unit->getAction() != model::ActionType::Dead) {
                attackerTeam = unit->getTeamId();
                break;
            }
        }

        // Prefer the EntityId the UI captured under the cursor, but only when it
        // resolves to a live resource or opposing unit near the click — otherwise
        // fall back to selection-aware positional resolution (unchanged UX).
        std::shared_ptr<model::IGameElement> target;
        if (core::ecs::isValid(cmd.targetEntityId())) {
            if (auto byId = m_world.resolve(cmd.targetEntityId())) {
                const bool validKind = std::dynamic_pointer_cast<model::ResourceNode>(byId) ||
                                       isOpposingTeam(attackerTeam, byId->getTeamId());
                const bool nearClick =
                    distanceSq(byId->getPosition(), cmd.target()) <= kAttackTargetPickRadiusSq;
                if (validKind && nearClick) {
                    target = std::move(byId);
                }
            }
        }
        if (!target) {
            target = findCommandTargetAt(cmd.target(), m_selection.selected());
        }
        if (!target) {
            if (cmd.append()) {
                queueMoveOrderForSelected(cmd.target());
                world::emitSound(m_world, world::SoundCue::MoveOrder, cmd.target(), 44.0f);
                return;
            }
            world::emitSound(m_world, world::SoundCue::MoveOrder, cmd.target(), 48.0f);
            m_movement.issueMove(m_world, m_selection.selected(), cmd.target());
            return;
        }

        // Shift-append: queue the smart action behind any existing orders so the
        // player can chain move/attack/gather steps (the order resolves its target
        // by EntityId when it runs).
        if (cmd.append()) {
            if (std::dynamic_pointer_cast<model::ResourceNode>(target)) {
                enqueueOrderForSelected(
                    model::UnitOrder { .type = model::OrderType::Gather,
                                       .targetEntityId = target->entityId() },
                    /*gatherersOnly=*/true);
                world::emitSound(m_world, world::SoundCue::ResourceGather,
                                 target->getPosition(), 42.0f);
            } else if (isOpposingTeam(attackerTeam, target->getTeamId())) {
                enqueueOrderForSelected(
                    model::UnitOrder { .type = model::OrderType::Attack,
                                       .targetEntityId = target->entityId() },
                    /*gatherersOnly=*/false);
                world::emitSound(m_world, world::SoundCue::AttackOrder,
                                 target->getPosition(), 56.0f);
            } else {
                queueMoveOrderForSelected(target->getPosition());
                world::emitSound(m_world, world::SoundCue::MoveOrder,
                                 target->getPosition(), 44.0f);
            }
            return;
        }

        if (auto resource = std::dynamic_pointer_cast<model::ResourceNode>(target)) {
            clearSelectedUnitOrderQueues();
            issueGatherToResource(*resource);
            world::emitSound(m_world, world::SoundCue::ResourceGather,
                             resource->getPosition(), 46.0f);
            return;
        }

        // Right-click follows RTS convention: friendly target means move/approach,
        // opposing team target means attack.
        if (!isOpposingTeam(attackerTeam, target->getTeamId())) {
            world::emitSound(m_world, world::SoundCue::MoveOrder,
                             target->getPosition(), 44.0f);
            m_movement.issueMove(m_world, m_selection.selected(), target->getPosition());
            return;
        }

        clearSelectedUnitOrderQueues();
        world::emitSound(m_world, world::SoundCue::AttackOrder,
                         target->getPosition(), 60.0f);
        for (const auto& weak : m_selection.selected()) {
            if (auto attacker = weak.lock();
                attacker &&
                attacker.get() != target.get() &&
                attacker->getAction() != model::ActionType::Dead) {
                attacker->attack(target.get());
            }
        }
    }

    void GameLogicManager::handleAttackMoveCommand(const command::AttackMoveCommand& cmd) {
        auto lock = m_world.acquireWriteLock();
        if (inputLocked()) return;

        clearSelectedUnitOrderQueues();
        world::emitSound(m_world, world::SoundCue::AttackOrder, cmd.target(), 54.0f);
        m_movement.issueAttackMove(m_world, m_selection.selected(), cmd.target());
    }

    void GameLogicManager::handlePatrolCommand(const command::PatrolCommand& cmd) {
        auto lock = m_world.acquireWriteLock();
        if (inputLocked()) return;

        clearSelectedUnitOrderQueues();
        world::emitSound(m_world, world::SoundCue::MoveOrder, cmd.to(), 42.0f);
        m_movement.issuePatrol(m_world, m_selection.selected(), cmd.to());
    }
}
