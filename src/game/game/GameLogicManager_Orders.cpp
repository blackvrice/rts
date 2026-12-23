#include "GameLogicManagerInternal.hpp"

namespace rts::core::manager {
    using namespace glm_detail;

    void GameLogicManager::selectElement(core::model::IGameElement &element) {
        m_selection.selectElement(element);
    }

    void GameLogicManager::addSelectedElement(core::model::IGameElement &element) {
        m_selection.addSelectedElement(element);
    }

    void GameLogicManager::clearSelection() {
        m_selection.clear();
    }

    bool GameLogicManager::canMoveUnitTo(
        const core::model::Unit &unit,
        const core::model::Vector2D &pos) const {
        return m_collision.canMoveUnitTo(m_world, unit, pos);
    }

    void GameLogicManager::handleMoveCommand(const command::MoveCommand& cmd) {
        auto lock = m_world.acquireWriteLock();
        if (inputLocked()) return;

        if (cmd.append()) {
            queueMoveOrderForSelected(cmd.target());
            return;
        }

        // A move order on a selected production building sets its rally point instead
        // of moving the (immobile) building.
        for (const auto& weak : m_selection.selected()) {
            if (auto building = std::dynamic_pointer_cast<model::Building>(weak.lock());
                building && building->getAction() != model::ActionType::Dead) {
                building->setRallyPoint(cmd.target());
                world::emitEffect(m_world, world::EffectType::ConstructionDust,
                                  cmd.target(), 34.0f, 0.35f);
            }
        }
        world::emitSound(m_world, world::SoundCue::MoveOrder, cmd.target(), 48.0f);
        m_movement.issueMove(m_world, m_selection.selected(), cmd.target());
    }

    std::shared_ptr<model::IGameElement> GameLogicManager::findCommandTargetAt(
        const model::Vector2D& target,
        const SelectionSystem::SelectedList& selected) const {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();

        for (auto candidate : world::queryRadius(m_world, target, kAttackTargetPickRadius)) {
            if (!candidate ||
                candidate->getAction() == model::ActionType::Dead) {
                continue;
            }

            const bool alreadySelected = selectionContains(selected, candidate.get());
            const bool selectedResource =
                alreadySelected && std::dynamic_pointer_cast<model::ResourceNode>(candidate);
            // Drag-select can include resource nodes; workers still need the selected resource as a gather target.
            if (alreadySelected && !selectedResource) {
                continue;
            }

            const float candidateDistanceSq = distanceSq(candidate->getPosition(), target);
            if (candidateDistanceSq <= kAttackTargetPickRadiusSq &&
                candidateDistanceSq < bestDistanceSq) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = std::move(candidate);
            }
        }

        return bestTarget;
    }

    void GameLogicManager::clearSelectedUnitOrderQueues() {
        m_movement.cancelQueuedPaths(m_selection.selected());
        for (const auto& weak : m_selection.selected()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            if (unit && unit->getAction() != model::ActionType::Dead) {
                unit->clearOrderQueue();
            }
        }
    }

    void GameLogicManager::queueMoveOrderForSelected(const model::Vector2D& target) {
        for (const auto& assignment : m_movement.formationTargets(m_world, m_selection.selected(), target)) {
            auto unit = assignment.unit;
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }

            unit->enqueueOrder(model::UnitOrder {
                .type = model::OrderType::Move,
                .targetPosition = assignment.target
            });

            // Shift-clicking while idle should still begin the first queued waypoint.
            if (unit->getAction() == model::ActionType::Idle) {
                issueNextQueuedOrder(*unit);
            }
        }
    }

    void GameLogicManager::enqueueOrderForSelected(const model::UnitOrder& order, const bool gatherersOnly) {
        for (const auto& weak : m_selection.selected()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            if (gatherersOnly && !unit->canGather()) {
                continue;
            }
            unit->enqueueOrder(order);
            // Kick off the first queued step right away when the unit is idle.
            if (unit->getAction() == model::ActionType::Idle) {
                issueNextQueuedOrder(*unit);
            }
        }
    }

    void GameLogicManager::issueNextQueuedOrder(model::Unit& unit) {
        // Pop orders until one can be started; dead/invalid targets are skipped so
        // the queue advances instead of stalling.
        while (auto order = unit.popNextOrder()) {
            switch (order->type) {
                case model::OrderType::Move:
                    m_movement.issueMove(m_world, unit, order->targetPosition, false);
                    return;
                case model::OrderType::AttackMove:
                    m_movement.issueAttackMove(m_world, unit, order->targetPosition);
                    return;
                case model::OrderType::Patrol:
                    m_movement.issuePatrol(m_world, unit, order->targetPosition);
                    return;
                case model::OrderType::Attack: {
                    auto target = m_world.resolve(order->targetEntityId);
                    if (target && target.get() != &unit &&
                        target->getAction() != model::ActionType::Dead) {
                        unit.attack(target.get());
                        return;
                    }
                    break;  // target gone: fall through to the next queued order
                }
                case model::OrderType::Gather: {
                    auto resource = std::dynamic_pointer_cast<model::ResourceNode>(
                        m_world.resolve(order->targetEntityId));
                    if (unit.canGather() && resource && !resource->isDepleted()) {
                        if (auto dropOff = findClosestDropOffFor(unit)) {
                            unit.gather(resource.get(), dropOff.get());
                            return;
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }
    }

    void GameLogicManager::handleQueuedOrders() {
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit ||
                unit->getAction() != model::ActionType::Idle ||
                !unit->hasQueuedOrders()) {
                continue;
            }

            issueNextQueuedOrder(*unit);
        }
    }
}
