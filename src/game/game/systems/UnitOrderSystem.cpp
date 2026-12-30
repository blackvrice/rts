#include "game/game/systems/UnitOrderSystem.hpp"

#include <algorithm>
#include <memory>

#include "core/command/LogicCommand.hpp"
#include "core/ecs/EntityId.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/ConversionSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/FusionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"

namespace rts::core::manager {
    namespace {
        // Orders at the player's own mine mean the resource below it, once it can be worked.
        void reachThroughMine(const world::GameWorld& world, std::shared_ptr<model::IGameElement>& target) {
            const int team = world.localPlayerId();
            if (!target || target->getTeamId() != team) return;
            if (auto node = queries::resourceUnder(world, *target); node && node->isOpenTo(team)) {
                target = std::move(node);
            }
        }

        bool hasGatherer(const SelectionSystem::SelectedList& selected) {
            return std::ranges::any_of(selected, [](const auto& weak) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                return unit && unit->canGather();
            });
        }

        // A vein nobody of the player's has built on. Tells the player what is missing.
        bool refusesWorkers(world::GameWorld& world, const SelectionSystem::SelectedList& selected,
                            const model::IGameElement& target) {
            const auto* node = dynamic_cast<const model::ResourceNode*>(&target);
            if (!node || node->isOpenTo(world.localPlayerId()) || !hasGatherer(selected)) return false;
            world::emitRefusal(world, world.localPlayerId(), { .reason = world::RefusalReason::NeedsExtractor });
            return true;
        }

        struct SplitSelection {
            SelectionSystem::SelectedList builders;
            SelectionSystem::SelectedList others;
        };

