#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace rts::core::app {
    // Who plays against whom on a map with more than two places. With two there is nothing to choose.
    enum class MatchMode { FreeForAll, Teams, Duel };

    // In the order in which the lobby offers them. The ids are in the settings file and in the keys of the texts.
    inline constexpr std::array<std::pair<MatchMode, std::string_view>, 3> kMatchModes { {
        { MatchMode::FreeForAll, "ffa" }, { MatchMode::Teams, "teams" }, { MatchMode::Duel, "duel" },
    } };

    constexpr std::string_view matchModeId(const MatchMode mode) {
        for (const auto& [each, id] : kMatchModes) {
            if (each == mode) return id;
        }
        return {};
    }
    // The first mode for an id that is none.
    constexpr MatchMode matchModeById(const std::string_view id) {
        for (const auto& [mode, each] : kMatchModes) {
            if (each == id) return mode;
        }
        return kMatchModes.front().first;
    }
    constexpr MatchMode nextMatchMode(const MatchMode mode) {
        for (std::size_t i = 0; i + 1 < kMatchModes.size(); ++i) {
            if (kMatchModes[i].first == mode) return kMatchModes[i + 1].first;
        }
        return kMatchModes.front().first;
    }

    // MatchConfig::alliances for the players of a map (ascending). The first two are always enemies,
    // so a duel is theirs; in teams the first goes with the third and the second with the fourth.
    // A map is drawn for that: 1 and 2 far apart, 1 and 3 neighbours (docs/04-MAP-FORMAT.md chapter 9.4).
    inline std::map<int, int> alliancesFor(const MatchMode mode, const std::vector<int>& players) {
        std::map<int, int> alliances;
        if (players.size() <= 2) return alliances;
        for (std::size_t i = 0; i < players.size(); ++i) {
            switch (mode) {
                case MatchMode::FreeForAll: alliances[players[i]] = players[i]; break;
                case MatchMode::Teams:      alliances[players[i]] = players[i % 2]; break;
                case MatchMode::Duel:       alliances[players[i]] = i < 2 ? players[i] : 0; break;
            }
        }
        return alliances;
    }
}
