#include "game/game/systems/AuraSystem.hpp"

#include <algorithm>
#include <memory>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    void AuraSystem::update(const world::GameWorld& world) const {
        std::vector<std::shared_ptr<model::Unit>> units;
        std::vector<std::shared_ptr<model::Unit>> bearers;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            if (unit->aura().any()) {
                bearers.push_back(unit);
            }
            units.push_back(std::move(unit));
        }

        for (const auto& unit : units) {
            // The strongest one counts: a second bearer next to the first adds nothing.
            float bonus = 0.0f;
            float pierceCut = 0.0f;
            for (const auto& bearer : bearers) {
                const auto distance =
                    (walk::toFixed(unit->getPosition()) - walk::toFixed(bearer->getPosition())).length();
                if (unit->isFriend(*bearer) && bearer->hasStoodFor(bearer->aura().stillSeconds) && distance <= sim::Fixed::fromFloat(bearer->aura().radius)) {
                    bonus = std::max(bonus, bearer->aura().attackBonus);
                    pierceCut = std::max(pierceCut, bearer->aura().pierceCut);
                }
            }
            unit->setAttackBonus(bonus);
            unit->setPierceCut(pierceCut);
        }

        struct RestingPlace { model::Vector2D at; int team; const data::RestData* rest; };
        std::vector<RestingPlace> places;
        for (const auto& element : world.getElements()) {
            const auto* building = dynamic_cast<const model::Building*>(element.get());
            if (!building || !building->isComplete() || building->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto& rest = data::DataRegistry::global().buildingOrDefault(building->typeId()).rest;
            if (rest.any()) places.push_back({ building->getPosition(), building->getTeamId(), &rest });
        }
        for (const auto& unit : units) {
            // Two places next to each other give no more than one.
            data::RecoveryData best {};
            const bool fights = unit->getAction() == model::ActionType::Attack;
            for (const auto& [at, team, rest] : places) {
                if (!fights && team == unit->getTeamId() && unit->huntsAs().valid() && rest->huntsAs == unit->huntsAs() &&
                    (walk::toFixed(unit->getPosition()) - walk::toFixed(at)).length() <=
                        sim::Fixed::fromFloat(rest->radius) &&
                    rest->recovery.amount > best.amount) {
                    best = rest->recovery;
                }
            }
            unit->setRest(best);
        }

        for (const auto& unit : units) {
            unit->setNearRemains(unit->scent().any() && std::ranges::any_of(world.remains(), [&](const auto& one) {
                return (walk::toFixed(unit->getPosition()) - walk::toFixed(one.position)).length() <=
                       sim::Fixed::fromFloat(unit->scent().radius);
            }));
        }

        for (const auto& unit : units) {
            const auto& near = unit->nearGate();
            const bool atGate = near.any() && std::ranges::any_of(world.getElements(), [&](const auto& element) {
                const auto* gate = dynamic_cast<const model::Building*>(element.get());
                return gate && gate->isComplete() && gate->getAction() != model::ActionType::Dead &&
                       world.areAllies(gate->getTeamId(), unit->getTeamId()) &&
                       data::DataRegistry::global().buildingOrDefault(gate->typeId()).descent.any() &&
                       (walk::toFixed(unit->getPosition()) - walk::toFixed(gate->getPosition())).length() <=
                           sim::Fixed::fromFloat(near.radius);
            });
            unit->setGateArmor(atGate ? near.armor : 0.0f);
        }

        // Flying machines can be repaired only beside a dock.
        std::vector<std::shared_ptr<model::Building>> docks;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building && building->isComplete() && building->getAction() != model::ActionType::Dead &&
                data::DataRegistry::global().buildingOrDefault(building->typeId()).dockRadius > 0.0f) {
                docks.push_back(std::move(building));
            }
        }
        for (const auto& unit : units) {
            unit->setAtDock(unit->isFlying() && std::ranges::any_of(docks, [&](const auto& dock) {
                return world.areAllies(dock->getTeamId(), unit->getTeamId()) &&
                       unit->distanceToBody(*dock) <= sim::Fixed::fromFloat(
                           data::DataRegistry::global().buildingOrDefault(dock->typeId()).dockRadius);
            }));
        }

        const auto standsFirm = [](const model::Unit& unit) {
            return unit.shieldWall().any() && unit.hasStoodFor(unit.shieldWall().stillSeconds);
        };
        for (const auto& unit : units) {
            const bool alone = unit->shieldWall().radius <= 0.0f;
            const bool inWall = standsFirm(*unit) && (alone || std::ranges::any_of(units, [&](const auto& next) {
                return next != unit && standsFirm(*next) && unit->isFriend(*next) &&
                       (walk::toFixed(unit->getPosition()) - walk::toFixed(next->getPosition())).length() <=
                           sim::Fixed::fromFloat(unit->shieldWall().radius);
            }));
            unit->setInShieldWall(inWall);
        }
    }
}
