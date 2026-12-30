#include "game/game/systems/ResearchSystem.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/GameplayQueries.hpp"

namespace rts::core::manager {
    namespace {
        using Reason = world::RefusalReason;

        // The data holds floats, but what the rules read is added up in Fixed (docs/03 chapter 4.6).
        void add(float& value, const float by) {
            if (by != 0.0f) value = (sim::Fixed::fromFloat(value) + sim::Fixed::fromFloat(by)).toFloat();
        }

        void changeBy(data::AbilityData& ability, const data::AbilityChange& by) {
            ability.mpCost += by.mpCost;
            add(ability.reach, by.reach);
            add(ability.radius, by.radius);
            add(ability.seconds, by.seconds);
            add(ability.windupSeconds, by.windupSeconds);
            add(ability.effect.shield, by.shield);
            add(ability.idleSeconds, by.idleSeconds);
        }

        // The line that a finished step belongs to. Null when it is gone from the data.
        const data::ResearchLine* lineOf(const type::TypeId step) {
            const auto& registry = data::DataRegistry::global();
            const auto* known = registry.researchStep(step);
            return known ? registry.researchLine(known->line) : nullptr;
        }

        void renewAbilities(world::Research& research) {
            const auto& registry = data::DataRegistry::global();
            research.abilities.clear();
            for (const auto id : registry.abilityIds()) {
                auto ability = *registry.ability(id);
                bool isOther = false;
                for (const auto step : research.done) {
                    const auto* line = lineOf(step);
                    if (!line || (line->mp == 0 && line->ability != id)) continue;
                    ability.mpMost += line->mp;
                    if (line->ability == id) changeBy(ability, line->change);
                    isOther = true;
                }
                // A new one each time: a unit may still hold the old one.
                if (isOther) research.abilities[id.index()] = std::make_shared<const data::AbilityData>(std::move(ability));
            }
        }

        model::Unit::Improvements improvementsOf(const world::Research& research, const model::Unit& unit) {
            const auto& kind = data::DataRegistry::global().unitOrDefault(unit.typeId());
            model::Unit::Improvements result;
            // Neither workers nor those who were only raised for a while.
            const bool isDefended = !kind.canGather && !unit.has(data::UnitTag::Summoned);
            for (const auto step : research.done) {
                const auto* line = lineOf(step);
                if (!line) continue;
                if (line->attackLine != data::AttackLine::None && line->attackLine == kind.attackLine) {
                    result.damagePercent += line->damagePercent;
                }
                if (isDefended && line->defends == kind.domain) result.takenPercent += line->takenPercent;
                if (std::ranges::contains(line->units, kind.typeId)) result.speedPercent += line->speedPercent;
            }
            if (const auto known = research.abilities.find(kind.ability.index());
                kind.ability.valid() && known != research.abilities.end()) {
                result.ability = known->second;
            }
            return result;
        }

        void improveUnits(world::GameWorld& world) {
            // The same for all of a kind. To look up only.
            std::map<std::pair<int, std::uint32_t>, model::Unit::Improvements> known;
            for (const auto& element : world.getElements()) {
                auto* unit = dynamic_cast<model::Unit*>(element.get());
                if (!unit || unit->getAction() == model::ActionType::Dead) continue;
                const auto& research = std::as_const(world).research(unit->getTeamId());
                if (research.done.empty()) continue;
                const auto [kind, isNew] = known.try_emplace({ unit->getTeamId(), unit->typeId().index() });
                if (isNew) kind->second = improvementsOf(research, *unit);
                unit->improve(kind->second);
            }
        }

        // One of the units that the line is for has to have its way open: the building that trains it, and
        // what that unit asks for.
        world::OrderRefusal pathRefusal(const world::GameWorld& world, const int playerId, const data::ResearchLine& line) {
            const auto& registry = data::DataRegistry::global();
            const auto tech = queries::buildTechState(world, playerId);
            world::OrderRefusal problem;
            for (const auto kind : line.neededUnits) {
                data::AnyBuilding makers;
                for (const auto id : queries::raceOf(world, playerId).buildings) {
                    if (std::ranges::contains(registry.buildingOrDefault(id).produces, kind)) makers.push_back(id);
                }
                if (makers.empty()) continue;  // one of another race
                const auto open = tech::TechTreeValidator::canProduce(tech, kind);
                const bool hasMaker = std::ranges::any_of(makers, [&tech](const auto id) { return tech.hasBuilding(id); });
                if (open.ok && hasMaker) return {};
                if (!problem.refused()) {
                    problem = { .reason = Reason::MissingBuilding, .missingBuilding = hasMaker ? open.missingBuilding : makers.front() };
                }
            }
            return problem;
        }
    }

