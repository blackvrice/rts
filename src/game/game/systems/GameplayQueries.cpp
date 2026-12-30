#include "game/game/systems/GameplayQueries.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <tuple>
#include <optional>
#include <utility>

#include "core/data/BuildingStaticData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Flight.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/ResearchSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"
#include "game/game/systems/WorkRoutePlanner.hpp"

namespace rts::core::manager::queries {
    namespace {
        // The middle of a picture relative to the position. With kPictureMargin around it this
        // covers the picture on the screen; the margin rounds its corners, where pictures are empty.
        // Buildings and resources have theirs in the data (ClickBox), never in the artwork:
        // replays must not depend on that.
        struct PictureCore { float halfWidth, top, bottom; };
        constexpr PictureCore kUnitPicture { 0.0f, -60.0f, 0.0f };
        constexpr float kPictureMargin = 30.0f;
        // No picture reaches farther from its position: the corner of the largest box, or a flyer.
        constexpr float kFarthestPicture = data::ClickBox::kMost * 1.5f;
        static_assert(kFarthestPicture > 90.0f + model::kFlyingAltitude);

        PictureCore coreOf(const data::ClickBox& box) {
            // A box smaller than the margin keeps a middle of no size.
            const float half = std::max(0.0f, box.halfWidth - kPictureMargin);
            const float top = std::min(0.0f, -box.above + kPictureMargin);
            return { half, top, std::max(top, box.below - kPictureMargin) };
        }

        PictureCore pictureOf(const model::IGameElement& element) {
            if (dynamic_cast<const model::Unit*>(&element)) return kUnitPicture;
            const auto& registry = data::DataRegistry::global();
            if (const auto* building = dynamic_cast<const model::Building*>(&element)) {
                return coreOf(registry.buildingOrDefault(building->typeId()).clickBox);
            }
            if (const auto* node = dynamic_cast<const model::ResourceNode*>(&element)) {
                return coreOf(registry.resource(node->type()).clickBox);
            }
            return coreOf({});
        }

        // The smaller one is meant. An enemy in front of a large building could hardly be attacked if
        // the building around the cursor counted as much.
        auto orderOf(const world::GameWorld& world, const model::IGameElement& element, const ClickHit& hit) {
            const bool enemy = dynamic_cast<const model::Unit*>(&element) &&
                               world.areEnemies(world.localPlayerId(), element.getTeamId());
            return std::pair { enemy && hit.isOnPicture() ? 0 : 1, hit };
        }
        using ClickOrder = std::pair<int, ClickHit>;
    }

    bool ClickHit::isOnPicture() const noexcept {
        return fromPicture <= kPictureMargin;
    }

    ClickHit clickHit(const model::IGameElement& element, const model::Vector2D& point) {
        const auto center = model::shownPosition(element);
        const auto picture = pictureOf(element);
        const model::Vector2D nearest {
            std::clamp(point.x, center.x - picture.halfWidth, center.x + picture.halfWidth),
            std::clamp(point.y, center.y + picture.top, center.y + picture.bottom)
        };
        return { nearest.distanceTo(point), distanceSq(center, point) };
    }

    bool isBuiltOver(const model::IGameElement& element) {
        const auto* node = dynamic_cast<const model::ResourceNode*>(&element);
        return node && node->isBuiltOver();
    }

    std::shared_ptr<model::ResourceNode> resourceUnder(
        const world::GameWorld& world, const model::IGameElement& element) {
        const auto* building = dynamic_cast<const model::Building*>(&element);
        if (!building) return nullptr;
        const auto extracts = data::DataRegistry::global().buildingOrDefault(building->typeId()).extracts;
        if (!extracts) return nullptr;
        const auto cell = world.gridTransform().worldToGrid(building->getPosition());
        for (const auto& other : world.getElements()) {
            auto node = std::dynamic_pointer_cast<model::ResourceNode>(other);
            if (node && node->type() == *extracts &&
                world.gridTransform().worldToGrid(node->getPosition()) == cell) {
                return node;
            }
        }
        return nullptr;
    }

