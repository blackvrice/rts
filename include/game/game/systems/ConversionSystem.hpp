#pragma once

#include <memory>

#include "core/type/TypeId.hpp"

namespace rts::core::model {
    class Building;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class MovementSystem;

    // Units that become another kind at a building (UnitStaticData::convertsFrom): a recruit walks
    // to the drill yard, waits for a place, is trained there and goes on as a pikeman. It keeps
    // its EntityId and stays on the map all the while, so it can be killed.
    //
    // The extra cost is paid with the order. It comes back when the building falls, the way there
    // is lost or the player calls it off, but not when the unit dies.
    //
    // A building that restores units (BuildingStaticData::restores) works on them in the same way:
    // the unit walks there and takes a place, but it stays what it is, and each HP is paid for as
    // it comes back.
    class ConversionSystem {
    public:
        // Tells every building how many units it works on. Before the buildings act in a tick.
        static void refresh(const world::GameWorld& world);

        // One tick for all of them: calls off what cannot go on, gives free places to those that
        // wait, and turns the finished ones into their new kind.
        static void update(world::GameWorld& world, MovementSystem& movement, float dt);

        // Sends a unit whose conversion is paid for to the nearest building that can do it, one with
        // a free place first. Without any it stays what it is, and its owner gets the extra cost back.
        static bool sendOn(world::GameWorld& world, model::Unit& unit, type::TypeId target);

        // Sends a damaged unit there to be restored. False when the building does not do that.
        static bool restore(model::Unit& unit, const model::Building& building);

        // Calls it off and gives back the extra cost.
        static void cancel(world::GameWorld& world, model::Unit& unit);
        // The same for the last one of a building. False when there is none.
        static bool cancelLast(world::GameWorld& world, const model::Building& building);
    };
}
