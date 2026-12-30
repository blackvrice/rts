#pragma once

#include <map>
#include <vector>

#include "core/sim/SimClock.hpp"

namespace rts::core::world {
    // What one player did in the match.
    struct PlayerRecord {
        int goldGathered { 0 };
        int manaGathered { 0 };
        int unitsTrained { 0 };  // not those the map starts with
        int unitsLost { 0 };
        // Taken out of a resource without ever getting home: cargo of the dead or of those sent away, and
        // what transmitting costs. With goldGathered and what is under way it makes up what the mines lost.
        int goldWasted { 0 };
        int manaWasted { 0 };

        bool operator==(const PlayerRecord&) const = default;
    };

    // Five seconds between two entries of MatchRecord::army.
    inline constexpr sim::TickCount kArmySampleTicks = 5 * sim::kLogicTickHz;

    // The numbers of the result screen. No game rule reads them, so they stay out of worldHash.
    // They are saved, or a loaded match would end with half of them.
    struct MatchRecord {
        std::map<int, PlayerRecord> players {};  // by slot id
        // Army units by slot id: in the first tick, every kArmySampleTicks after it, and at the end.
        std::map<int, std::vector<int>> army {};
        sim::TickCount endTick { 0 };            // when the match was decided; 0 while it runs
        bool endedByFall { false };              // not saved, for a decided match cannot be saved
        bool complete { true };                  // false after loading a save made before there were records

        bool operator==(const MatchRecord&) const = default;
    };
}