        SplitSelection splitBuilders(const SelectionSystem::SelectedList& selected) {
            SplitSelection split;
            for (const auto& weak : selected) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                (unit && unit->canBuild() ? split.builders : split.others).push_back(weak);
            }
            return split;
        }
    }

    void UnitOrderSystem::move(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const command::MoveCommand& cmd) {
        if (rallySelectedBuildings(world, selected, cmd.target())) {
            return;
        }
        if (cmd.append()) {
            queueMoveOrderForSelected(world, selected, cmd.target());
            return;
        }

        world::emitSound(world, world::SoundCue::MoveOrder, cmd.target(), 48.0f);
        m_movement.issueMove(world, selected, cmd.target());
    }

    void UnitOrderSystem::attack(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const command::AttackCommand& cmd) {
        if (!cmd.hasWorldTarget()) {
            return;
        }
        if (rallySelectedBuildings(world, selected, cmd.target())) {
            return;
        }

        const int attackerTeam = world.localPlayerId();

        // Prefer the EntityId the UI captured under the cursor, but only when it
        // resolves to a live resource or opposing unit near the click — otherwise
        // fall back to selection-aware positional resolution (unchanged UX).
        std::shared_ptr<model::IGameElement> target;
        if (ecs::isValid(cmd.targetEntityId())) {
            if (auto byId = world.resolve(cmd.targetEntityId())) {
                const bool validKind = std::dynamic_pointer_cast<model::ResourceNode>(byId) ||
                                       world.areEnemies(attackerTeam, byId->getTeamId());
                const bool nearClick = queries::clickHit(*byId, cmd.target()).isCommandTarget();
                if (validKind && nearClick && !queries::isBuiltOver(*byId)) {
                    target = std::move(byId);
                }
            }
        }
        if (!target) {
            target = queries::findCommandTargetAt(world, cmd.target(), selected);
        }
        if (!target) {
            if (cmd.append()) {
                queueMoveOrderForSelected(world, selected, cmd.target());
                world::emitSound(world, world::SoundCue::MoveOrder, cmd.target(), 44.0f);
                return;
            }
            world::emitSound(world, world::SoundCue::MoveOrder, cmd.target(), 48.0f);
            m_movement.issueMove(world, selected, cmd.target());
            return;
        }

        // Builders take care of a building of their own, and the rest goes there.
        const auto ownBuilding = std::dynamic_pointer_cast<model::Building>(target);
        if (ownBuilding && ownBuilding->getTeamId() == attackerTeam && ownBuilding->needsWork()) {
            const auto [builders, rest] = splitBuilders(selected);
            const bool hasWork = std::ranges::any_of(builders, [&](const auto& weak) {
                const auto worker = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                return worker && ConstructionSystem::hasWorkFor(*worker, *ownBuilding);
            });
            if (hasWork) {
                workOn(world, builders, *ownBuilding, cmd.append());
                const auto others = helpFriend(world, rest, *target, cmd.append());
                if (cmd.append()) {
                    queueMoveOrderForSelected(world, others, target->getPosition());
                } else {
                    m_movement.issueMove(world, others, target->getPosition());
                }
                return;
            }
        }

        reachThroughMine(world, target);
        if (refusesWorkers(world, selected, *target)) {
            return;
        }

        // Shift-append: queue the smart action behind any existing orders so the
        // player can chain move/attack/gather steps (the order resolves its target
        // by EntityId when it runs).
        if (cmd.append()) {
            if (std::dynamic_pointer_cast<model::ResourceNode>(target)) {
                enqueueOrderForSelected(
                    world, selected,
                    model::UnitOrder { .type = model::OrderType::Gather,
                                       .targetEntityId = target->entityId() },
                    /*gatherersOnly=*/true);
                world::emitSound(world, world::SoundCue::ResourceGather,
                                 target->getPosition(), 42.0f);
            } else if (world.areEnemies(attackerTeam, target->getTeamId())) {
                enqueueOrderForSelected(
                    world, selected,
                    model::UnitOrder { .type = model::OrderType::Attack,
                                       .targetEntityId = target->entityId() },
                    /*gatherersOnly=*/false);
                world::emitSound(world, world::SoundCue::AttackOrder,
                                 target->getPosition(), 56.0f);
            } else {
                queueMoveOrderForSelected(world, helpFriend(world, selected, *target, true), target->getPosition());
                world::emitSound(world, world::SoundCue::MoveOrder,
                                 target->getPosition(), 44.0f);
            }
            return;
        }

        if (auto resource = std::dynamic_pointer_cast<model::ResourceNode>(target)) {
            clearSelectedUnitOrderQueues(selected);
            m_economy.issueGather(world, selected, *resource);
            world::emitSound(world, world::SoundCue::ResourceGather,
                             resource->getPosition(), 46.0f);
            return;
        }

        // Right-click follows RTS convention: friendly target means move/approach,
        // opposing team target means attack.
        if (!world.areEnemies(attackerTeam, target->getTeamId())) {
            world::emitSound(world, world::SoundCue::MoveOrder,
                             target->getPosition(), 44.0f);
            const auto others = helpFriend(world, selected, *target, false);
            if (!others.empty()) m_movement.issueMove(world, others, target->getPosition());
            return;
        }

        clearSelectedUnitOrderQueues(selected);
        world::emitSound(world, world::SoundCue::AttackOrder,
                         target->getPosition(), 60.0f);
        SelectionSystem::SelectedList outOfReach;
        for (const auto& weak : selected) {
            if (auto attacker = weak.lock();
                attacker &&
                attacker.get() != target.get() &&
                attacker->getAction() != model::ActionType::Dead) {
                const auto* unit = dynamic_cast<const model::Unit*>(attacker.get());
                if (unit && !unit->canAttackTarget(target.get())) {
                    outOfReach.push_back(weak);
                } else {
                    attacker->attack(target.get());
                }
            }
        }
        // Swords do not reach a flyer. Those who carry them come along below it.
        if (!outOfReach.empty()) {
            m_movement.issueMove(world, outOfReach, target->getPosition());
        }
    }

    void UnitOrderSystem::attackMove(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const command::AttackMoveCommand& cmd) {
        clearSelectedUnitOrderQueues(selected);
        world::emitSound(world, world::SoundCue::AttackOrder, cmd.target(), 54.0f);
        m_movement.issueAttackMove(world, selected, cmd.target());
    }

    void UnitOrderSystem::patrol(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const command::PatrolCommand& cmd) {
        clearSelectedUnitOrderQueues(selected);
        world::emitSound(world, world::SoundCue::MoveOrder, cmd.to(), 42.0f);
        m_movement.issuePatrol(world, selected, cmd.to());
    }

    void UnitOrderSystem::gather(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const command::GatherCommand& cmd) {
        if (!cmd.hasWorldTarget()) {
            return;
        }

        auto target = queries::findCommandTargetAt(world, cmd.target(), selected);
        reachThroughMine(world, target);
        auto resource = std::dynamic_pointer_cast<model::ResourceNode>(target);
        if (!resource) {
            world::emitRefusal(world, world.localPlayerId(),
                               { .reason = world::RefusalReason::NothingToGather });
            return;
        }

        if (refusesWorkers(world, selected, *resource)) {
            return;
        }
        clearSelectedUnitOrderQueues(selected);
        m_economy.issueGather(world, selected, *resource);
        world::emitSound(world, world::SoundCue::ResourceGather,
                         resource->getPosition(), 46.0f);
    }

    SelectionSystem::SelectedList UnitOrderSystem::helpFriend(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected, model::IGameElement& target,
        const bool append) {
        SelectionSystem::SelectedList others;
        const auto* building = dynamic_cast<const model::Building*>(&target);
        for (const auto& weak : selected) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            if (!unit || unit.get() == &target) continue;
            const bool repairs = unit->canRepair() && unit->canHealTarget(&target);
            if (repairs && append) {
                unit->enqueueOrder({ .type = model::OrderType::Attack, .targetEntityId = target.entityId() });
                if (unit->getAction() == model::ActionType::Idle) issueNextQueuedOrder(world, *unit);
            } else if (repairs) {
                m_movement.cancelQueuedPaths({ weak });
                unit->clearOrderQueue();
                unit->attack(&target);
            } else if (append || !building || !ConversionSystem::restore(*unit, *building)) {
                others.push_back(weak);
            }
        }
        return others;
    }

    void UnitOrderSystem::repair(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const command::RepairCommand& cmd) {
        const auto target = queries::findCommandTargetAt(world, cmd.target(), selected);
        auto* unit = dynamic_cast<model::Unit*>(target.get());
        const auto repairs = [unit](const auto& weak) {
            const auto one = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            return one && one->canRepair() && one->canHealTarget(unit);
        };
        if (!unit || std::ranges::none_of(selected, repairs)) {
            const int team = world.localPlayerId();
            const auto builders = splitBuilders(selected).builders;
            if (const auto building = builders.empty() ? nullptr : queries::findBuildingToWorkOn(world, team, cmd.target())) {
                workOn(world, builders, *building, cmd.append());
                return;
            }
            const bool flies = unit && unit->isFlying() && unit->has(data::UnitTag::Machine) &&
                               !world.areEnemies(unit->getTeamId(), team) && unit->getHp() < unit->getMaxHp();
            world::emitRefusal(world, team,
                               { .reason = flies ? world::RefusalReason::NeedsDock : world::RefusalReason::NothingToRepair });
            return;
        }
        helpFriend(world, selected, *unit, cmd.append());
        world::emitSound(world, world::SoundCue::MoveOrder, unit->getPosition(), 44.0f);
    }

    void UnitOrderSystem::workOn(
        world::GameWorld& world, const SelectionSystem::SelectedList& builders,
        model::Building& building, const bool append) {
        if (append) {
            enqueueOrderForSelected(
                world, builders,
                model::UnitOrder { .type = model::OrderType::Build, .targetEntityId = building.entityId() },
                /*gatherersOnly=*/false);
        } else {
            bool sent = false;
            world::OrderRefusal refusal;
            for (const auto& weak : builders) {
                const auto worker = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                if (!worker || worker->getAction() == model::ActionType::Dead) {
                    continue;
                }
                if (const auto why = ConstructionSystem::orderWorkerTo(world, m_movement, *worker, building);
                    why.refused()) {
                    refusal = why;
                } else {
                    worker->clearOrderQueue();
                    sent = true;
                }
            }
            if (!sent) {
                if (refusal.refused()) {
                    world::emitRefusal(world, building.getTeamId(), refusal);
                }
                return;
            }
        }
        world::emitSound(world, world::SoundCue::ConstructionComplete, building.getPosition(), 38.0f);
    }

    void UnitOrderSystem::stop(world::GameWorld& world, const SelectionSystem::SelectedList& selected) {
        m_movement.cancelQueuedPaths(selected);
        for (const auto& weak : selected) {
            if (auto element = weak.lock(); element && element->getAction() != model::ActionType::Dead) {
                if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                    unit->clearOrderQueue();
                    ConversionSystem::cancel(world, *unit);
                    FusionSystem::cancel(world, *unit);
                }
                element->stop();
            }
        }
    }

    void UnitOrderSystem::hold(const SelectionSystem::SelectedList& selected) {
        m_movement.cancelQueuedPaths(selected);
        for (const auto& weak : selected) {
            if (auto element = weak.lock(); element && element->getAction() != model::ActionType::Dead) {
                if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                    unit->clearOrderQueue();
                }
                element->holdPosition();
            }
        }
    }

    bool UnitOrderSystem::rallySelectedBuildings(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const model::Vector2D& point) {
        auto clicked = queries::findCommandTargetAt(world, point, selected);
        reachThroughMine(world, clicked);
        const auto resource = std::dynamic_pointer_cast<model::ResourceNode>(clicked);
        bool rallied = false;
        bool gathers = false;
        bool unitsSelected = false;
        for (const auto& weak : selected) {
            const auto element = weak.lock();
            if (!element || element->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building) {
                unitsSelected |= std::dynamic_pointer_cast<model::Unit>(element) != nullptr;
                continue;
            }
            // Soldiers have nothing to do at a resource: theirs stays where the click was.
            if (resource && building->producesGatherers()) {
                building->setRally({ .point = resource->getPosition(), .gather = resource->type() });
                gathers = true;
            } else {
                building->setRally({ .point = point });
            }
            rallied = true;
        }
        if (rallied) {
            world::emitEffect(world, world::EffectType::ConstructionDust, point, 34.0f, 0.35f);
        }
        if (!rallied || unitsSelected) {
            return false;
        }
        world::emitSound(world, gathers ? world::SoundCue::ResourceGather : world::SoundCue::MoveOrder,
                         point, 48.0f);
        return true;
    }

    void UnitOrderSystem::clearSelectedUnitOrderQueues(const SelectionSystem::SelectedList& selected) {
        m_movement.cancelQueuedPaths(selected);
        for (const auto& weak : selected) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            if (unit && unit->getAction() != model::ActionType::Dead) {
                unit->clearOrderQueue();
            }
        }
    }

    void UnitOrderSystem::queueMoveOrderForSelected(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const model::Vector2D& target) {
        for (const auto& assignment : m_movement.formationTargets(world, selected, target)) {
            auto unit = assignment.unit;
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }

            unit->enqueueOrder(model::UnitOrder {
                .type = model::OrderType::Move,
                .targetPosition = assignment.target
            });

            // Shift-clicking while idle should still begin the first queued waypoint.
            if (isDone(*unit)) {
                issueNextQueuedOrder(world, *unit);
            }
        }
    }

    void UnitOrderSystem::enqueueOrderForSelected(
        world::GameWorld& world, const SelectionSystem::SelectedList& selected,
        const model::UnitOrder& order, const bool gatherersOnly) {
        for (const auto& weak : selected) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            if (gatherersOnly && !unit->canGather()) {
                continue;
            }
            unit->enqueueOrder(order);
            // Kick off the first queued step right away when the unit is idle.
            if (isDone(*unit)) {
                issueNextQueuedOrder(world, *unit);
            }
        }
    }

    bool UnitOrderSystem::isDone(const model::Unit& unit) const {
        return unit.getAction() == model::ActionType::Idle && !m_movement.isAboutToLeave(unit);
    }

    void UnitOrderSystem::issueNextQueuedOrder(world::GameWorld& world, model::Unit& unit) {
        // Pop orders until one can be started; dead/invalid targets are skipped so
        // the queue advances instead of stalling.
        while (auto order = unit.popNextOrder()) {
            switch (order->type) {
                case model::OrderType::Move:
                    m_movement.issueMove(world, unit, order->targetPosition, false);
                    return;
                case model::OrderType::AttackMove:
                    m_movement.issueAttackMove(world, unit, order->targetPosition);
                    return;
                case model::OrderType::Patrol:
                    m_movement.issuePatrol(world, unit, order->targetPosition);
                    return;
                case model::OrderType::Attack: {
                    auto target = world.resolve(order->targetEntityId);
                    if (target && target.get() != &unit &&
                        target->getAction() != model::ActionType::Dead) {
                        unit.attack(target.get());
                        return;
                    }
                    break;  // target gone: fall through to the next queued order
                }
                case model::OrderType::Gather: {
                    auto resource = std::dynamic_pointer_cast<model::ResourceNode>(
                        world.resolve(order->targetEntityId));
                    if (unit.canGather() && resource && m_economy.gatherAt(world, unit, *resource)) {
                        return;
                    }
                    break;
                }
                case model::OrderType::Build: {
                    const auto building = std::dynamic_pointer_cast<model::Building>(
                        world.resolve(order->targetEntityId));
                    if (!building || !building->needsWork()) {
                        break;  // destroyed, or others have done it
                    }
                    const auto refusal = ConstructionSystem::orderWorkerTo(world, m_movement, unit, *building);
                    if (!refusal.refused()) {
                        return;
                    }
                    world::emitRefusal(world, unit.getTeamId(), refusal);
                    break;
                }
                default:
                    break;
            }
        }
    }

    void UnitOrderSystem::handleQueuedOrders(world::GameWorld& world) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || !unit->hasQueuedOrders() || !isDone(*unit)) {
                continue;
            }

            issueNextQueuedOrder(world, *unit);
        }
    }
}
