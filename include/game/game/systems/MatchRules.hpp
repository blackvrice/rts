#pragma once

#include "core/sim/SimClock.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Win/loss rules. A player with no live Town Hall is eliminated (roadmap
    // M1-E6 replaces this with "all buildings destroyed"). The match result is
    // seen from the local player: Defeat once every player in its alliance is
    // eliminated, Victory once every enemy player is eliminated. In FFA with
    // several AIs the match continues while at least one enemy remains.
    class MatchRules {
    public:
        // Marks newly eliminated players, then sets the world's game result (and
        // plays the result cue) on the tick the match is decided.
        static void checkVictoryDefeat(world::GameWorld& world);
        // The local player gives up: a defeat, whatever allies are left.
        static void surrender(world::GameWorld& world);

        // Long enough for the last building to blow up and the dust to settle.
        static constexpr sim::TickCount kResultDelayTicks = 45;
        // Whether the players get to see the result by now. A surrender shows it at once, for
        // there is nothing to watch. Only for the screen: the match itself is decided.
        static bool isResultShown(const world::GameWorld& world);
    };
}
