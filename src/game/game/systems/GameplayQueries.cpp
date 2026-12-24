#include "game/game/systems/GameplayQueries.hpp"

#include <limits>

#include "core/data/BuildingStaticData.hpp"
#include "core/model/Building.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/WalkGeometry.hpp"
#include "game/game/systems/WorkRoutePlanner.hpp"

namespace rts::core::manager::queries {
    bool selectionContains(
        const SelectionSystem::SelectedList& selected,
        const model::IGameElement* candidate) {
        for (const auto& weak : selected) {
            if (auto element = weak.lock(); element.get() == candidate) {
                return true;
            }
        }
        return false;
    }

    std::shared_ptr<model::IGameElement> findCommandTargetAt(
        const world::GameWorld& world,
        const model::Vector2D& target,
        const SelectionSystem::SelectedList& selected) {
        std::shared_ptr<model::IGameElement> bestTarget;
        float bestDistanceSq = std::numeric_limits<float>::max();

        for (auto candidate : world::queryRadius(world, target, kCommandPickRadius)) {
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
            if (candidateDistanceSq <= kCommandPickRadiusSq &&
                candidateDistanceSq < bestDistanceSq) {
                bestDistanceSq = candidateDistanceSq;
                bestTarget = std::move(candidate);
            }
        }

        return bestTarget;
    }

    std::vector<std::shared_ptr<model::Building>> dropOffsOf(
        const world::GameWorld& world, const int teamId) {
        std::vector<std::shared_ptr<model::Building>> dropOffs;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->isDropOff() &&
                building->getAction() != model::ActionType::Dead &&
                building->getTeamId() == teamId) {
                dropOffs.push_back(std::move(building));
            }
        }
        return dropOffs;
    }

    model::WorkArea dropOffArea(const model::Building& building) {
        return { walk::toFixed(building.getPosition()), building.bodyHalfExtents(),
                 sim::Fixed::fromFloat(model::kDropOffReach) };
    }

    std::shared_ptr<model::Building> findClosestDropOffFor(
        const world::GameWorld& world, const model::Unit& worker) {
        std::shared_ptr<model::Building> bestDropOff;
        float bestDistanceSq = std::numeric_limits<float>::max();

        for (auto& building : dropOffsOf(world, worker.getTeamId())) {
            const float candidateDistanceSq = distanceSq(
                building->getPosition(),
                worker.getPosition()
            );
            if (candidateDistanceSq < bestDistanceSq &&
                WorkRoutePlanner::canReach(world, worker.getPosition(), dropOffArea(*building))) {
                bestDistanceSq = candidateDistanceSq;
                bestDropOff = std::move(building);
            }
        }

        return bestDropOff;
    }

    std::shared_ptr<model::ResourceNode> findClosestAvailableResource(
        const world::GameWorld& world,
        const model::ResourceNode::ResourceType type,
        const model::Unit& requester) {
        std::vector<std::shared_ptr<model::ResourceNode>> nodes;
        std::vector<model::WorkArea> areas;
        std::size_t closest = 0;
        float bestDistSq = std::numeric_limits<float>::max();

        for (const auto& element : world.getElements()) {
            auto node = std::dynamic_pointer_cast<model::ResourceNode>(element);
            if (!node || node->isDepleted() || node->type() != type) {
                continue;
            }
            if (node->reservedGathererCount() >= node->maxGatherers()) {
                continue;
            }
            const model::WorkArea area { walk::toFixed(node->getPosition()), node->bodyHalfExtents(),
                                         sim::Fixed::fromFloat(model::kGatherReach) };
            if (!WorkRoutePlanner::canReach(world, requester.getPosition(), area)) {
                continue;
            }
            const float dSq = distanceSq(requester.getPosition(), node->getPosition());
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                closest = nodes.size();
            }
            nodes.push_back(std::move(node));
            areas.push_back(area);
        }
        if (nodes.empty()) {
            return nullptr;
        }

        const WorkRoutePlanner routes(world);
        if (routes.isClear(requester.getPosition(), areas[closest])) {
            return nodes[closest];
        }
        int cellsLeft = 0;  // rare, and usually over after a short way: no need to spread it out
        const auto route = routes.plan(requester.getPosition(), areas, cellsLeft);
        return route && route->target ? nodes[*route->target] : nullptr;
    }

    std::shared_ptr<model::Building> findMainBuilding(
        const world::GameWorld& world, const int teamId) {
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->isMainBuilding() &&
                building->getTeamId() == teamId &&
                building->getAction() != model::ActionType::Dead) {
                return building;
            }
        }
        return nullptr;
    }

    std::shared_ptr<model::Building> findArmyProducer(
        const world::GameWorld& world, const int teamId, const bool requireComplete) {
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->producesArmy() &&
                building->getTeamId() == teamId &&
                building->getAction() != model::ActionType::Dead &&
                (!requireComplete || building->isComplete())) {
                return building;
            }
        }
        return nullptr;
    }

    std::shared_ptr<model::Building> findFirstEnemyMainBuilding(
        const world::GameWorld& world, const int playerId) {
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->isMainBuilding() &&
                world.areEnemies(playerId, building->getTeamId()) &&
                building->getAction() != model::ActionType::Dead) {
                return building;
            }
        }
        return nullptr;
    }

    int countMainBuildings(const world::GameWorld& world, const int teamId) {
        int count = 0;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->isMainBuilding() &&
                building->getTeamId() == teamId &&
                building->getAction() != model::ActionType::Dead) {
                ++count;
            }
        }
        return count;
    }

    tech::TechState buildTechState(const world::GameWorld& world, const int teamId) {
        tech::TechState state;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building && building->getTeamId() == teamId &&
                building->isComplete() &&
                building->getAction() != model::ActionType::Dead) {
                state.completedBuildings.insert(building->buildingType());
            }
        }
        // researchedUpgrades stays empty: no upgrade/research content exists yet.
        return state;
    }

    bool hasBuildingRequirements(
        const world::GameWorld& world, const int teamId, const data::BuildingStaticData& data) {
        return tech::TechTreeValidator::canBuild(
            buildTechState(world, teamId), data.buildingType).ok;
    }

    std::shared_ptr<model::Building> firstSelectedBuilding(const SelectionSystem::SelectedList& selected) {
        for (const auto& weak : selected) {
            if (auto building = std::dynamic_pointer_cast<model::Building>(weak.lock());
                building && building->getAction() != model::ActionType::Dead) {
                return building;
            }
        }
        return nullptr;
    }

    std::shared_ptr<model::Unit> firstSelectedBuilder(const SelectionSystem::SelectedList& selected) {
        for (const auto& weak : selected) {
            if (auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                unit && unit->canBuild() && unit->getAction() != model::ActionType::Dead) {
                return unit;
            }
        }
        return nullptr;
    }
}
