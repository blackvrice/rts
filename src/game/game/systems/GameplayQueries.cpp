#include "game/game/systems/GameplayQueries.hpp"

#include <algorithm>
#include <limits>
#include <optional>

#include "core/data/BuildingStaticData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/WalkGeometry.hpp"
#include "game/game/systems/WorkRoutePlanner.hpp"

namespace rts::core::manager::queries {
    namespace {
        // The middle of a picture relative to the position. With kPictureMargin around it this
        // covers the sprite sizes and anchors in data/animations.json. It is a rule of its own
        // because replays must not depend on artwork.
        struct PictureCore { float halfWidth, top, bottom; };
        constexpr PictureCore kUnitPicture { 0.0f, -60.0f, 0.0f };
        constexpr PictureCore kBuildingPicture { 32.0f, -54.0f, 10.0f };
        constexpr PictureCore kResourcePicture { 2.0f, -18.0f, 0.0f };
        constexpr float kPictureMargin = 30.0f;
        // No picture reaches farther from its position (a unit's: 60 up and the margin).
        constexpr float kFarthestPicture = 96.0f;

        PictureCore pictureOf(const model::IGameElement& element) {
            if (dynamic_cast<const model::Unit*>(&element)) return kUnitPicture;
            if (dynamic_cast<const model::Building*>(&element)) return kBuildingPicture;
            return kResourcePicture;
        }
    }

    bool ClickHit::isOnPicture() const noexcept {
        return fromPicture <= kPictureMargin;
    }

    ClickHit clickHit(const model::IGameElement& element, const model::Vector2D& point) {
        const auto center = element.getPosition();
        const auto picture = pictureOf(element);
        const model::Vector2D nearest {
            std::clamp(point.x, center.x - picture.halfWidth, center.x + picture.halfWidth),
            std::clamp(point.y, center.y + picture.top, center.y + picture.bottom)
        };
        return { nearest.distanceTo(point), distanceSq(center, point) };
    }

    std::shared_ptr<model::IGameElement> clickedElement(
        const world::GameWorld& world, const model::Vector2D& point) {
        std::shared_ptr<model::IGameElement> best;
        std::optional<ClickHit> bestHit;
        for (const auto& element : world.getElements()) {
            auto candidate = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!candidate || candidate->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto hit = clickHit(*candidate, point);
            if (hit.isCommandTarget() && (!bestHit || hit < *bestHit)) {
                bestHit = hit;
                best = std::move(candidate);
            }
        }
        return best;
    }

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
        std::optional<ClickHit> bestHit;

        for (auto candidate : world::queryRadius(world, target, kFarthestPicture)) {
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

            const auto hit = clickHit(*candidate, target);
            if (hit.isCommandTarget() && (!bestHit || hit < *bestHit)) {
                bestHit = hit;
                bestTarget = std::move(candidate);
            }
        }

