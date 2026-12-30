#include "core/map/MapData.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>
#include <tmxlite/Map.hpp>
#include <tmxlite/Layer.hpp>
#include <tmxlite/TileLayer.hpp>
#include <tmxlite/ObjectGroup.hpp>
#include <tmxlite/Object.hpp>
#include <tmxlite/Property.hpp>
#include <tmxlite/Tileset.hpp>

#include "core/data/DataRegistry.hpp"
#include "core/model/IGameElement.hpp"

namespace rts::core::map {
    namespace model = ::rts::core::model;
    using json = nlohmann::json;

    namespace {
        // Owner id from a map string: "player" = 1, "enemy" = 2, "pN"/"playerN"
        // or a bare number = N, anything else (e.g. "neutral") = 0.
        int teamFromString(const std::string& s) {
            if (s == "player") return model::TeamId::Player;
            if (s == "enemy")  return model::TeamId::Enemy;
            std::string digits = s;
            if (digits.rfind("player", 0) == 0) {
                digits = digits.substr(6);
            } else if (!digits.empty() && (digits[0] == 'p' || digits[0] == 'P')) {
                digits = digits.substr(1);
            }
            if (!digits.empty() &&
                std::all_of(digits.begin(), digits.end(),
                            [](unsigned char c) { return std::isdigit(c) != 0; })) {
                return std::stoi(digits);
            }
            return model::TeamId::Neutral;
        }

        // JSON "team" may be a string ("player", "p3") or an integer id.
        int teamFromJson(const json& e) {
            if (!e.contains("team")) return model::TeamId::Neutral;
            const auto& t = e["team"];
            if (t.is_number_integer()) return t.get<int>();
            if (t.is_string()) return teamFromString(t.get<std::string>());
            return model::TeamId::Neutral;
        }

        model::Vector2D readPos(const json& e) {
            return model::Vector2D {
                e.value("x", 0.0f),
                e.value("y", 0.0f)
            };
        }

        // Maps say "start_role" instead of a type for what every player begins with, whatever its
        // race. Older maps name the hall and the worker of the first race, which means the same.
        constexpr const char* kMainBuildingRole = "main_building";
        constexpr const char* kWorkerRole = "worker";

        std::string buildingFor(const std::string& type, const std::string& role) {
            return role == kMainBuildingRole ? "town_hall" : role.empty() ? type : role;
        }
        std::string unitFor(const std::string& type, const std::string& role) {
            return role.empty() ? type : role;
        }

