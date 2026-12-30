#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/model/Vector2D.hpp"

namespace rts::core::map {
    // How the land of a map looks. No game rule reads it: what a solid prop blocks is among
    // MapData::blockedTiles like any wall, so this stays out of worldHash and saves.
    struct Scenery {
        struct Prop {
            std::string id;  // of data/terrain.json
            model::Vector2D position;  // the middle of its foot
            bool flipped { false };
        };

        // Row-major, a place in DataRegistry::themes() for each cell. Empty = all of the first theme.
        std::vector<std::uint8_t> ground;
        std::vector<Prop> props;  // from the far end of the map to the near one
        // Row-major, 1 = only a prop blocks the cell, so there is land under it and no water.
        // Empty = no such cell.
        std::vector<std::uint8_t> dry;
    };
}
