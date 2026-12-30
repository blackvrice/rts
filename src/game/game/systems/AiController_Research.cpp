// AiController: what it researches.
#include "game/game/systems/AiController.hpp"

#include <algorithm>
#include <map>
#include <memory>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/ResearchSystem.hpp"

namespace rts::core::manager {
    namespace {
        // What stays for the next soldiers when it pays for research, besides those it saves up for.
        constexpr int kKeptGold = 60;
        // Research pays off with the army that has it: a step is worth its price once this many times the
        // price, in percent of that army's value, comes out of it.
        constexpr int kWorthPercent = 25;
        // How an ability that got better, or more MP, compares with a percent of damage.
        constexpr int kAbilityWorth = 6;
        constexpr int kMpWorth = 3;

        // The value of the player's soldiers that the line helps, times the percent it gives them.
        int worthOf(const data::ResearchLine& line, const std::map<type::TypeId, int>& army) {
            const auto& registry = data::DataRegistry::global();
            int worth = 0;
            for (const auto& [id, value] : army) {
                const auto& kind = registry.unitOrDefault(id);
                int percent = 0;
                if (line.attackLine != data::AttackLine::None && line.attackLine == kind.attackLine) percent += line.damagePercent;
                if (line.defends == kind.domain) percent += line.takenPercent;
                if (std::ranges::contains(line.units, id)) percent += line.speedPercent;
                if (kind.ability.valid() && line.ability == kind.ability) percent += kAbilityWorth;
                if (kind.ability.valid() && line.mp != 0) percent += kMpWorth;
                worth += value * percent;
            }
            return worth;
        }
    }

    void AiController::research(world::GameWorld& world, const model::Cost& reserved) const {
        const auto& registry = data::DataRegistry::global();
        std::map<type::TypeId, int> army;  // the value of each kind; summed up only, so its order is no matter
        for (const auto& element : world.getElements()) {
            const auto* unit = dynamic_cast<const model::Unit*>(element.get());
            if (!unit || unit->getTeamId() != m_playerId || !unit->countsAsArmy() ||
                unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto cost = registry.fullCost(registry.unitOrDefault(unit->typeId()));
            army[unit->typeId()] += (cost.gold + cost.mana) / registry.unitOrDefault(unit->typeId()).unitsPerOrder;
        }
        // Soldiers come first. A place that stands empty waits for the money, so the dearest that it could
        // train is not spent; or the ones at the end of the tree would never come.
        model::Cost saved {};
        const auto tech = queries::buildTechState(world, m_playerId);
        for (const auto& element : world.getElements()) {
            const auto* building = dynamic_cast<const model::Building*>(element.get());
            if (!building || building->getTeamId() != m_playerId || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead || queries::ordersAt(world, *building) > 0) {
                continue;
            }
            for (const auto id : registry.buildingOrDefault(building->typeId()).produces) {
                if (!registry.unitOrDefault(id).countsAsArmy || !tech::TechTreeValidator::canProduce(tech, id).ok) continue;
                const auto cost = registry.fullCost(registry.unitOrDefault(id));
                saved.gold = std::max(saved.gold, cost.gold);
                saved.mana = std::max(saved.mana, cost.mana);
            }
        }
        for (const auto& element : world.getElements()) {
            auto* building = dynamic_cast<model::Building*>(element.get());
            // A step at a time. Where it trains soldiers, that comes first.
            if (!building || building->getTeamId() != m_playerId || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead || queries::ordersAt(world, *building) > 0) {
                continue;
            }
            type::TypeId best {};
            int bestWorth = 0;
            for (const auto id : registry.buildingOrDefault(building->typeId()).research) {
                const auto* step = ResearchSystem::nextStep(world, m_playerId, id);
                if (!step || ResearchSystem::refusal(world, *building, id).refused()) continue;
                const auto resources = world.playerResources(m_playerId);
                if (resources.gold - step->cost.gold < reserved.gold + saved.gold + kKeptGold ||
                    resources.mana - step->cost.mana < reserved.mana + saved.mana) {
                    continue;
                }
                // For what it costs, or the dear last steps would always come first.
                const int worth = worthOf(*registry.researchLine(id), army) / std::max(1, step->cost.gold + step->cost.mana);
                if (worth >= kWorthPercent && worth > bestWorth) {
                    bestWorth = worth;
                    best = id;
                }
            }
            if (best.valid()) ResearchSystem::start(world, *building, best);
        }
    }
}