        std::string toLower(std::string s) {
            std::transform(s.begin(), s.end(), s.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }

        // Tiled property lookup helpers (string / int with float fallback).
        std::string tmxPropString(const std::vector<tmx::Property>& props,
                                   const std::string& name, const std::string& def = {}) {
            for (const auto& p : props) {
                if (p.getName() == name && p.getType() == tmx::Property::Type::String) {
                    return p.getStringValue();
                }
            }
            return def;
        }

        int tmxPropInt(const std::vector<tmx::Property>& props,
                       const std::string& name, const int def) {
            for (const auto& p : props) {
                if (p.getName() != name) continue;
                if (p.getType() == tmx::Property::Type::Int)   return p.getIntValue();
                if (p.getType() == tmx::Property::Type::Float) return static_cast<int>(p.getFloatValue());
            }
            return def;
        }

        // The class of the tile in its tileset; empty for a tile without one.
        std::string tmxTileClass(const tmx::Map& map, const std::uint32_t gid) {
            for (const auto& tileset : map.getTilesets()) {
                if (gid == 0 || tileset.getTileCount() == 0 || !tileset.hasTile(gid)) continue;
                const auto* tile = tileset.getTile(gid);
                return tile ? tile->className : std::string {};
            }
            return {};
        }

        std::uint8_t themeOrFirst(const std::string& id) {
            if (const auto theme = data::DataRegistry::global().themeById(id)) return *theme;
            std::cerr << "[MapLoader] unknown terrain theme '" << id << "' (using the first one)\n";
            return 0;
        }

        // Which cells `length` units from `start` cover, first and one past the last. Whole units
        // only, so every machine blocks the same cells. Where they cover less than half of any, the one
        // with their middle.
        std::pair<int, int> cellsAlong(const int start, const int length, const int tile) {
            const auto nearestLine = [tile](const int at) { return (at + tile / 2 + tile * 1024) / tile - 1024; };
            const int first = nearestLine(start), last = nearestLine(start + length);
            if (last > first) return { first, last };
            const int middle = (start + length / 2 + tile * 1024) / tile - 1024;
            return { middle, middle + 1 };
        }

        // Blocks both sides of every line where high ground meets low ground, corners too. Two cells deep, the same
        // on all four sides, so a turned map stays the same. There is rock, not water.
        void raiseCliffs(MapData& m) {
            const auto cells = static_cast<std::size_t>(std::max(0, m.width)) * static_cast<std::size_t>(std::max(0, m.height));
            if (m.levels.size() != cells || std::ranges::count(m.levels, Level::Low) == static_cast<std::ptrdiff_t>(cells)) {
                m.levels.clear();
                return;
            }
            std::vector<std::uint8_t> blocked(cells, 0);
            const auto indexOf = [&m](const int x, const int y) {
                return static_cast<std::size_t>(y) * static_cast<std::size_t>(m.width) + static_cast<std::size_t>(x);
            };
            for (const auto& cell : m.blockedTiles) {
                if (cell.x >= 0 && cell.y >= 0 && cell.x < m.width && cell.y < m.height) blocked[indexOf(cell.x, cell.y)] = 1;
            }
            if (m.scenery.dry.empty()) m.scenery.dry.assign(cells, 0);
            for (int y = 0; y < m.height; ++y) {
                for (int x = 0; x < m.width; ++x) {
                    const Level own = m.levels[indexOf(x, y)];
                    if (own == Level::Ramp || blocked[indexOf(x, y)]) continue;
                    const Level other = own == Level::High ? Level::Low : Level::High;
                    bool edge = false;
                    for (int ny = std::max(0, y - 1); ny <= std::min(m.height - 1, y + 1); ++ny) {
                        for (int nx = std::max(0, x - 1); nx <= std::min(m.width - 1, x + 1); ++nx) {
                            edge = edge || m.levels[indexOf(nx, ny)] == other;
                        }
                    }
                    if (!edge) continue;
                    m.blockedTiles.push_back({ x, y });
                    m.scenery.dry[indexOf(x, y)] = 1;
                }
            }
        }

        std::optional<Level> levelNamed(const std::string& name) {
            if (name == "low") return Level::Low;
            if (name == "high") return Level::High;
            if (name == "ramp") return Level::Ramp;
            std::cerr << "[MapLoader] unknown level '" << name << "' (low, high or ramp)\n";
            return std::nullopt;
        }

        // Puts the props in the order in which they are drawn, and blocks the feet of the solid ones.
        void settleProps(MapData& m) {
            constexpr int kFootCell = 16;
            auto& scenery = m.scenery;
            std::ranges::stable_sort(scenery.props, {}, [](const Scenery::Prop& prop) { return prop.position.y; });
            const int tile = static_cast<int>(std::lround(m.tileSize));
            if (m.width <= 0 || m.height <= 0 || tile <= 0) return;

            const auto indexOf = [&m](const int x, const int y) {
                return static_cast<std::size_t>(y) * static_cast<std::size_t>(m.width) + static_cast<std::size_t>(x);
            };
            std::vector<std::uint8_t> blocked(indexOf(0, m.height), 0);
            for (const auto& cell : m.blockedTiles) {
                if (cell.x >= 0 && cell.y >= 0 && cell.x < m.width && cell.y < m.height) blocked[indexOf(cell.x, cell.y)] = 1;
            }
            for (const auto& prop : scenery.props) {
                const auto* data = data::DataRegistry::global().propById(prop.id);
                if (!data || !data->isSolid()) continue;
                const int wide = data->blocksWide * kFootCell, deep = data->blocksDeep * kFootCell;
                const auto [left, right] = cellsAlong(static_cast<int>(std::lround(prop.position.x)) - wide / 2, wide, tile);
                const auto [top, bottom] = cellsAlong(static_cast<int>(std::lround(prop.position.y)) - deep, deep, tile);
                for (int y = std::max(0, top); y < std::min(m.height, bottom); ++y) {
                    for (int x = std::max(0, left); x < std::min(m.width, right); ++x) {
                        if (blocked[indexOf(x, y)]) continue;
                        blocked[indexOf(x, y)] = 1;
                        m.blockedTiles.push_back({ x, y });
                        if (scenery.dry.empty()) scenery.dry.assign(blocked.size(), 0);
                        scenery.dry[indexOf(x, y)] = 1;
                    }
                }
            }
        }
    }

