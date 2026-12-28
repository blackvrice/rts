#include "game/game/systems/AuraSystem.hpp"

#include <algorithm>
#include <memory>
#include <vector>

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
            for (const auto& bearer : bearers) {
                const auto distance =
                    (walk::toFixed(unit->getPosition()) - walk::toFixed(bearer->getPosition())).length();
                if (unit->isFriend(*bearer) && distance <= sim::Fixed::fromFloat(bearer->aura().radius)) {
                    bonus = std::max(bonus, bearer->aura().attackBonus);
                }
            }
            unit->setAttackBonus(bonus);
        }

        const auto standsFirm = [](const model::Unit& unit) {
            return unit.shieldWall().any() && unit.hasStoodFor(unit.shieldWall().stillSeconds);
        };
        for (const auto& unit : units) {
            const bool inWall = standsFirm(*unit) && std::ranges::any_of(units, [&](const auto& next) {
                return next != unit && standsFirm(*next) && unit->isFriend(*next) &&
                       (walk::toFixed(unit->getPosition()) - walk::toFixed(next->getPosition())).length() <=
                           sim::Fixed::fromFloat(unit->shieldWall().radius);
            });
            unit->setInShieldWall(inWall);
        }
    }
}
