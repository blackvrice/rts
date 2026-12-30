#pragma once

#include <map>

#include "core/model/PlayerResourceState.hpp"
#include "core/model/ResourceNode.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::model {
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Resource economy: worker gather orders, delivered resources, and the
    // per-tick population (supply) recount. Holds only the last logged
    // resource snapshot used for change logging.
    class EconomySystem {
    public:
        // Tells every resource that needs a building on it whose stands there now.
        void refreshExtractors(world::GameWorld& world) const;

        // How many work together at each resource. Before anybody works in this tick.
        void countCrews(world::GameWorld& world) const;
        // Books what the workers lost on the way. After everything that can end a job.
        void recordSpilledResources(world::GameWorld& world) const;
        // Whether the resource is one of those around the base at `point`.
        static bool isNearby(const model::ResourceNode& resource, const model::Vector2D& point);

        // Sends every selected live worker to gather the node, as gatherAt does. Those that
        // have nowhere to bring the cargo are stopped.
        void issueGather(world::GameWorld& world,
                         const SelectionSystem::SelectedList& selected,
                         model::ResourceNode& resource) const;

        // Sends one worker to the node, or to one of its kind close by when every slot there is
        // taken. When those are full too it takes turns at the first. False when the node is
        // empty, or there is nowhere to bring the cargo.
        bool gatherAt(world::GameWorld& world, model::Unit& worker,
                      model::ResourceNode& resource) const;

        // The same for the nodes of that kind close to `point`. False when there is none.
        bool gatherNear(world::GameWorld& world, model::Unit& worker,
                        model::ResourceNode::ResourceType type, const model::Vector2D& point) const;

        // Credits resources that workers finished dropping off this tick.
        void applyReadyResourceDeliveries(world::GameWorld& world) const;

        // Re-targets workers whose drop-off died, whose node is used up, or who came home to
        // find their slot taken. Those with nothing to do close by stop.
        void handleGatherRedirects(world::GameWorld& world) const;

        // Recomputes every player's food capacity/usage and army size from live
        // units, buildings and training queues, then logs any change.
        void recomputeSupply(world::GameWorld& world);

    private:
        // Logs gold/mana/food/army deltas for a team when they change (debug
        // output for the resource-change event).
        void logResourceChange(int teamId, const model::PlayerResourceState& current);

        // Last logged resource snapshot per player id.
        std::map<int, model::PlayerResourceState> m_lastResourceLog;
        bool m_resourceLogReady { false };
    };
}