    // Loads a Tiled .tmx map via tmxlite. Object layers carry the entities
    // (class = building/unit/resource, with "kind"/"team" properties); any tile
    // layer whose name contains "collis" marks blocked tiles, and one named
    // "ground" says of what land each cell is, by the class of its tile. Tile objects are props if
    // the class of their tile names one. Map-level int
    // properties playerGold/playerMana/enemyGold/enemyMana seed the economy.
    MapData loadTmxMap(const std::string& path) {
        tmx::Map map;
        if (!map.load(path)) {
            std::cerr << "[MapLoader] cannot load TMX " << path
                      << " (using built-in default map)\n";
            return defaultMapData();
        }

        auto& registry = data::DataRegistry::global();
        MapData m;
        const auto tileCount = map.getTileCount();
        const auto tileSize = map.getTileSize();
        m.width = static_cast<int>(tileCount.x);
        m.height = static_cast<int>(tileCount.y);
        if (tileSize.x > 0) m.tileSize = static_cast<float>(tileSize.x);

        const auto& mapProps = map.getProperties();
        // playerGold/playerMana (id 1), enemyGold/enemyMana (id 2), pNGold/pNMana.
        const auto readTmxStart = [&](const int id, const std::string& prefix) {
            const MapData::StartResources defaults {};
            const int gold = tmxPropInt(mapProps, prefix + "Gold", -1);
            const int mana = tmxPropInt(mapProps, prefix + "Mana", -1);
            if (gold >= 0 || mana >= 0) {
                m.startResources[id] = MapData::StartResources {
                    gold >= 0 ? gold : defaults.gold,
                    mana >= 0 ? mana : defaults.mana
                };
            }
        };
        readTmxStart(model::TeamId::Player, "player");
        readTmxStart(model::TeamId::Enemy, "enemy");
        for (int id = 1; id <= 8; ++id) {
            readTmxStart(id, "p" + std::to_string(id));
        }

        for (const auto& layer : map.getLayers()) {
            if (layer->getType() == tmx::Layer::Type::Tile) {
                const auto name = toLower(layer->getName());
                if (name == "ground") {
                    const auto& tiles = layer->getLayerAs<tmx::TileLayer>().getTiles();
                    m.scenery.ground.assign(tiles.size(), 0);
                    std::map<std::uint32_t, std::uint8_t> themes;  // by tile, 0 for a cell left empty
                    themes[0] = 0;
                    for (std::size_t i = 0; i < tiles.size(); ++i) {
                        const auto known = themes.find(tiles[i].ID);
                        m.scenery.ground[i] = known != themes.end() ? known->second
                            : (themes[tiles[i].ID] = themeOrFirst(tmxTileClass(map, tiles[i].ID)));
                    }
                    continue;
                }
                if (name == "height") {
                    const auto& tiles = layer->getLayerAs<tmx::TileLayer>().getTiles();
                    m.levels.assign(tiles.size(), Level::Low);
                    for (std::size_t i = 0; i < tiles.size(); ++i) {
                        if (tiles[i].ID != 0) m.levels[i] = levelNamed(tmxTileClass(map, tiles[i].ID)).value_or(Level::Low);
                    }
                    continue;
                }
                // Only a dedicated collision layer blocks; other visual layers are ignored.
                if (name.find("collis") == std::string::npos) {
                    continue;
                }
                const auto& tiles = layer->getLayerAs<tmx::TileLayer>().getTiles();
                for (std::size_t i = 0; i < tiles.size() && m.width > 0; ++i) {
                    if (tiles[i].ID != 0) {
                        m.blockedTiles.push_back(path::GridPos{
                            static_cast<int>(i % static_cast<std::size_t>(m.width)),
                            static_cast<int>(i / static_cast<std::size_t>(m.width)) });
                    }
                }
            } else if (layer->getType() == tmx::Layer::Type::Object) {
                for (const auto& obj : layer->getLayerAs<tmx::ObjectGroup>().getObjects()) {
                    if (obj.getTileID() != 0) {
                        // A picture placed on the map. Tiled turns it around with the highest bit.
                        constexpr std::uint8_t kFlippedAcross = 8;
                        auto id = obj.getClass().empty() ? tmxTileClass(map, obj.getTileID()) : obj.getClass();
                        if (registry.propById(id)) {
                            m.scenery.props.push_back({ std::move(id), { obj.getPosition().x, obj.getPosition().y },
                                                        (obj.getFlipFlags() & kFlippedAcross) != 0 });
                        } else {
                            std::cerr << "[MapLoader] TMX unknown prop '" << id << "'\n";
                        }
                        continue;
                    }
                    const std::string cls = toLower(obj.getClass());
                    const auto& props = obj.getProperties();
                    const std::string kind = tmxPropString(props, "kind", obj.getName());
                    const std::string role = tmxPropString(props, "start_role");
                    const std::string team = tmxPropString(props, "team", "neutral");
                    const model::Vector2D pos { obj.getPosition().x, obj.getPosition().y };
                    if (cls == "building") {
                        const auto wanted = buildingFor(kind, role);
                        if (const auto* d = registry.buildingById(wanted)) {
                            m.buildings.push_back({ d->typeId, teamFromString(team), pos, wanted == "town_hall" });
                        } else {
                            std::cerr << "[MapLoader] TMX unknown building kind '" << wanted << "'\n";
                        }
                    } else if (cls == "unit") {
                        const auto wanted = unitFor(kind, role);
                        if (const auto* d = registry.unitById(wanted)) {
                            m.units.push_back({ d->typeId, teamFromString(team), pos, wanted == kWorkerRole });
                        } else {
                            std::cerr << "[MapLoader] TMX unknown unit kind '" << wanted << "'\n";
                        }
                    } else if (cls == "resource") {
                        if (const auto* d = registry.resourceById(kind)) {
                            m.resources.push_back({ d->resourceType, pos });
                        } else {
                            std::cerr << "[MapLoader] TMX unknown resource kind '" << kind << "'\n";
                        }
                    }
                    // Other classes (e.g. "start") are ignored for now.
                }
            }
        }

        raiseCliffs(m);
        settleProps(m);
        std::cout << "[MapLoader] loaded TMX " << path << " (" << m.width << "x" << m.height
                  << ", " << m.buildings.size() << " buildings, " << m.units.size()
                  << " units, " << m.resources.size() << " resources)" << std::endl;
        return m;
    }

