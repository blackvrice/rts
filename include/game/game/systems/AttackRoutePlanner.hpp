#pragma once

#include <optional>

#include "core/model/Vector2D.hpp"
#include "core/path/GridTypes.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::model {
    class IGameElement;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class CollisionSystem;

    // How far a unit walks around terrain for an enemy it picked by itself
    // (attack-move, patrol, idle), in world units. Only a direct order is worth more:
    // otherwise an enemy across a river pulls an army off its way.
    inline constexpr sim::Fixed kMaxUnorderedWalk = sim::Fixed::fromInt(480);

    // The straight walk into weapon range leads through blocked terrain. Always false
    // for a unit that is itself inside blocked terrain: straight on is its way out. A flyer
    // always goes straight, so it never needs any of the routes below.
    bool chaseCrossesTerrain(
        const world::GameWorld& world, const model::Unit& unit, const model::IGameElement& target);
    // The same for terrain or a structure other than the target, whatever stops the unit.
    bool isChaseObstructed(
        const world::GameWorld& world, const model::Unit& unit, const model::IGameElement& target);
    // The straight walk into weapon range keeps clear of terrain, of structures and of units
    // that stand still. Only then is a unit on a route better off without it.
    bool isChaseClear(
        const world::GameWorld& world, const model::Unit& unit, const model::IGameElement& target);

    struct AttackRoute {
        path::Path cells;         // starts at the unit's own cell, like PathManager paths
        model::Vector2D spot {};  // where the walk ends
        bool inReach { true };    // the weapon reaches the target from there
    };

    // The way on foot to a place from which the unit's weapon reaches the target.
    //
    // Next to a building this is the nearest free spot, around the units already
    // fighting. PathManager cannot do that: it leads to one given cell, and through the
    // crowd if there is no other way. nullopt means that every spot is taken or walled off.
    //
    // Farther away, behind terrain, or for a target that is a unit, it is the shortest
    // walk around terrain and structures. A target that cannot be reached is approached
    // as closely as possible; nullopt means that the unit is already there. With
    // `maxWalk` only a complete way of at most that length counts. This search can cover
    // the whole map; `cellsLeft` goes down by its size, for callers that spread such
    // searches over several ticks.
    std::optional<AttackRoute> planAttackRoute(
        const world::GameWorld& world,
        const model::Unit& unit,
        const model::IGameElement& target,
        const CollisionSystem& collision,
        std::optional<sim::Fixed> maxWalk,
        int& cellsLeft);
}
