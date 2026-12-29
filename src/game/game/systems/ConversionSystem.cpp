#include "game/game/systems/ConversionSystem.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"

namespace rts::core::manager {
    namespace {
        // In the order of their ids, which is the same after loading a game.
        std::vector<std::shared_ptr<model::Unit>> convertingUnits(const world::GameWorld& world) {
            std::vector<std::shared_ptr<model::Unit>> units;
            for (const auto& element : world.getElements()) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (unit && unit->isConverting() && unit->getAction() != model::ActionType::Dead) {
                    units.push_back(std::move(unit));
                }
            }
            std::ranges::sort(units, {}, [](const auto& unit) { return unit->entityId().index; });
            return units;
        }

        // Null once it is gone.
        std::shared_ptr<model::Building> buildingOf(const world::GameWorld& world, const model::Unit& unit) {
            auto building = std::dynamic_pointer_cast<model::Building>(world.resolve(unit.conversion()->building));
            return building && building->getAction() != model::ActionType::Dead ? building : nullptr;
        }

        void refund(world::GameWorld& world, const int team, const type::TypeId target) {
            const auto& registry = data::DataRegistry::global();
            auto resources = world.playerResources(team);
            const auto* attunes = registry.attunementTo(target);
            resources.refund(attunes ? attunes->cost() : registry.conversionCost(registry.unitOrDefault(target)));
            world.setPlayerResources(team, resources);
        }

        // One tick of getting its HP back. It leaves its place when it is well or the gold is gone.
        void restoreSome(world::GameWorld& world, model::Unit& unit, const model::Building& building, const float dt) {
            const auto& restores = data::DataRegistry::global().buildingOrDefault(building.typeId()).restores;
            const float missing = unit.getMaxHp() - unit.getHp();
            if (missing <= 0.0f) {
                unit.endConversion();
                return;
            }
            if (unit.advanceTraining(dt) < 1.0f) return;
            unit.startTrainingAgain();
            const float given = std::min(missing, restores.perSecond);
            const model::Cost cost { .gold = static_cast<int>(std::ceil(given / static_cast<float>(restores.hpPerGold))) };
            auto resources = world.playerResources(unit.getTeamId());
            if (!resources.canAfford(cost)) {
                world::emitRefusal(world, unit.getTeamId(), { .reason = world::RefusalReason::NotEnoughResources,
                                                              .missingGold = cost.gold - resources.gold });
                unit.endConversion();
                return;
            }
            resources.pay(cost);
            world.setPlayerResources(unit.getTeamId(), resources);
            unit.setHp(unit.getHp() + given);
        }

        void finish(world::GameWorld& world, MovementSystem& movement, model::Unit& unit,
                    const model::Building& building) {
            const auto& registry = data::DataRegistry::global();
            // Changing its element is no way to get MP.
            const bool changedElement = registry.attunementTo(unit.conversion()->target) != nullptr;
            unit.becomeKind(registry.unitOrDefault(unit.conversion()->target));
            if (changedElement) unit.setMp(0);
            const auto at = unit.getPosition();
            world::emitSound(world, world::SoundCue::ProductionComplete, at,
                             unit.getTeamId() == world.localPlayerId() ? 62.0f : 34.0f);
            world::emitEffect(world, world::EffectType::ConstructionDust, at, 42.0f, 0.45f);
            if (const auto& rally = building.rally()) {
                movement.issueRally(world, unit, rally->point,
                                    ProductionSystem::isEnemyNear(world, rally->point, unit.getTeamId()));
            }
        }
    }

    void ConversionSystem::refresh(const world::GameWorld& world) {
        for (const auto& element : world.getElements()) {
            if (const auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                building->setTrainees(0);
            }
        }
        for (const auto& unit : convertingUnits(world)) {
            if (const auto building = unit->conversion()->training ? buildingOf(world, *unit) : nullptr) {
                building->setTrainees(building->trainees() + 1);
            }
        }
    }

    void ConversionSystem::update(world::GameWorld& world, MovementSystem& movement, const float dt) {
        const auto units = convertingUnits(world);
        for (const auto& unit : units) {
            const auto building = buildingOf(world, *unit);
            if (!building || unit->hasLostWay()) {
                cancel(world, *unit);
            } else if (unit->isAtConversion() && !unit->conversion()->training && building->hasFreeSlot()) {
                unit->startTraining();
                building->setTrainees(building->trainees() + 1);
            }
        }
        // Only now: the place of one that is done goes to the queue of the building first, since
        // that acts before the next look at those who wait. So neither keeps the other out.
        for (const auto& unit : units) {
            if (!unit->isConverting() || !unit->conversion()->training) continue;
            if (unit->isRestoring()) {
                restoreSome(world, *unit, *buildingOf(world, *unit), dt);
                continue;
            }
            if (unit->advanceTraining(dt) >= queries::conversionSeconds(unit->conversion()->target)) {
                finish(world, movement, *unit, *buildingOf(world, *unit));
            }
        }
    }

    bool ConversionSystem::sendOn(world::GameWorld& world, model::Unit& unit, const type::TypeId target) {
        const auto& registry = data::DataRegistry::global();
        std::shared_ptr<model::Building> best;
        std::pair<bool, float> bestRank;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != unit.getTeamId() || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto& data = registry.buildingOrDefault(building->typeId());
            if (!std::ranges::contains(data.produces, target)) continue;
            const int busyWith = building->trainQueueSize() +
                                 static_cast<int>(queries::conversionsAt(world, *building).size());
            const std::pair rank { busyWith >= data.trainSlots,
                                   queries::distanceSq(building->getPosition(), unit.getPosition()) };
            if (!best || rank < bestRank) {
                bestRank = rank;
                best = std::move(building);
            }
        }
        if (!best) {
            refund(world, unit.getTeamId(), target);
            return false;
        }
        unit.beginConversion(target, *best);
        return true;
    }

    bool ConversionSystem::restore(model::Unit& unit, const model::Building& building) {
        const auto& kinds = data::DataRegistry::global().buildingOrDefault(building.typeId()).restores.kinds;
        if (!std::ranges::contains(kinds, unit.typeId()) || !building.isComplete() || unit.isConverting() ||
            unit.getTeamId() != building.getTeamId() || unit.getHp() >= unit.getMaxHp() ||
            unit.getAction() == model::ActionType::Dead) {
            return false;
        }
        unit.beginConversion(unit.typeId(), building);
        return true;
    }

    void ConversionSystem::cancel(world::GameWorld& world, model::Unit& unit) {
        if (!unit.isConverting()) return;
        if (!unit.isRestoring()) refund(world, unit.getTeamId(), unit.conversion()->target);
        unit.endConversion();
    }

    bool ConversionSystem::cancelLast(world::GameWorld& world, const model::Building& building) {
        const auto units = queries::conversionsAt(world, building);
        if (units.empty()) return false;
        // The one that would be done last: those that still wait, then the least trained.
        const auto last = std::ranges::min_element(units, {}, [](const auto& unit) {
            return std::pair { unit->conversion()->progress, -static_cast<std::int64_t>(unit->entityId().index) };
        });
        cancel(world, **last);
        return true;
    }
}
