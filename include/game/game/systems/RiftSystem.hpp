#pragma once

#include "core/model/Vector2D.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::model {
    class Building;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class EconomySystem;
    class MovementSystem;

    // How the demons let out the soldiers they have a pact with (world::Pacts, docs/19 chapter 3.6,
    // ADR-0029).
    //
    // The throne calls the waiting ones in one after the other. A rift gate lets several of them
    // come down at once near it: it takes them off the list, everybody who sees the place is warned,
    // and then they are there. A pact is always in one list only, so nobody comes twice, and one
    // that could not come waits again.
    class RiftSystem {
    public:
        // After the buildings have finished their training, and before the food is counted.
        static void update(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy);

        // Why the gate cannot let anybody out there now, if anything stops it.
        static world::OrderRefusal descendRefusal(const world::GameWorld& world, const model::Building& gate,
                                                  const model::Vector2D& at);
        // Player order for the selected gates. The nearest one to the place that can does it.
        static void descend(world::GameWorld& world, const SelectionSystem::SelectedList& own, const model::Vector2D& at);
        // The same for one gate that nothing stops.
        static void open(world::GameWorld& world, const model::Building& gate, const model::Vector2D& at);
        // Calls off the descent when its gate is among them. False when it is not.
        static bool cancel(world::GameWorld& world, const SelectionSystem::SelectedList& own);
    };
}
