// GameUIManager: the buttons for research, and what the queue of a building shows.
#include "game/game/GameUIManager.hpp"

#include <algorithm>
#include <string>
#include <utility>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/ResearchSystem.hpp"

namespace rts::core::manager {
    namespace {
        std::string trainIconKey(const core::type::TypeId unit) {
            return "command.train." + std::string { unit.str() };
        }

        std::string researchIconKey(const core::type::TypeId line) {
            return "command.research." + std::string { line.str() };
        }
    }

    void GameUIManager::showTrainQueue(core::render::UpdateHudSelection& selection,
                                       const std::vector<std::shared_ptr<core::model::Building>>& producers) const {
        const auto& registry = core::data::DataRegistry::global();
        for (int place = 0; place < core::model::Building::kMaxTrainQueue; ++place) {
            for (const auto& producer : producers) {
                if (place >= producer->trainQueueSize()) continue;
                const auto type = producer->trainQueueAt(place);
                const auto* step = registry.researchStep(type);
                if (selection.trainQueue.empty()) selection.researching = step != nullptr;
                selection.trainQueue.push_back({ step ? researchName(*step) : unitName(type),
                                                 step ? researchIconKey(step->line) : trainIconKey(type),
                                                 place == 0 ? producer->trainProgress() : 0.0f });
            }
        }
        selection.trainQueueCapacity = core::model::Building::kMaxTrainQueue *
            static_cast<int>(std::ranges::count_if(producers, &core::model::Building::isComplete));
        // Those that are becoming another kind there, the ones nearest to it first.
        for (const auto& producer : producers) {
            for (const auto& trainee : queries::conversionsAt(m_world, *producer)) {
                const auto& conversion = *trainee->conversion();
                const float progress = trainee->isRestoring()
                    ? trainee->getHp() / trainee->getMaxHp()
                    : conversion.progress / std::max(queries::conversionSeconds(conversion.target), 0.1f);
                selection.trainQueue.push_back(
                    { unitName(conversion.target), trainIconKey(conversion.target), progress });
            }
        }
        selection.trainQueueCount = static_cast<int>(selection.trainQueue.size());
        selection.trainProgress01 = selection.trainQueue.empty() ? 0.0f : selection.trainQueue.front().progress01;
    }

    void GameUIManager::showResearch(core::render::UpdateHudSelection& selection,
                                     const core::model::Building& building) const {
        const auto& registry = core::data::DataRegistry::global();
        for (const auto id : registry.buildingOrDefault(building.typeId()).research) {
            const auto& line = *registry.researchLine(id);
            const auto refusal = ResearchSystem::refusal(m_world, building, id);
            // With nothing left to do it keeps showing the last step.
            const auto* next = ResearchSystem::nextStep(m_world, building.getTeamId(), id);
            const auto& step = next ? *next : *registry.researchStep(line.steps.back());
            selection.researchOptions.push_back({ id, false, researchName(step), refusal.refused(), researchIconKey(id),
                                                  researchTooltip(m_world, building.getTeamId(), step, refusal) });
        }
    }
}
