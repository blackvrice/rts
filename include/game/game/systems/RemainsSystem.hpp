#pragma once

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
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
    };
}
