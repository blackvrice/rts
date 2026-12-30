#include "core/app/UserSettings.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

#include <axiontela/io/FileIo.hpp>
#include <nlohmann/json.hpp>

namespace rts::core::app {
    UserSettings UserSettings::load(const std::string& path) {
        UserSettings settings;
        std::ifstream in { std::filesystem::path(path) };
        if (!in) {
            return settings;  // nothing was changed yet
        }
        const auto doc = nlohmann::json::parse(in, nullptr, false);
        if (!doc.is_object()) {
            std::cerr << "[Settings] cannot read " << path << ", using the defaults\n";
            return settings;
        }
        if (const auto volume = doc.find("volume"); volume != doc.end() && volume->is_number_integer()) {
            settings.volume = std::clamp(volume->get<int>(), 0, kMaxVolume);
        }
        if (const auto map = doc.find("map"); map != doc.end() && map->is_string()) {
            settings.map = map->get<std::string>();
        }
        if (const auto mode = doc.find("mode"); mode != doc.end() && mode->is_string()) {
            settings.mode = mode->get<std::string>();
        }
        if (const auto fits = doc.find("uiFitsScreen"); fits != doc.end() && fits->is_boolean()) {
            settings.uiFitsScreen = fits->get<bool>();
        }
        if (const auto percent = doc.find("uiPercent"); percent != doc.end() && percent->is_number_integer()) {
            settings.uiPercent = ui::validUiPercent(percent->get<int>());
        }
        return settings;
    }

    bool UserSettings::save(const std::string& path) const {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        const nlohmann::json doc { { "volume", volume }, { "map", map }, { "mode", mode },
                                   { "uiFitsScreen", uiFitsScreen }, { "uiPercent", uiPercent } };
        if (const auto written = axiontela::io::writeFileAtomic(path, doc.dump(2)); !written) {
            std::cerr << "[Settings] cannot write " << path << ": " << written.error().describe() << "\n";
            return false;
        }
        return true;
    }
}
