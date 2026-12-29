#include "game/game/systems/RepairSystem.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using Units = std::vector<std::shared_ptr<model::Unit>>;

        // The machine it works on, close enough to touch; null without one.
        model::Unit* machineOf(const model::Unit& repairer) {
            auto* machine = dynamic_cast<model::Unit*>(repairer.attackTarget());
            const bool works = machine && repairer.canHealTarget(machine) && repairer.isInWeaponRange(*machine);
            return works ? machine : nullptr;
        }

        // Pays for HP that are given back. The rest of a coin is kept in mind until the next time.
        bool payFor(world::GameWorld& world, model::Unit& machine, const int payer, const float hp) {
            const auto& rule = data::DataRegistry::global().repairRule();
            const int before = machine.repairedHp();
            const int after = before + static_cast<int>(std::ceil(hp));
            const model::Cost cost { .gold = after / rule.hpPerGold - before / rule.hpPerGold,
                                     .mana = after / rule.hpPerMana - before / rule.hpPerMana };
            auto resources = world.playerResources(payer);
            if (!resources.canAfford(cost)) return false;
            resources.pay(cost);
            world.setPlayerResources(payer, resources);
            machine.setRepairedHp(after % (rule.hpPerGold * rule.hpPerMana));
            return true;
        }

        void giveHp(world::GameWorld& world, const Units& repairers) {
            const int most = data::DataRegistry::global().repairRule().maxHelpers;
            for (const auto& repairer : repairers) {
                auto* machine = repairer->takeRepairStroke() ? machineOf(*repairer) : nullptr;
                if (!machine) continue;
                // Those who came into the world first have the places around it.
                const auto ahead = std::ranges::count_if(repairers, [&](const auto& other) {
                    return other->entityId().index < repairer->entityId().index && machineOf(*other) == machine;
                });
                const float hp = std::min(repairer->repair().amount, machine->getMaxHp() - machine->getHp());
                if (ahead < most && payFor(world, *machine, repairer->getTeamId(), hp)) {
                    machine->setHp(machine->getHp() + hp);
                }
            }
        }

        // A worker of the lodge's player who is near to it and has its hands free; the nearest to the machine.
        std::shared_ptr<model::Unit> findHelper(const Units& repairers, const model::Building& lodge,
                                                const model::Unit& machine, const sim::Fixed radius) {
            std::shared_ptr<model::Unit> best;
            sim::Fixed bestDistance;
            for (const auto& worker : repairers) {
                const bool free = worker->isWaitingForOrders() ||
                    (worker->getAction() == model::ActionType::Gather && !worker->isReturningCargo());
                if (!worker->canGather() || !free || worker->getTeamId() != lodge.getTeamId() ||
                    !worker->canHealTarget(&machine) || worker->distanceToBody(lodge) > radius) {
                    continue;
                }
                const auto distance = worker->distanceToBody(machine);
                if (!best || distance < bestDistance) {
                    best = worker;
                    bestDistance = distance;
                }
            }
            return best;
        }

        void sendHelpers(const world::GameWorld& world, const Units& units, const Units& repairers) {
            for (const auto& element : world.getElements()) {
                const auto* lodge = dynamic_cast<const model::Building*>(element.get());
                if (!lodge || !lodge->isAutoRepairing() || !lodge->isComplete() ||
                    lodge->getAction() == model::ActionType::Dead) {
                    continue;
                }
                const auto radius = sim::Fixed::fromFloat(
                    data::DataRegistry::global().buildingOrDefault(lodge->typeId()).autoRepairRadius);
                for (const auto& machine : units) {
                    // One after the other: the next one follows a second later if there is still something to do.
                    if (machine->getTeamId() != lodge->getTeamId() || machine->distanceToBody(*lodge) > radius ||
                        machine->isTraveling() ||
                        queries::otherRepairers(world, *machine, *machine) >=
                            data::DataRegistry::global().repairRule().maxHelpers) {
                        continue;
                    }
                    const auto worker = findHelper(repairers, *lodge, *machine, radius);
                    if (!worker) continue;
                    const auto resource = worker->getAction() == model::ActionType::Gather ? worker->targetResourceId()
                                                                                          : ecs::InvalidEntityId;
                    worker->attack(machine.get());
                    if (ecs::isValid(resource)) {
                        worker->enqueueOrder({ .type = model::OrderType::Gather, .targetEntityId = resource });
                    }
                }
            }
        }
    }

    void RepairSystem::update(world::GameWorld& world) {
        Units units;
        Units repairers;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getAction() == model::ActionType::Dead) continue;
            if (unit->canRepair()) repairers.push_back(unit);
            units.push_back(std::move(unit));
        }
        if (repairers.empty()) return;
        // In the order of their ids, which is the same after loading a game.
        const auto byId = [](const auto& unit) { return unit->entityId().index; };
        std::ranges::sort(units, {}, byId);
        std::ranges::sort(repairers, {}, byId);
        giveHp(world, repairers);
        if (world.currentTick() % sim::kLogicTickHz == 0) sendHelpers(world, units, repairers);
    }
}