    const data::ResearchStep* ResearchSystem::nextStep(const world::GameWorld& world, const int playerId,
                                                       const type::TypeId line) {
        const auto& registry = data::DataRegistry::global();
        const auto* known = registry.researchLine(line);
        if (!known) return nullptr;
        const auto& research = world.research(playerId);
        const auto next = std::ranges::find_if(known->steps, [&research](const auto step) { return !research.has(step); });
        return next == known->steps.end() ? nullptr : registry.researchStep(*next);
    }

    bool ResearchSystem::isUnderWay(const world::GameWorld& world, const int playerId, const type::TypeId line) {
        const auto& registry = data::DataRegistry::global();
        for (const auto& element : world.getElements()) {
            const auto* building = dynamic_cast<const model::Building*>(element.get());
            if (!building || building->getTeamId() != playerId || building->getAction() == model::ActionType::Dead) continue;
            for (int i = 0; i < building->trainQueueSize(); ++i) {
                const auto* step = registry.researchStep(building->trainQueueAt(i));
                if (step && step->line == line) return true;
            }
        }
        return false;
    }

    world::OrderRefusal ResearchSystem::refusal(const world::GameWorld& world, const model::Building& building,
                                                const type::TypeId line) {
        const auto& registry = data::DataRegistry::global();
        const int team = building.getTeamId();
        if (!building.isComplete()) return { .reason = Reason::UnderConstruction };
        const auto* known = registry.researchLine(line);
        if (!known || !std::ranges::contains(registry.buildingOrDefault(building.typeId()).research, line)) {
            return { .reason = Reason::NotTrainedHere };
        }
        const auto* step = nextStep(world, team, line);
        if (!step) return { .reason = Reason::ResearchDone };
        if (isUnderWay(world, team, line)) return { .reason = Reason::ResearchUnderWay };
        if (const auto path = pathRefusal(world, team, *known); path.refused()) return path;
        if (queries::ordersAt(world, building) >= model::Building::kMaxTrainQueue) return { .reason = Reason::QueueFull };
        return queries::costRefusal(world.playerResources(team), step->cost);
    }

    void ResearchSystem::start(world::GameWorld& world, model::Building& building, const type::TypeId line) {
        const auto* step = nextStep(world, building.getTeamId(), line);
        if (!step || !building.trainUnit(step->typeId)) return;
        auto resources = world.playerResources(building.getTeamId());
        resources.pay(step->cost);
        world.setPlayerResources(building.getTeamId(), resources);
    }

    model::Cost ResearchSystem::refund(const data::ResearchStep& step) {
        return { step.cost.gold * 3 / 4, step.cost.mana * 3 / 4, 0 };
    }

    void ResearchSystem::finish(world::GameWorld& world, const model::Vector2D& at, const int playerId,
                                const type::TypeId step) {
        auto& research = world.research(playerId);
        research.add(step);
        renewAbilities(research);
        world::emitSound(world, world::SoundCue::ProductionComplete, at, playerId == world.localPlayerId() ? 62.0f : 34.0f);
    }

    void ResearchSystem::update(world::GameWorld& world) {
        const auto& registry = data::DataRegistry::global();
        for (const auto& element : world.getElements()) {
            auto* building = dynamic_cast<model::Building*>(element.get());
            if (!building || building->getAction() != model::ActionType::Dead) continue;
            // They leave the queue, so nobody is paid twice.
            for (const auto id : building->takeResearch()) {
                auto resources = world.playerResources(building->getTeamId());
                resources.refund(refund(*registry.researchStep(id)));
                world.setPlayerResources(building->getTeamId(), resources);
            }
        }
        improveUnits(world);
    }

    void ResearchSystem::restore(world::GameWorld& world) {
        for (const auto& slot : world.players()) {
            if (!std::as_const(world).research(slot.id).done.empty()) renewAbilities(world.research(slot.id));
        }
        improveUnits(world);
    }
}
