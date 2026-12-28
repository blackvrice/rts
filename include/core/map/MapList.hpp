#pragma once

#include <string>
#include <vector>

namespace rts::core::map {
    // One map of data/maps.json, which the lobby offers. Its texts are map.<id> and map.<id>.about.
    struct MapEntry {
        std::string id;
        std::string path;  // ready for loadMap
    };

    // Entries that are incomplete or whose file is missing are reported on stderr and left out.
    std::vector<MapEntry> loadMapList(const std::string& dataDirectory);
}
