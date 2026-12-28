#include "core/map/MapList.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

#include <nlohmann/json.hpp>

namespace rts::core::map {
    std::vector<MapEntry> loadMapList(const std::string& dataDirectory) {
        std::vector<MapEntry> maps;
        std::ifstream in { std::filesystem::path(dataDirectory) / "maps.json" };
        const auto doc = nlohmann::json::parse(in, nullptr, false);
        const auto list = doc.is_object() ? doc.find("maps") : doc.end();
        if (!doc.is_object() || list == doc.end() || !list->is_array()) {
            std::cerr << "[MapList] cannot read maps.json in " << dataDirectory << "\n";
            return maps;
        }
        const auto textOf = [](const nlohmann::json& entry, const char* key) {
            const auto value = entry.is_object() ? entry.find(key) : entry.end();
            return entry.is_object() && value != entry.end() && value->is_string() ? value->get<std::string>() : std::string {};
        };
        for (const auto& entry : *list) {
            const auto id = textOf(entry, "id"), file = textOf(entry, "file");
            // The same form as GameLogicManager::defaultMapPath, since replays keep the path.
            const std::string path = dataDirectory + "/" + file;
            std::error_code ec;
            if (id.empty() || file.empty() || !std::filesystem::is_regular_file(path, ec) ||
                std::ranges::contains(maps, id, &MapEntry::id)) {
                std::cerr << "[MapList] left out a map without an id of its own or a file: " << entry.dump() << "\n";
                continue;
            }
            maps.push_back({ id, path });
        }
        return maps;
    }
}
