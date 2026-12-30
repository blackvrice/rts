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

        // One with a free slot, or else the closest one to take turns at. All of them are close to
        // `point` itself: looking around a full one again would lead from base to base.
        std::shared_ptr<model::ResourceNode> findNearby(
            const world::GameWorld& world, const model::Unit& worker,
            const model::ResourceNode::ResourceType type, const model::Vector2D& point) {
            if (auto free = queries::findAvailableResourceNear(world, type, point, worker);
                free && EconomySystem::isNearby(*free, point)) {
                return free;
            }
            auto full = queries::findResourceNear(world, type, point, worker);
            return full && EconomySystem::isNearby(*full, point) ? full : nullptr;
        }

        // Where a worker goes on when the resource at `point` is used up. Around there first, then
        // around its town hall. Any farther it could end up in the base of an enemy.
        std::shared_ptr<model::ResourceNode> findNextResource(
            const world::GameWorld& world, const model::Unit& worker, const model::Vector2D& point) {
            const auto type = worker.targetGatherType();
            const auto next = findNearby(world, worker, type, point);
            if (next && next->hasRoomFor(worker)) {
                return next;
            }
            const auto dropOff = queries::findClosestDropOffFor(world, worker);
            const auto atHome = dropOff ? findNearby(world, worker, type, dropOff->getPosition()) : nullptr;
            return atHome && (!next || atHome->hasRoomFor(worker)) ? atHome : next;
        }

        // Where a worker goes when somebody took its slot at `last` while it was away. Another one
        // will do when it is close to home, or closer to the worker. If not, it takes turns.
        std::shared_ptr<model::ResourceNode> findFreeSlot(
            const world::GameWorld& world, const model::Unit& worker,
            const std::shared_ptr<model::ResourceNode>& last) {
            const auto free = queries::findClosestAvailableResource(world, last->type(), worker);
            const auto dropOff = queries::findClosestDropOffFor(world, worker);
            const auto at = worker.getPosition();
            return free && ((dropOff && EconomySystem::isNearby(*free, dropOff->getPosition())) ||
                            distance(free->getPosition(), at) < distance(last->getPosition(), at)) ? free : last;
        }

        bool sendTo(const world::GameWorld& world, model::Unit& worker, model::ResourceNode& resource) {
            const auto dropOff = queries::findClosestDropOffFor(world, worker);
            if (!dropOff || resource.isDepleted()) {
                return false;
            }
            worker.gather(&resource, dropOff.get());
            return true;
        }
    }

    bool EconomySystem::isNearby(const model::ResourceNode& resource, const model::Vector2D& point) {
        return distance(resource.getPosition(), point) <= kNearbyResource;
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

    void EconomySystem::countCrews(world::GameWorld& world) const {
        const auto& registry = data::DataRegistry::global();
        for (const auto& element : world.getElements()) {
            if (auto* node = dynamic_cast<model::ResourceNode*>(element.get())) node->clearCrews();
        }
        for (const auto& element : world.getElements()) {
            const auto* unit = dynamic_cast<const model::Unit*>(element.get());
            if (!unit || unit->getAction() != model::ActionType::Gather ||
                !registry.unitOrDefault(unit->typeId()).gathering.worksInCrew()) {
                continue;
            }
            const auto node = std::dynamic_pointer_cast<model::ResourceNode>(world.resolve(unit->targetResourceId()));
            if (node && unit->isInCrewOf(node->entityId())) node->addToCrew(unit->getTeamId());
        }
    }

    void EconomySystem::recordSpilledResources(world::GameWorld& world) const {
        for (const auto& element : world.getElements()) {
            auto* unit = dynamic_cast<model::Unit*>(element.get());
            const auto lost = unit ? unit->takeSpilledResource() : std::nullopt;
            if (!lost) continue;
            const bool gold = lost->type == model::ResourceNode::ResourceType::Gold;
            world.recordWasted(unit->getTeamId(), gold ? lost->amount : 0, gold ? 0 : lost->amount);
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
        const auto other = resource.hasRoomFor(worker) ? nullptr : queries::findAvailableResourceNear(
            world, resource.type(), resource.getPosition(), worker);
        return sendTo(world, worker, other && isNearby(*other, resource.getPosition()) ? *other : resource);
    }

    bool EconomySystem::gatherNear(
        world::GameWorld& world, model::Unit& worker,
        const model::ResourceNode::ResourceType type, const model::Vector2D& point) const {
        const auto resource = findNearby(world, worker, type, point);
        return resource && sendTo(world, worker, *resource);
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
            const bool gold = delivery->type == model::ResourceNode::ResourceType::Gold;
            world.recordGathered(unit->getTeamId(), gold ? delivery->amount : 0, gold ? 0 : delivery->amount);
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
            }

            const auto last = std::dynamic_pointer_cast<model::ResourceNode>(
                world.resolve(worker->targetResourceId()));
            const bool canGoOn = last && !last->isDepleted() && last->isOpenTo(worker->getTeamId());
            if (worker->getAction() != model::ActionType::Gather ||
                (canGoOn && !worker->isNeedingResourceRedirect())) {
                continue;
            }

            // An empty resource is gone after this tick, and nobody would know where it was. So
            // everybody who works there gets the next one now, even those on their way home.
            std::shared_ptr<model::ResourceNode> next;
            if (canGoOn) {
                next = findFreeSlot(world, *worker, last);
            } else if (last && !worker->hasQueuedOrders()) {  // those start once it has nothing to do
                next = findNextResource(world, *worker, last->getPosition());
            }

            if (worker->isReturningCargo()) {
                if (next) {
                    worker->setNextResource(*next);
                }
            } else if (!next || !sendTo(world, *worker, *next)) {
                worker->stop();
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
                    const auto queued = building->trainQueueAt(i);
                    if (!registry.researchStep(queued)) it->second.used += registry.unitOrDefault(queued).cost().food;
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

        for (auto& [playerId, counts] : tally) {
            // So do those that wait to be let out, and those on their way.
            const auto& pacts = world.pacts(playerId);
            for (const auto* kinds : { &pacts.waiting, &pacts.coming }) {
                for (const auto kind : *kinds) counts.used += registry.unitOrDefault(kind).foodCost;
            }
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