    MapData defaultMapData() {
        MapData m;
        m.width = 32;
        m.height = 32;
        m.tileSize = 64.0f;

        const auto townHall = type::TypeId::intern("town_hall");
        const auto barracks = type::TypeId::intern("barracks");
        m.buildings = {
            { townHall, model::TeamId::Player, { 220.f, 220.f }, true },
            { barracks, model::TeamId::Player, { 500.f, 220.f } },
            { townHall, model::TeamId::Enemy,  { 1200.f, 760.f }, true },
            { barracks, model::TeamId::Enemy,  { 1480.f, 760.f } },
        };

        // One of each unit per team in a spaced row (110px columns).
        const type::TypeId row[] = {
            type::TypeId::intern("worker"), type::TypeId::intern("warrior"), type::TypeId::intern("archer")
        };
        float x = 240.f;
        for (const auto type : row) { m.units.push_back({ type, model::TeamId::Player, { x, 460.f }, type == row[0] }); x += 110.f; }
        x = 1200.f;
        for (const auto type : row) { m.units.push_back({ type, model::TeamId::Enemy, { x, 1000.f }, type == row[0] }); x += 110.f; }

        m.resources = {
            { model::ResourceNode::ResourceType::Gold, { 120.f, 620.f } },
            { model::ResourceNode::ResourceType::Mana, { 120.f, 760.f } },
        };
        return m;
    }

