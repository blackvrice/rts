#pragma once

#include "core/data/ResearchData.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/type/TypeId.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::model {
    class Building;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Research (docs/19 chapter 4.7, ADR-0031). A step waits and is worked on in the queue of a building,
    // like a unit (Building::trainUnit), so a step that is in no queue is not reserved. What a player has
    // finished is world::Research.
    class ResearchSystem {
    public:
        // The first step of the line that the player has not finished; null when nothing is left.
        static const data::ResearchStep* nextStep(const world::GameWorld& world, int playerId, type::TypeId line);
        // Whether a building of the player has a step of the line in its queue.
        static bool isUnderWay(const world::GameWorld& world, int playerId, type::TypeId line);
        // Why the owner of the building cannot begin the next step there now, if anything stops them.
        static world::OrderRefusal refusal(const world::GameWorld& world, const model::Building& building,
                                           type::TypeId line);
        // Carries out such an order that nothing stops.
        static void start(world::GameWorld& world, model::Building& building, type::TypeId line);
        // What comes back for a step that is called off or whose building falls: three quarters of each
        // resource, rounded down.
        static model::Cost refund(const data::ResearchStep& step);

        static void finish(world::GameWorld& world, const model::Vector2D& at, int playerId, type::TypeId step);
        // One tick, after everything that fights, builds or brings units and before the dead are gone: gives
        // back what was paid for research in buildings that have just fallen, and improves all units.
        static void update(world::GameWorld& world);
        // For a game that was just loaded: works out what follows from the steps that are done.
        static void restore(world::GameWorld& world);
    };
}
