#include "game/game/systems/EconomySystem.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        // How far from its resource a worker without a slot goes for another one, in world units.
        // Takes in the resources around one base. The next base over can be the enemy's.
        constexpr auto kNearbyResource = sim::Fixed::fromInt(640);

        sim::Fixed distance(const model::Vector2D& a, const model::Vector2D& b) {
            return (walk::toFixed(a) - walk::toFixed(b)).length();
        }

        bool isNearby(const std::shared_ptr<model::ResourceNode>& resource, const model::Vector2D& point) {
            return resource && distance(resource->getPosition(), point) <= kNearbyResource;
        }
    }

    void EconomySystem::refreshExtractors(world::GameWorld& world) const {
        std::vector<model::ResourceNode*> nodes;
        for (const auto& element : world.getElements()) {
            if (auto* node = dynamic_cast<model::ResourceNode*>(element.get()); node && node->needsExtractor()) {
                node->clearExtractor();
                nodes.push_back(node);
            }
        }
        if (nodes.empty()) return;

        const auto& tf = world.gridTransform();
        const auto& registry = data::DataRegistry::global();
        for (const auto& element : world.getElements()) {
            const auto* building = dynamic_cast<const model::Building*>(element.get());
            if (!building || building->getAction() == model::ActionType::Dead) continue;
            const auto extracts = registry.buildingOrDefault(building->typeId()).extracts;
            if (!extracts) continue;
            const auto cell = tf.worldToGrid(building->getPosition());
            for (auto* node : nodes) {
                if (node->type() == *extracts && tf.worldToGrid(node->getPosition()) == cell) {
                    node->setExtractor(building->getTeamId(), building->isComplete());
                }
            }
        }
    }

    void EconomySystem::issueGather(
        world::GameWorld& world,
        const SelectionSystem::SelectedList& selected,
        model::ResourceNode& resource) const {
        if (resource.isDepleted()) {
            return;
        }

        for (const auto& weak : selected) {
            auto element = weak.lock();
            auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (!worker ||
                !worker->canGather() ||
                worker->getAction() == model::ActionType::Dead) {
                continue;
            }

            worker->clearOrderQueue();
            if (!gatherAt(world, *worker, resource)) {
                worker->stop();
            }
        }
    }

    bool EconomySystem::gatherAt(
        world::GameWorld& world, model::Unit& worker, model::ResourceNode& resource) const {
        const auto dropOff = queries::findClosestDropOffFor(world, worker);
        if (!dropOff || resource.isDepleted() || !resource.isOpenTo(worker.getTeamId())) {
            return false;
        }
        const auto other = resource.hasRoomFor(worker) ? nullptr : queries::findAvailableResourceNear(
            world, resource.type(), resource.getPosition(), worker);
        worker.gather(isNearby(other, resource.getPosition()) ? other.get() : &resource, dropOff.get());
        return true;
    }

    bool EconomySystem::gatherNear(
        world::GameWorld& world, model::Unit& worker,
        const model::ResourceNode::ResourceType type, const model::Vector2D& point) const {
        const auto resource = queries::findResourceNear(world, type, point, worker);
        return isNearby(resource, point) && gatherAt(world, worker, *resource);
    }

    void EconomySystem::applyReadyResourceDeliveries(world::GameWorld& world) const {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit) {
                continue;
            }

            const auto delivery = unit->takeReadyResourceDelivery();
            if (!delivery || delivery->amount <= 0) {
                continue;
            }

            auto resources = world.playerResources(unit->getTeamId());
            switch (delivery->type) {
                case model::ResourceNode::ResourceType::Gold:
                    resources.gold += delivery->amount;
                    break;
                case model::ResourceNode::ResourceType::Mana:
                    resources.mana += delivery->amount;
                    break;
            }

            world.setPlayerResources(unit->getTeamId(), resources);
            world::emitSound(world, world::SoundCue::ResourceGather,
                             unit->getPosition(), 35.0f);
            world::emitEffect(world, world::EffectType::ResourceGather,
                              unit->getPosition(), 26.0f, 0.32f);
        }
    }

    void EconomySystem::handleGatherRedirects(world::GameWorld& world) const {
        for (const auto& element : world.getElements()) {
            auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (!worker || !worker->canGather() ||
                worker->getAction() == model::ActionType::Dead) {
                continue;
            }

            if (worker->isNeedingDropOffRedirect()) {
                auto newDropOff = queries::findClosestDropOffFor(world, *worker);
                if (newDropOff) {
                    worker->redirectToDropOff(newDropOff.get());
                } else {
                    worker->stop();
                }
            } else if (worker->isNeedingResourceRedirect()) {
                const auto last = std::dynamic_pointer_cast<model::ResourceNode>(
                    world.resolve(worker->targetResourceId()));
                const auto closest = queries::findClosestAvailableResource(
                    world, worker->targetGatherType(), *worker);
                // Another one will do when it is close to the last one, or closer to home.
                const auto at = worker->getPosition();
                const bool takesTurns = last && !last->isDepleted() && last->isOpenTo(worker->getTeamId()) &&
                    !isNearby(closest, last->getPosition()) &&
                    !(closest && distance(closest->getPosition(), at) < distance(last->getPosition(), at));
                const auto& next = takesTurns ? last : closest;
                if (!next || !gatherAt(world, *worker, *next)) {
                    worker->stop();
                }
            }
        }
    }

    void EconomySystem::recomputeSupply(world::GameWorld& world) {
        // Recompute population economy from live state each tick so it self-corrects
        // for deaths, cancels and spawns, per player slot:
        //   capacity = sum of providesSupply over completed buildings, up to kMaxFoodCapacity
        //   foodUsed = food of live units + food of units still in training queues
        //   army     = count of live units whose data sets countsAsArmy
        struct Tally {
            int capacity { 0 };
            int used { 0 };
            int army { 0 };
        };
        std::map<int, Tally> tally;
        for (const auto& slot : world.players()) {
            tally[slot.id] = Tally {};
        }
        const auto& registry = data::DataRegistry::global();

        for (const auto& element : world.getElements()) {
            if (auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                if (building->getAction() == model::ActionType::Dead) continue;
                const auto it = tally.find(building->getTeamId());
                if (it == tally.end()) continue;
                if (building->isComplete()) {
                    it->second.capacity += registry.buildingOrDefault(building->typeId()).providesSupply;
                }
                // Units still in production reserve their food before they spawn.
                for (int i = 0; i < building->trainQueueSize(); ++i) {
                    it->second.used += registry.unitOrDefault(building->trainQueueAt(i)).cost().food;
                }
            } else if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                if (unit->getAction() == model::ActionType::Dead) continue;
                const auto it = tally.find(unit->getTeamId());
                if (it == tally.end()) continue;
                // One that becomes something else takes the food of that from the start.
                const auto kind = unit->isConverting() ? unit->conversion()->target : unit->typeId();
                it->second.used += registry.unitOrDefault(kind).foodCost;
                if (unit->countsAsArmy()) ++it->second.army;
            }
        }

        for (const auto& [playerId, counts] : tally) {
            auto resources = world.playerResources(playerId);
            resources.foodCapacity = std::min(counts.capacity, model::kMaxFoodCapacity);
            resources.foodUsed = counts.used;
            resources.army = counts.army;
            world.setPlayerResources(playerId, resources);
            logResourceChange(playerId, resources);
        }
        m_resourceLogReady = true;
    }

    void EconomySystem::logResourceChange(
        const int teamId, const model::PlayerResourceState& current) {
        const auto& prev = m_lastResourceLog[teamId];
        const bool changed = !m_resourceLogReady ||
            prev.gold != current.gold || prev.mana != current.mana ||
            prev.foodUsed != current.foodUsed || prev.foodCapacity != current.foodCapacity ||
            prev.army != current.army;
        if (!changed) return;

        if (m_resourceLogReady) {
            const auto delta = [](const int now, const int before) {
                const int d = now - before;
                return (d >= 0 ? "+" : "") + std::to_string(d);
            };
            std::cerr << "[Resource] team " << teamId
                      << " gold=" << current.gold << "(" << delta(current.gold, prev.gold) << ")"
                      << " mana=" << current.mana << "(" << delta(current.mana, prev.mana) << ")"
                      << " food=" << current.foodUsed << "/" << current.foodCapacity
                      << " army=" << current.army << "(" << delta(current.army, prev.army) << ")\n";
        }
        m_lastResourceLog[teamId] = current;
    }
}
