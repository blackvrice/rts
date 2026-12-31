#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "core/app/MatchMode.hpp"
#include "core/map/MapData.hpp"
#include "core/map/MapList.hpp"
#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"

namespace rts::core::render {
    class RenderQueue;
}

namespace rts::core::manager {
    // The page of the lobby that comes before a match: the maps, a picture of the chosen one, who
    // plays against whom, the races, and the button that starts it. What a click leads to is up to LobbyUIManager.
    class MapChooser {
    public:
        enum class Click : std::uint8_t { Nothing, Back, Start, PlayerRace, ComputerRace, Mode };
        // What the two buttons for the races say.
        struct RaceLabels {
            std::string player, computer;
        };

        // Reads the maps. The one with this id is chosen, or the first when there is none.
        void open(const std::string& dataDirectory, const std::string& lastId, app::MatchMode lastMode = {});
        bool isEmpty() const noexcept { return m_maps.empty(); }
        // Of the chosen map. Only when there is one.
        const map::MapEntry& chosen() const { return m_maps.at(m_chosen).entry; }
        // With two places it is always one against the other.
        bool hasModes() const { return !isEmpty() && m_maps[m_chosen].data.playerIds().size() > 2; }
        app::MatchMode mode() const noexcept { return m_mode; }
        // For MatchConfig, of the chosen map and mode.
        std::map<int, int> alliances() const;

        Click click(const model::Vector2D& point, const model::Vector2D& screen);
        void render(render::RenderQueue& out, const model::Vector2D& screen, const model::Vector2D& mouse,
                    const RaceLabels& races) const;

    private:
        struct Map {
            map::MapEntry entry;
            map::MapData data;
        };
        struct Layout {
            std::vector<model::Rect> maps;
            model::Rect picture, mode, playerRace, computerRace, back, start;
        };
        Layout layout(const model::Vector2D& screen) const;

        std::vector<Map> m_maps;
        std::size_t m_chosen { 0 };
        app::MatchMode m_mode {};
    };
}