        return bestTarget;
    }

    std::shared_ptr<model::Building> findBuildingToWorkOn(
        const world::GameWorld& world, const int teamId, const model::Vector2D& point) {
        std::shared_ptr<model::Building> best;
        std::optional<ClickHit> bestHit;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != teamId || !building->needsWork()) {
                continue;
            }
            const auto hit = clickHit(*building, point);
            if (hit.isCommandTarget() && (!bestHit || hit < *bestHit)) {
                bestHit = hit;
                best = std::move(building);
            }
        }
        return best;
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

    namespace {
        struct ResourceChoice {
            std::vector<std::shared_ptr<model::ResourceNode>> nodes;  // the worker can go to any of these
            std::vector<model::WorkArea> areas;                       // where to stand at each of them
            std::size_t closest { 0 };                                // to the given point, in a straight line
        };

        enum class Slots { Free, Any };

        ResourceChoice reachableResources(const world::GameWorld& world,
                                          const model::ResourceNode::ResourceType type, const Slots slots,
                                          const model::Unit& requester, const model::Vector2D& point) {
            ResourceChoice choice;
            float bestDistSq = std::numeric_limits<float>::max();
            for (const auto& element : world.getElements()) {
                auto node = std::dynamic_pointer_cast<model::ResourceNode>(element);
                if (!node || node->isDepleted() || node->type() != type) {
                    continue;
                }
                if (slots == Slots::Free && !node->hasRoomFor(requester)) {
                    continue;
                }
                const model::WorkArea area { walk::toFixed(node->getPosition()), node->bodyHalfExtents(),
                                             sim::Fixed::fromFloat(model::kGatherReach) };
                if (!WorkRoutePlanner::canReach(world, requester.getPosition(), area)) {
                    continue;
                }
                const float dSq = distanceSq(point, node->getPosition());
                if (dSq < bestDistSq) {
                    bestDistSq = dSq;
                    choice.closest = choice.nodes.size();
                }
                choice.nodes.push_back(std::move(node));
                choice.areas.push_back(area);
            }
            return choice;
        }

        std::shared_ptr<model::ResourceNode> closestOf(const ResourceChoice& choice) {
            return choice.nodes.empty() ? nullptr : choice.nodes[choice.closest];
        }
    }

    std::shared_ptr<model::ResourceNode> findResourceNear(
        const world::GameWorld& world,
        const model::ResourceNode::ResourceType type,
        const model::Vector2D& point,
        const model::Unit& requester) {
        return closestOf(reachableResources(world, type, Slots::Any, requester, point));
    }

    std::shared_ptr<model::ResourceNode> findAvailableResourceNear(
        const world::GameWorld& world,
        const model::ResourceNode::ResourceType type,
        const model::Vector2D& point,
        const model::Unit& requester) {
        return closestOf(reachableResources(world, type, Slots::Free, requester, point));
    }

    std::shared_ptr<model::ResourceNode> findClosestAvailableResource(
        const world::GameWorld& world,
        const model::ResourceNode::ResourceType type,
        const model::Unit& requester) {
        const auto [nodes, areas, closest] =
            reachableResources(world, type, Slots::Free, requester, requester.getPosition());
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

    namespace {
        world::OrderRefusal techRefusal(const tech::TechResult& tech) {
            if (tech.ok) return {};
            if (tech.reason == tech::LockReason::MissingBuilding) {
                return { .reason = world::RefusalReason::MissingBuilding, .missingBuilding = tech.missingBuilding };
            }
            return { .reason = world::RefusalReason::MissingUpgrade };
        }

        world::OrderRefusal costRefusal(const model::PlayerResourceState& have, const model::Cost& cost) {
            if (have.gold < cost.gold || have.wood < cost.wood) {
                return { .reason = world::RefusalReason::NotEnoughResources,
                         .missingGold = std::max(0, cost.gold - have.gold),
                         .missingWood = std::max(0, cost.wood - have.wood) };
            }
            if (!have.hasSupplyFor(cost)) return { .reason = world::RefusalReason::SupplyFull };
            return {};
        }
    }

    world::OrderRefusal trainRefusal(
        const world::GameWorld& world, const model::Building& building, const ::rts::UnitType unitType) {
        const auto& registry = data::DataRegistry::global();
        if (!building.isComplete()) return { .reason = world::RefusalReason::UnderConstruction };
        const auto& produces = registry.building(building.buildingType()).produces;
        if (std::find(produces.begin(), produces.end(), unitType) == produces.end()) {
            return { .reason = world::RefusalReason::NotTrainedHere };
        }
        const int team = building.getTeamId();
        if (const auto tech = techRefusal(tech::TechTreeValidator::canProduce(
                buildTechState(world, team), unitType)); tech.refused()) {
            return tech;
        }
        if (building.trainQueueSize() >= model::Building::kMaxTrainQueue) {
            return { .reason = world::RefusalReason::QueueFull };
        }
        return costRefusal(world.playerResources(team), registry.unit(unitType).cost());
    }

    world::OrderRefusal buildRefusal(
        const world::GameWorld& world, const int teamId, const model::BuildingType type) {
        if (const auto tech = techRefusal(tech::TechTreeValidator::canBuild(
                buildTechState(world, teamId), type)); tech.refused()) {
            return tech;
        }
        return costRefusal(world.playerResources(teamId), data::DataRegistry::global().building(type).cost());
    }

    namespace {
        template <typename Element>
        bool takesOrdersOf(const Element& element, const int playerId) {
            return element.state().selected && element.getTeamId() == playerId &&
                   element.getAction() != model::ActionType::Dead;
        }
    }

    std::vector<std::shared_ptr<model::Building>> selectedProducers(
        const world::GameWorld& world, const int playerId) {
        std::vector<std::shared_ptr<model::Building>> producers;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building && takesOrdersOf(*building, playerId) &&
                (producers.empty() || building->buildingType() == producers.front()->buildingType())) {
                producers.push_back(std::move(building));
            }
        }
        return producers;
    }

    std::shared_ptr<model::Building> nextToTrain(const world::GameWorld& world, const int playerId) {
        std::shared_ptr<model::Building> next;
        for (auto& building : selectedProducers(world, playerId)) {
            // A site cannot train. It gets the order only when there is nothing else, to be refused.
            if (!next || (building->isComplete() && (!next->isComplete() ||
                                                     building->trainQueueSize() < next->trainQueueSize()))) {
                next = std::move(building);
            }
        }
        return next;
    }

    std::shared_ptr<model::Building> nextToCancel(const world::GameWorld& world, const int playerId) {
        std::shared_ptr<model::Building> next;
        for (auto& building : selectedProducers(world, playerId)) {
            // The last of the longest, since training fills the first of the shortest.
            if (!next || building->trainQueueSize() >= next->trainQueueSize()) next = std::move(building);
        }
        return next;
    }

    std::shared_ptr<model::Unit> selectedBuilder(const world::GameWorld& world, const int playerId) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->canBuild() && takesOrdersOf(*unit, playerId)) {
                return unit;
            }
        }
        return nullptr;
    }

    std::vector<std::shared_ptr<model::Unit>> idleWorkers(const world::GameWorld& world, const int teamId) {
        std::vector<std::shared_ptr<model::Unit>> idle;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || !unit->canGather() || unit->getTeamId() != teamId ||
                unit->getAction() != model::ActionType::Idle || unit->pathRequest() != 0) {
                continue;
            }
            idle.push_back(std::move(unit));
        }
        std::ranges::sort(idle, {}, [](const auto& unit) { return unit->entityId().index; });
        return idle;
    }
}
