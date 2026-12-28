#include "game/game/systems/SkillSystem.hpp"

#include <memory>
#include <vector>

#include "core/model/Flight.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using Units = std::vector<std::shared_ptr<model::Unit>>;

        sim::Fixed between(const model::Unit& a, const model::Unit& b) {
            return (walk::toFixed(a.getPosition()) - walk::toFixed(b.getPosition())).length();
        }

        // The one it goes for comes first, then the nearest that no light of its player is on.
        void lightUp(world::GameWorld& world, const Units& units, model::Unit& fairy) {
            const auto& light = fairy.light();
            const auto reach = sim::Fixed::fromFloat(light.radius);
            const int team = fairy.getTeamId();
            model::Unit* best = nullptr;
            sim::Fixed bestDistance {};
            for (const auto& unit : units) {
                const auto distance = between(fairy, *unit);
                if (!world.areEnemies(team, unit->getTeamId()) || unit->isLitBy(team) || distance > reach) continue;
                const bool chosen = unit.get() == fairy.attackTarget();
                if (!best || chosen || distance < bestDistance) {
                    best = unit.get();
                    bestDistance = distance;
                }
                if (chosen) break;
            }
            if (!best) return;
            best->beLit(team, light.seconds);
            fairy.restSkill(light.everySeconds);
            world::emitEffect(world, world::EffectType::Heal, model::shownPosition(*best), 60.0f, 0.6f, 0xFFFFE680u);
        }

        void burst(world::GameWorld& world, const Units& units, model::Unit& spirit) {
            const auto* target = dynamic_cast<const model::Unit*>(spirit.attackTarget());
            if (!target || !spirit.canAttackTarget(target) || !spirit.isInWeaponRange(*target)) return;
            const auto& data = spirit.burst();
            const auto reach = sim::Fixed::fromFloat(data.radius);
            bool struck = false;
            for (const auto& unit : units) {
                if (!spirit.canAttackTarget(unit.get()) || between(*target, *unit) > reach) continue;
                if (data.slowShare > 0.0f) {
                    unit->beSlowed(data.slowShare, data.seconds);
                    struck = true;
                }
                if (data.rangeCut > 0.0f && unit->canBeCutShort()) {
                    unit->beCutShort(data.rangeCut, data.seconds);
                    struck = true;
                }
            }
            if (!struck) return;  // kept for someone who suffers from it
            spirit.restSkill(data.everySeconds);
            world::emitEffect(world, world::EffectType::ConstructionDust, target->getPosition(), data.radius, 1.2f);
        }
    }

    void SkillSystem::update(world::GameWorld& world) {
        Units units;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->getAction() != model::ActionType::Dead) units.push_back(std::move(unit));
        }
        for (const auto& unit : units) {
            if (!unit->isSkillReady() || unit->isStunned() || unit->isReshaping()) continue;
            if (unit->light().any()) lightUp(world, units, *unit);
            if (unit->burst().any()) burst(world, units, *unit);
        }
    }
}