    bool hasBuildingOn(const world::GameWorld& world, const model::ResourceNode& node) {
        return std::ranges::any_of(world.getElements(), [&](const auto& element) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            return building && building->getAction() != model::ActionType::Dead &&
                   resourceUnder(world, *building).get() == &node;
        });
    }

    std::shared_ptr<model::IGameElement> clickedElement(
        const world::GameWorld& world, const model::Vector2D& point) {
        std::shared_ptr<model::IGameElement> best;
        std::optional<ClickOrder> bestHit;
        for (const auto& element : world.getElements()) {
            auto candidate = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!candidate || candidate->getAction() == model::ActionType::Dead || isBuiltOver(*candidate)) {
                continue;
            }
            const auto hit = clickHit(*candidate, point);
            if (hit.isCommandTarget() && (!bestHit || orderOf(world, *candidate, hit) < *bestHit)) {
                bestHit = orderOf(world, *candidate, hit);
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
        std::optional<ClickOrder> bestHit;

        for (auto candidate : world::queryRadius(world, target, kFarthestPicture)) {
            if (!candidate ||
                candidate->getAction() == model::ActionType::Dead || isBuiltOver(*candidate)) {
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
            if (hit.isCommandTarget() && (!bestHit || orderOf(world, *candidate, hit) < *bestHit)) {
                bestHit = orderOf(world, *candidate, hit);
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
                if (!node || node->isDepleted() || node->type() != type ||
                    !node->isOpenTo(requester.getTeamId())) {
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

    const data::RaceStaticData& raceOf(const world::GameWorld& world, const int playerId) {
        const auto* slot = world.player(playerId);
        return data::DataRegistry::global().raceOrDefault(slot ? slot->race : type::TypeId {});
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

    std::shared_ptr<model::Building> findNearestEnemyMainBuilding(
        const world::GameWorld& world, const int playerId, const model::Vector2D& from) {
        const auto regionAt = [&world](const model::Vector2D& point) {
            const auto cell = world.gridTransform().worldToGrid(point);
            return world.terrainRegion(cell.x, cell.y);
        };
        const int ownRegion = regionAt(from);
        const auto start = walk::toFixed(from);
        const auto look = walk::toFixed(middleOfMap(world)) - start;

        std::shared_ptr<model::Building> nearest;
        std::pair<bool, std::array<std::int32_t, 3>> nearestRank;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building ||
                !building->isMainBuilding() ||
                !world.areEnemies(playerId, building->getTeamId()) ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto position = building->getPosition();
            const std::pair rank { regionAt(position) != ownRegion,
                                   walk::nearnessRank(walk::toFixed(position), start, look) };
            if (!nearest || rank < nearestRank) {
                nearestRank = rank;
                nearest = std::move(building);
            }
        }
        return nearest;
    }

    model::Vector2D middleOfMap(const world::GameWorld& world) {
        const float tile = world.gridTransform().tileSize;
        return { static_cast<float>(world.gridWidth()) * tile * 0.5f,
                 static_cast<float>(world.gridHeight()) * tile * 0.5f };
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
                state.completedBuildings.insert(building->typeId());
            }
        }
        return state;
    }

    bool hasBuildingRequirements(
        const world::GameWorld& world, const int teamId, const data::BuildingStaticData& data) {
        return tech::TechTreeValidator::canBuild(
            buildTechState(world, teamId), data.typeId).ok;
    }

    namespace {
        world::OrderRefusal techRefusal(const tech::TechResult& tech) {
            if (tech.ok) return {};
            return { .reason = world::RefusalReason::MissingBuilding, .missingBuilding = tech.missingBuilding };
        }
    }

    world::OrderRefusal costRefusal(const model::PlayerResourceState& have, const model::Cost& cost) {
        if (have.gold < cost.gold || have.mana < cost.mana) {
            return { .reason = world::RefusalReason::NotEnoughResources,
                     .missingGold = std::max(0, cost.gold - have.gold),
                     .missingMana = std::max(0, cost.mana - have.mana) };
        }
        if (!have.hasSupplyFor(cost)) {
            return { .reason = have.foodCapacity >= model::kMaxFoodCapacity ? world::RefusalReason::SupplyCapped
                                                                            : world::RefusalReason::SupplyFull };
        }
        return {};
    }

    world::OrderRefusal trainRefusal(
        const world::GameWorld& world, const model::Building& building, const type::TypeId unit) {
        const auto& registry = data::DataRegistry::global();
        if (registry.researchLine(unit)) return ResearchSystem::refusal(world, building, unit);
        if (!building.isComplete()) return { .reason = world::RefusalReason::UnderConstruction };
        const auto& produces = registry.buildingOrDefault(building.typeId()).produces;
        const auto* data = registry.unit(unit);
        const bool attuned = std::ranges::contains(registry.buildingOrDefault(building.typeId()).attunes.kinds, unit);
        const bool here = attuned || std::ranges::contains(produces, unit);
        if (!data || (!here && !std::ranges::contains(registry.buildingOrDefault(building.typeId()).sendsOnTo, unit))) {
            return { .reason = world::RefusalReason::NotTrainedHere };
        }
        const int team = building.getTeamId();
        if (const auto tech = techRefusal(tech::TechTreeValidator::canProduce(
                buildTechState(world, team), unit)); tech.refused()) {
            return tech;
        }
        if (!here) {
            // It leaves here unfinished, so there has to be a place that finishes it.
            type::TypeId finisher {};
            for (const auto id : raceOf(world, team).buildings) {
                if (std::ranges::contains(registry.buildingOrDefault(id).produces, unit)) {
                    finisher = id;
                    break;
                }
            }
            if (!buildTechState(world, team).hasBuilding(finisher)) {
                return { .reason = world::RefusalReason::MissingBuilding, .missingBuilding = finisher };
            }
        }
        if (ordersAt(world, building) >= model::Building::kMaxTrainQueue) {
            return { .reason = world::RefusalReason::QueueFull };
        }
        if (here && data->convertsFrom.valid() && !findConvertible(world, building, *data)) {
            return { .reason = data->isRefit ? world::RefusalReason::NothingToRefit
                                             : world::RefusalReason::NothingToConvert,
                     .missingUnit = data->convertsFrom };
        }
        if (attuned && !findAttunable(world, building, unit)) {
            return { .reason = world::RefusalReason::NothingToAttune };
        }
        return costRefusal(world.playerResources(team), trainCost(building, *data));
    }

    model::Cost trainCost(const model::Building& building, const data::UnitStaticData& unit) {
        const auto& registry = data::DataRegistry::global();
        const auto& attunes = registry.buildingOrDefault(building.typeId()).attunes;
        if (std::ranges::contains(attunes.kinds, unit.typeId)) return attunes.cost();
        const bool here = std::ranges::contains(registry.buildingOrDefault(building.typeId()).produces, unit.typeId);
        return here && unit.convertsFrom.valid() ? registry.conversionCost(unit) : registry.fullCost(unit);
    }

    std::vector<std::shared_ptr<model::Unit>> conversionsAt(
        const world::GameWorld& world, const model::Building& building) {
        std::vector<std::shared_ptr<model::Unit>> units;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->isConverting() && unit->conversion()->building == building.entityId() &&
                unit->getAction() != model::ActionType::Dead) {
                units.push_back(std::move(unit));
            }
        }
        std::ranges::sort(units, {}, [](const auto& unit) {
            return std::pair { -unit->conversion()->progress, unit->entityId().index };
        });
        return units;
    }

    int ordersAt(const world::GameWorld& world, const model::Building& building) {
        return building.trainQueueSize() + static_cast<int>(conversionsAt(world, building).size());
    }

    namespace {
        // The nearest unit of its owner that is free and that `fits`, one without orders first.
        template <typename Fits>
        std::shared_ptr<model::Unit> findFreeUnit(
            const world::GameWorld& world, const model::Building& building, const Fits& fits,
            const type::TypeId preferred = {}) {
            std::shared_ptr<model::Unit> best;
            std::tuple<bool, bool, float> bestRank;
            for (const auto& element : world.getElements()) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (!unit || unit->getTeamId() != building.getTeamId() || !fits(unit->typeId()) ||
                    unit->isConverting() || unit->isReshaping() || unit->isSettling() || unit->attackTarget() ||
                    unit->isCasting() || unit->isLockedByEffect() ||
                    unit->getAction() == model::ActionType::Dead) {
                    continue;
                }
                const std::tuple rank { preferred.valid() && unit->typeId() != preferred, !unit->isWaitingForOrders(),
                                        distanceSq(unit->getPosition(), building.getPosition()) };
                if (!best || rank < bestRank) {
                    bestRank = rank;
                    best = std::move(unit);
                }
            }
            return best;
        }
    }

    std::shared_ptr<model::Unit> findConvertible(
        const world::GameWorld& world, const model::Building& building, const data::UnitStaticData& kind) {
        const auto& registry = data::DataRegistry::global();
        const auto base = kind.convertsFrom;
        return findFreeUnit(world, building, [&](const type::TypeId one) {
            if (one == base) return true;
            const auto& other = registry.unitOrDefault(one);
            return kind.isRefit && other.isRefit && other.convertsFrom == base && one != kind.typeId;
        }, base);
    }

    int otherRepairers(const world::GameWorld& world, const model::Unit& machine, const model::Unit& except) {
        int count = 0;
        for (const auto& element : world.getElements()) {
            const auto* unit = dynamic_cast<const model::Unit*>(element.get());
            count += unit && unit != &except && unit->canRepair() && unit->attackTarget() == &machine &&
                     unit->isHealing() ? 1 : 0;
        }
        return count;
    }

    std::shared_ptr<model::Unit> findAttunable(
        const world::GameWorld& world, const model::Building& building, const type::TypeId target) {
        const auto& kinds = data::DataRegistry::global().buildingOrDefault(building.typeId()).attunes.kinds;
        return findFreeUnit(world, building, [&](const type::TypeId kind) {
            return kind != target && std::ranges::contains(kinds, kind);
        });
    }

    float conversionSeconds(const type::TypeId target) {
        const auto& registry = data::DataRegistry::global();
        const auto* attunes = registry.attunementTo(target);
        return attunes ? attunes->seconds : registry.unitOrDefault(target).buildTimeSeconds;
    }

    world::OrderRefusal buildRefusal(
        const world::GameWorld& world, const int teamId, const type::TypeId building) {
        if (const auto tech = techRefusal(tech::TechTreeValidator::canBuild(
                buildTechState(world, teamId), building)); tech.refused()) {
            return tech;
        }
        return costRefusal(world.playerResources(teamId), data::DataRegistry::global().buildingOrDefault(building).cost());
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
                (producers.empty() || building->typeId() == producers.front()->typeId())) {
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
                                                     ordersAt(world, *building) < ordersAt(world, *next)))) {
                next = std::move(building);
            }
        }
        return next;
    }

    std::shared_ptr<model::Building> nextToCancel(const world::GameWorld& world, const int playerId) {
        std::shared_ptr<model::Building> next;
        for (auto& building : selectedProducers(world, playerId)) {
            // The last of the longest, since training fills the first of the shortest.
            if (!next || ordersAt(world, *building) >= ordersAt(world, *next)) next = std::move(building);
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

    bool selectionRepairs(const world::GameWorld& world, const int playerId) {
        return std::ranges::any_of(world.getElements(), [&](const auto& element) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            return unit && (unit->canBuild() || unit->canRepair()) && takesOrdersOf(*unit, playerId);
        });
    }

    std::vector<std::shared_ptr<model::Unit>> idleWorkers(const world::GameWorld& world, const int teamId) {
        std::vector<std::shared_ptr<model::Unit>> idle;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || !unit->canGather() || unit->getTeamId() != teamId || !unit->isWaitingForOrders()) {
                continue;
            }
            idle.push_back(std::move(unit));
        }
        std::ranges::sort(idle, {}, [](const auto& unit) { return unit->entityId().index; });
        return idle;
    }
}
