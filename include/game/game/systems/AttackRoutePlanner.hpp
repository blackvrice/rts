#pragma once

#include <optional>

#include "core/model/Vector2D.hpp"
#include "core/path/GridTypes.hpp"

namespace rts::core::model {
    class Building;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class CollisionSystem;

    struct AttackRoute {
        path::Path cells;         // starts at the unit's own cell, like PathManager paths
        model::Vector2D spot {};  // where the unit will stand and fight
    };

    // Finds the nearest free spot (by walking distance) from which the unit's
    // weapon reaches the building, and the way there around the units already
    // fighting. PathManager cannot do this: it sees a standing unit as one tile,
    // while collision blocks its whole body, so its paths run into the crowd.
    // Returns nullopt when every spot is taken or walled off.
    std::optional<AttackRoute> planAttackRoute(
        const world::GameWorld& world,
        const model::Unit& unit,
        const model::Building& target,
        const CollisionSystem& collision);
}