    MapData loadMap(const std::string& path) {
        // Tiled .tmx maps go through tmxlite; everything else is the native JSON
        // scenario format.
        if (path.size() >= 4 && toLower(path.substr(path.size() - 4)) == ".tmx") {
            return loadTmxMap(path);
        }

        std::ifstream in(path);
        if (!in) {
            std::cerr << "[MapLoader] cannot open " << path
                      << " (using built-in default map)\n";
            return defaultMapData();
        }

        json doc;
        try {
            in >> doc;
        } catch (const std::exception& e) {
            std::cerr << "[MapLoader] parse error in " << path << ": " << e.what()
                      << " (using built-in default map)\n";
            return defaultMapData();
        }

        auto& registry = data::DataRegistry::global();
        MapData m;
        m.width = doc.value("width", m.width);
        m.height = doc.value("height", m.height);
        m.tileSize = doc.value("tileSize", m.tileSize);

        // Keys are owner names/ids ("player", "enemy", "p3", "4").
        if (doc.contains("startResources") && doc["startResources"].is_object()) {
            for (const auto& [key, value] : doc["startResources"].items()) {
                const int id = teamFromString(key);
                if (id == model::TeamId::Neutral || !value.is_object()) continue;
                const MapData::StartResources defaults {};
                m.startResources[id] = MapData::StartResources {
                    value.value("gold", defaults.gold),
                    value.value("mana", defaults.mana)
                };
            }
        }

        for (const auto& e : doc.value("buildings", json::array())) {
            const auto wanted = buildingFor(e.value("type", std::string{}), e.value("start_role", std::string{}));
            const auto* data = registry.buildingById(wanted);
            if (!data) {
                std::cerr << "[MapLoader] unknown building '" << wanted << "'\n";
                continue;
            }
            m.buildings.push_back({ data->typeId, teamFromJson(e), readPos(e), wanted == "town_hall" });
        }

        for (const auto& e : doc.value("units", json::array())) {
            const auto wanted = unitFor(e.value("type", std::string{}), e.value("start_role", std::string{}));
            const auto* data = registry.unitById(wanted);
            if (!data) {
                std::cerr << "[MapLoader] unknown unit '" << wanted << "'\n";
                continue;
            }
            m.units.push_back({ data->typeId, teamFromJson(e), readPos(e), wanted == kWorkerRole });
        }

        for (const auto& e : doc.value("resources", json::array())) {
            const auto* data = registry.resourceById(e.value("type", std::string{}));
            if (!data) {
                std::cerr << "[MapLoader] unknown resource '" << e.value("type", std::string{}) << "'\n";
                continue;
            }
            m.resources.push_back({ data->resourceType, readPos(e) });
        }

        // The place for the rules of a scenario (docs/19 chapter 5). Nothing reads them yet, and a
        // map that counts on them must not play as if it had none without a word.
        if (!doc.value("triggers", json::array()).empty()) {
            std::cerr << "[MapLoader] " << path << " has triggers, which this version ignores\n";
        }

        for (const auto& e : doc.value("blockedTiles", json::array())) {
            // Each entry is a [x, y] tile coordinate pair.
            if (e.is_array() && e.size() == 2) {
                m.blockedTiles.push_back(path::GridPos{ e[0].get<int>(), e[1].get<int>() });
            }
        }

        // Rectangles of cells that are high or a ramp, later ones over earlier ones.
        if (const auto areas = doc.value("levels", json::array()); !areas.empty()) {
            m.levels.assign(static_cast<std::size_t>(std::max(0, m.width)) * std::max(0, m.height), Level::Low);
            for (const auto& e : areas) {
                const auto level = levelNamed(e.value("level", std::string{}));
                if (!level) continue;
                const int left = std::clamp(e.value("x", 0), 0, m.width), top = std::clamp(e.value("y", 0), 0, m.height);
                const int right = left + std::clamp(e.value("w", 0), 0, m.width - left);
                const int bottom = top + std::clamp(e.value("h", 0), 0, m.height - top);
                for (int y = top; y < bottom; ++y) {
                    std::fill_n(m.levels.begin() + static_cast<std::ptrdiff_t>(y) * m.width + left, right - left, *level);
                }
            }
        }

        // One theme for the whole map, then rectangles of cells with another, later ones over earlier ones.
        const auto areas = doc.value("ground", json::array());
        if (doc.contains("theme") || !areas.empty()) {
            const auto first = doc.contains("theme") ? themeOrFirst(doc.value("theme", std::string{})) : std::uint8_t { 0 };
            m.scenery.ground.assign(static_cast<std::size_t>(std::max(0, m.width)) * std::max(0, m.height), first);
            for (const auto& e : areas) {
                const auto theme = themeOrFirst(e.value("theme", std::string{}));
                const int left = std::clamp(e.value("x", 0), 0, m.width), top = std::clamp(e.value("y", 0), 0, m.height);
                const int right = left + std::clamp(e.value("w", 0), 0, m.width - left);
                const int bottom = top + std::clamp(e.value("h", 0), 0, m.height - top);
                for (int y = top; y < bottom; ++y) {
                    std::fill_n(m.scenery.ground.begin() + static_cast<std::ptrdiff_t>(y) * m.width + left, right - left, theme);
                }
            }
        }
        for (const auto& e : doc.value("decor", json::array())) {
            auto id = e.value("prop", std::string{});
            if (!registry.propById(id)) {
                std::cerr << "[MapLoader] unknown prop '" << id << "'\n";
                continue;
            }
            m.scenery.props.push_back({ std::move(id), readPos(e), e.value("flip", false) });
        }
        raiseCliffs(m);
        settleProps(m);

        std::cout << "[MapLoader] loaded map " << path << " (" << m.width << "x" << m.height
                  << ", " << m.buildings.size() << " buildings, " << m.units.size()
                  << " units, " << m.resources.size() << " resources)" << std::endl;
        return m;
    }

    MapData::StartResources MapData::startResourcesFor(const int playerId) const {
        const auto it = startResources.find(playerId);
        return it != startResources.end() ? it->second : StartResources {};
    }

    std::vector<int> MapData::playerIds() const {
        std::vector<int> ids { model::TeamId::Player, model::TeamId::Enemy };
        const auto add = [&ids](const int id) {
            if (id != model::TeamId::Neutral &&
                std::find(ids.begin(), ids.end(), id) == ids.end()) {
                ids.push_back(id);
            }
        };
        for (const auto& [id, start] : startResources) add(id);
        for (const auto& b : buildings) add(b.teamId);
        for (const auto& u : units) add(u.teamId);
        std::sort(ids.begin(), ids.end());
        return ids;
    }
}
