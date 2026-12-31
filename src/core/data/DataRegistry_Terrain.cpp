// DataRegistry: data/terrain.json, the kinds of land and the props that maps are made of.
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "core/data/DataRegistry.hpp"

namespace rts::core::data {
    namespace {
        using nlohmann::json;

        // "#RRGGBB" as 0xRRGGBBAA.
        std::optional<std::uint32_t> colorFrom(const std::string& text) {
            std::uint32_t value = 0;
            const char* end = text.data() + text.size();
            if (text.size() != 7 || text[0] != '#') return std::nullopt;
            const auto result = std::from_chars(text.data() + 1, end, value, 16);
            if (result.ec != std::errc {} || result.ptr != end) return std::nullopt;
            return value << 8 | 0xFFu;
        }
    }

    bool DataRegistry::loadTerrain(const std::string& path) {
        json doc;
        try {
            std::ifstream in(path);
            if (!in) {
                std::cerr << "[DataRegistry] cannot open " << path << " (maps have only the meadow)\n";
                return false;
            }
            in >> doc;
        } catch (const std::exception& e) {
            std::cerr << "[DataRegistry] parse error in " << path << ": " << e.what() << '\n';
            return false;
        }

        bool allOk = true;
        const auto wrong = [&](const std::string& id, const char* what) {
            std::cerr << "[DataRegistry] terrain '" << id << "' " << what << ", skipped\n";
            allOk = false;
        };
        std::vector<TerrainTheme> themes;
        for (const auto& e : doc.value("themes", json::array())) {
            TerrainTheme theme;
            theme.id = e.value("id", std::string {});
            theme.name = e.value("name", theme.id);
            theme.ground = e.value("ground", std::string {});
            theme.liquid = e.value("liquid", std::string {});
            theme.shore = e.value("shore", std::string {});
            theme.edges = e.value("edges", std::string {});
            theme.cliff = e.value("cliff", std::string {});
            const auto land = colorFrom(e.value("mapLand", std::string {}));
            const auto liquid = colorFrom(e.value("mapLiquid", std::string {}));
            if (theme.id.empty() || std::ranges::contains(themes, theme.id, &TerrainTheme::id)) {
                wrong(theme.id, "has no name of its own");
            } else if (theme.ground.empty() || theme.liquid.empty() || theme.shore.empty() || theme.cliff.empty() || !land || !liquid) {
                wrong(theme.id, "lacks a texture or a color");
            } else if (themes.size() > std::numeric_limits<std::uint8_t>::max()) {
                wrong(theme.id, "is one too many");  // a cell keeps its theme in a byte
            } else {
                theme.mapLand = *land;
                theme.mapLiquid = *liquid;
                themes.push_back(std::move(theme));
            }
        }
        if (themes.empty()) {
            std::cerr << "[DataRegistry] " << path << " has no themes (maps have only the meadow)\n";
            return false;
        }
        m_themes = std::move(themes);

        m_props.clear();
        for (const auto& e : doc.value("props", json::array())) {
            PropData prop;
            prop.id = e.value("id", std::string {});
            prop.theme = e.value("theme", std::string {});
            prop.name = e.value("name", prop.id);
            prop.texture = e.value("texture", std::string {});
            prop.w = e.value("w", 0.0f);
            prop.h = e.value("h", 0.0f);
            const auto blocks = e.value("blocks", json::array());
            if (blocks.size() == 2) {
                prop.blocksWide = blocks[0].get<int>();
                prop.blocksDeep = blocks[1].get<int>();
            }
            if (prop.id.empty() || propById(prop.id)) {
                wrong(prop.id, "has no name of its own");
            } else if (prop.texture.empty() || prop.w <= 0.0f || prop.h <= 0.0f || !themeById(prop.theme)) {
                wrong(prop.id, "lacks a texture, a size or a known theme");
            } else if (!blocks.empty() && !prop.isSolid()) {
                wrong(prop.id, "blocks no cells");
            } else {
                m_props.push_back(std::move(prop));
            }
        }
        return allOk;
    }

    std::optional<std::uint8_t> DataRegistry::themeById(const std::string& id) const {
        const auto found = std::ranges::find(m_themes, id, &TerrainTheme::id);
        if (found == m_themes.end()) return std::nullopt;
        return static_cast<std::uint8_t>(found - m_themes.begin());
    }

    const PropData* DataRegistry::propById(const std::string& id) const {
        const auto found = std::ranges::find(m_props, id, &PropData::id);
        return found == m_props.end() ? nullptr : &*found;
    }
}
