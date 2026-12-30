#pragma once

#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::model {
    class Unit;
}

namespace rts::core::manager {
    class EconomySystem;
    class MovementSystem;

    // What the undead do with those who fell (world::Remains, docs/19 chapter 3.5, ADR-0028).
    //
    // Carts collect them by themselves whenever they have no other order, and bring them home. There
    // they make training faster, or go along with one that summons. In a fight those raise what lies
    // near them. Remains belong to nobody: the first one to come has them.
    class RemainsSystem {
    public:
        // After the fights, and before those who died in this tick leave theirs.
        static void update(world::GameWorld& world, MovementSystem& movement);

        // A worker calls one that only carries, and only for a while (data::GatheringData). It leaves
        // nothing behind, neither when it is killed nor when its time is over.
        static world::OrderRefusal laborerRefusal(const world::GameWorld& world, const model::Unit& caller);
        static world::OrderRefusal callLaborer(world::GameWorld& world, model::Unit& caller, const EconomySystem& economy);
        static void orderLaborer(world::GameWorld& world, const SelectionSystem::SelectedList& own, const EconomySystem& economy);
    };
}
