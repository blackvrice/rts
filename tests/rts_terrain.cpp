// The kinds of land and the props: what data/terrain.json has, what a map says about them, what they
// block, and what of them reaches the renderer.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include <process.h>

#include <nlohmann/json.hpp>

#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/MapData.hpp"
#include "core/map/MapList.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameUIManager.hpp"

namespace {
    namespace fs = std::filesystem;
    namespace render = rts::core::render;
    using nlohmann::json;
    using rts::core::data::DataRegistry;
    using rts::core::map::loadMap;
    using rts::core::map::MapData;

    const std::string kData = rts::core::data::DataRoot;
    fs::path g_dir;
    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_terrain] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::string written(const std::string& name, const std::string& text) {
        std::ofstream(g_dir / name) << text;
        return (g_dir / name).string();
    }

    std::uint8_t theme(const std::string& id) { return DataRegistry::global().themeById(id).value_or(255); }

    std::uint8_t groundAt(const MapData& map, const int x, const int y) {
        return map.scenery.ground.at(static_cast<std::size_t>(y) * map.width + x);
    }

    std::set<std::pair<int, int>> blockedCells(const MapData& map) {
        std::set<std::pair<int, int>> cells;
        for (const auto& cell : map.blockedTiles) cells.emplace(cell.x, cell.y);
        return cells;
    }

    void testTheData() {
        const auto& registry = DataRegistry::global();
        expect(registry.themes().size() == 8 && registry.themes().front().id == "meadow", "eight lands, the meadow first");
        const auto there = [](const std::string& texture) { return fs::is_regular_file(fs::path(kData) / texture.substr(3)); };
        for (const auto& each : registry.themes()) {
            expect(there(each.ground) && there(each.liquid) && there(each.shore), "the pictures of " + each.id);
            expect(each.id == "meadow" ? each.edges.empty() : there(each.edges), "the edges of " + each.id);
            expect(std::ranges::count(registry.props(), each.id, &rts::core::data::PropData::theme) >= 4, "props for " + each.id);
        }
        for (const auto& prop : registry.props()) expect(there(prop.texture), "the picture of " + prop.id);
        expect(!registry.propById("nothing") && !registry.themeById("nothing"), "unknown names are none");
    }

    void testJson() {
        const auto map = loadMap(written("lands.json", R"({ "width": 20, "height": 10, "tileSize": 16, "theme": "snow",
            "ground": [ { "theme": "ember", "x": 2, "y": 3, "w": 4, "h": 2 }, { "theme": "sand", "x": 5, "y": 4, "w": 99, "h": 1 },
                        { "theme": "cheese", "x": 0, "y": 9, "w": 1, "h": 1 } ],
            "blockedTiles": [ [10, 5] ],
            "decor": [ { "prop": "boulder", "x": 176, "y": 112 }, { "prop": "flowers", "x": 40, "y": 40, "flip": true },
                       { "prop": "unheard_of", "x": 40, "y": 40 } ] })"));
        expect(groundAt(map, 0, 0) == theme("snow") && groundAt(map, 2, 3) == theme("ember") && groundAt(map, 6, 3) == theme("snow"),
               "one land for all, and others in rectangles");
        expect(groundAt(map, 5, 4) == theme("sand") && groundAt(map, 19, 4) == theme("sand") && groundAt(map, 0, 5) == theme("snow"),
               "later ones lie over earlier ones and end with the map");
        expect(groundAt(map, 0, 9) == 0, "an unknown land is the first one");
        const auto& props = map.scenery.props;
        expect(props.size() == 2 && props[0].id == "flowers" && props[0].flipped && props[1].id == "boulder",
               "known props, from the far end to the near one");
        // The boulder is 4 cells wide and 2 deep, with the middle of its lower edge at the corner (11, 7).
        const std::set<std::pair<int, int>> feet { { 9, 5 }, { 10, 5 }, { 11, 5 }, { 12, 5 }, { 9, 6 }, { 10, 6 }, { 11, 6 }, { 12, 6 } };
        expect(blockedCells(map) == feet && map.blockedTiles.size() == 8, "the boulder blocks its foot, the flowers nothing");
        expect(map.scenery.dry.at(6 * 20 + 9) == 1 && map.scenery.dry.at(5 * 20 + 10) == 0, "the cell with water keeps it");

        const auto plain = loadMap(kData + "/maps/skirmish.json");
        expect(plain.scenery.ground.empty() && plain.scenery.props.empty() && plain.scenery.dry.empty(), "older maps say nothing of it");

        const auto wide = loadMap(written("wide.json", R"({ "width": 8, "height": 8, "tileSize": 64,
            "decor": [ { "prop": "oak", "x": 224, "y": 256 }, { "prop": "oak", "x": 0, "y": 0 } ] })"));
        expect(blockedCells(wide) == std::set<std::pair<int, int>> { { 3, 3 } }, "a small foot takes one large cell");
    }

    void testTiled() {
        const auto tilesets = fs::path(kData) / "maps" / "tilesets";
        fs::create_directories(g_dir / "tilesets");
        for (const auto* name : { "ground.tsx", "props.tsx", "collision.tsx" }) {
            fs::copy_file(tilesets / name, g_dir / "tilesets" / name, fs::copy_options::overwrite_existing);
        }
        // Tile 256 of ground.png is the first one of its second row of lands: the grave comes first there.
        const auto map = loadMap(written("tiled.tmx", R"(<?xml version="1.0" encoding="UTF-8"?>
<map version="1.10" orientation="orthogonal" renderorder="right-down" width="4" height="3" tilewidth="16" tileheight="16" infinite="0">
 <tileset firstgid="1" source="tilesets/ground.tsx"/>
 <tileset firstgid="513" source="tilesets/collision.tsx"/>
 <tileset firstgid="514" source="tilesets/props.tsx"/>
 <layer id="1" name="ground" width="4" height="3"><data encoding="csv">1,9,17,25,257,265,273,281,0,8,16,289</data></layer>
 <layer id="2" name="collision" width="4" height="3"><data encoding="csv">0,0,0,513,0,0,0,0,0,0,0,0</data></layer>
 <objectgroup id="3" name="decor">
  <object id="1" gid="2147484162" x="32" y="48" width="98" height="116"/>
  <object id="2" gid="517" x="20" y="20" width="38" height="38"/>
 </objectgroup>
</map>)"));
        const std::vector<std::string> lands { "meadow", "rock", "glade", "swamp", "grave", "ember", "snow", "sand", "meadow", "meadow", "rock" };
        for (std::size_t i = 0; i < lands.size(); ++i) {
            expect(map.scenery.ground.at(i) == theme(lands[i]), "cell " + std::to_string(i) + " is " + lands[i]);
        }
        const auto& props = map.scenery.props;
        expect(props.size() == 2 && props[0].id == "flowers" && !props[0].flipped && props[1].id == "oak" && props[1].flipped &&
               props[1].position.x == 32.0f && props[1].position.y == 48.0f, "tile objects are props, turned around too");
        expect(blockedCells(map) == std::set<std::pair<int, int>> { { 3, 0 }, { 1, 2 }, { 2, 2 }, { 3, 2 } }, "water and the foot of the oak");
    }

    // The palettes are written from terrain.json, and a map keeps only numbers of tiles.
    void testPalettes() {
        std::ifstream in(fs::path(kData) / "maps" / "tilesets" / "props.tsx");
        const std::string text { std::istreambuf_iterator<char>(in), {} };
        std::size_t at = 0;
        for (const auto& prop : DataRegistry::global().props()) {
            const auto found = text.find("type=\"" + prop.id + "\"", at);
            expect(found != std::string::npos, "the palette has " + prop.id + " in its place");
            const auto size = "width=\"" + std::to_string(static_cast<int>(prop.w)) + "\" height=\"" + std::to_string(static_cast<int>(prop.h)) + "\"";
            expect(found != std::string::npos && text.find(size, found) - found < 80, "with the size of " + prop.id);
            if (found != std::string::npos) at = found;
        }
    }

    void testRealms() {
        const auto map = loadMap(kData + "/maps/realms.tmx");
        const std::set<std::uint8_t> lands(map.scenery.ground.begin(), map.scenery.ground.end());
        std::set<std::string> kinds;
        for (const auto& prop : map.scenery.props) kinds.insert(prop.id);
        expect(lands.size() == DataRegistry::global().themes().size() && kinds.size() > 35, "the example has every land and nearly every prop");
        const auto blocked = blockedCells(map);
        expect(blocked.size() == map.blockedTiles.size() && std::ranges::all_of(blocked, [&](const auto& cell) {
            return blocked.contains({ map.width - 1 - cell.first, map.height - 1 - cell.second });
        }), "and is as hard to cross for both players");
        expect(map.buildings.size() == 2 && map.units.size() == 8, "with a start for two");
        const auto empty = loadMap(kData + "/maps/template.tmx");
        expect(empty.buildings.size() == 2 && !empty.resources.empty() && empty.scenery.ground.size() == 128u * 128u, "the template too");
    }

    struct Match {
        rts::core::command::LogicCommandBus bus;
        rts::core::command::LogicCommandRouter router;
        rts::core::world::GameWorld world;
        rts::core::manager::GameLogicManager logic;
        rts::core::command::UICommandRouter uiRouter;
        render::RenderQueue queue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui { uiRouter, bus, queue, world, camera };

        explicit Match(const std::string& map) : logic(bus, router, world, [&] {
            rts::core::app::MatchConfig config;
            config.recordReplay = false;
            config.mapPath = map;
            return config;
        }()) {}

        std::vector<render::RenderCommand> frame() {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            return queue.commands();
        }
    };

    const render::DrawSprite* pictureOf(const std::vector<render::RenderCommand>& frame, const std::string& prop, int* zOrder = nullptr) {
        for (const auto& command : frame) {
            const auto* sprite = std::get_if<render::DrawSprite>(&command.data);
            if (!sprite || !sprite->texturePath.ends_with("/" + prop + ".png")) continue;
            if (zOrder) *zOrder = command.zOrder;
            return sprite;
        }
        return nullptr;
    }

    json scene() {
        return { { "width", 128 }, { "height", 128 }, { "tileSize", 16 },
                 { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 800 }, { "y", 800 } },
                                  { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 1900 }, { "y", 1900 } } } } };
    }

    void testPictures() {
        auto map = scene();
        map["theme"] = "ember";
        map["blockedTiles"] = { { 60, 60 } };
        map["units"] = { { { "type", "warrior" }, { "team", "player" }, { "x", 500 }, { "y", 560 } },
                         { { "type", "warrior" }, { "team", "player" }, { "x", 700 }, { "y", 620 } } };
        map["decor"] = { { { "prop", "oak" }, { "x", 496 }, { "y", 608 } }, { { "prop", "pine" }, { "x", 704 }, { "y", 608 } },
                         { { "prop", "crypt" }, { "x", 800 }, { "y", 752 } }, { { "prop", "ferns" }, { "x", 600 }, { "y", 600 } },
                         { { "prop", "cactus" }, { "x", 800 }, { "y", 300 } }, { { "prop", "palm" }, { "x", 1950 }, { "y", 1000 } } };
        Match match(written("scene.json", map.dump()));
        match.camera.setViewportSize({ 1300.0f, 1000.0f });
        const auto frame = match.frame();
        const render::TerrainGrid* grid = nullptr;
        for (const auto& command : frame) {
            if (const auto* terrain = std::get_if<render::DrawTerrain>(&command.data)) grid = terrain->grid.get();
        }
        expect(grid && grid->themeAt(5, 5) == theme("ember") && grid->themeAt(-3, 500) == theme("ember"), "the land reaches the renderer");
        expect(grid && grid->isBlocked(60, 60) && !grid->isBlocked(30, 37) && std::as_const(match.world).isTileBlocked(30, 37),
               "under a tree is land, though nobody can walk there");

        int oakZ = 0, pineZ = 0, cryptZ = 0, fernsZ = 0;
        const auto *oak = pictureOf(frame, "oak", &oakZ), *pine = pictureOf(frame, "pine", &pineZ);
        const auto *crypt = pictureOf(frame, "crypt", &cryptZ), *ferns = pictureOf(frame, "ferns", &fernsZ);
        if (!oak || !pine || !crypt || !ferns) {
            expect(false, "the props are drawn");
            return;
        }
        expect(oak->y + oak->h == 608.0f && oak->x + oak->w * 0.5f == 496.0f, "a prop stands on its place");
        expect(oak->opacity < 1.0f && pine->opacity == 1.0f, "a tree shows who is behind it, not who is in front");
        expect(cryptZ < 5 && fernsZ < 0 && oakZ == 10 && pineZ == 10, "a building in front covers a prop, and ferns lie on the ground");
        expect(!pictureOf(frame, "palm"), "what is out of view is not drawn");
        int cactusZ = 0;
        pictureOf(frame, "cactus", &cactusZ);
        expect(cactusZ == 10, "a building far below covers no prop");

        // The order of what stands among the units goes by the place of the feet.
        std::vector<float> feet;
        for (const auto& command : frame) {
            if (command.layer == render::RenderLayer::World && command.zOrder == 10) feet.push_back(command.depth);
        }
        expect(feet.size() >= 4 && std::ranges::is_sorted(feet), "from the far ones to the near ones");
    }

    void testUnseenEnemies() {
        auto map = scene();
        map["units"] = { { { "type", "warrior" }, { "team", "enemy" }, { "x", 1700 }, { "y", 560 } } };
        map["decor"] = { { { "prop", "oak" }, { "x", 1696 }, { "y", 608 } } };
        Match match(written("fog.json", map.dump()));
        match.camera.setViewportSize({ 2000.0f, 1000.0f });
        for (int i = 0; i < 3; ++i) match.logic.tick(rts::core::sim::kFixedDeltaSeconds);
        const auto frame = match.frame();
        const auto* oak = pictureOf(frame, "oak");
        expect(oak && oak->opacity == 1.0f, "a tree does not give away an enemy in the fog");
    }

    // Only what blocks the way is part of the match.
    void testTheMatchStaysTheSame() {
        auto map = scene();
        const auto hashOf = [&](const std::string& name) {
            Match match(written(name, map.dump()));
            for (int i = 0; i < 60; ++i) match.logic.tick(rts::core::sim::kFixedDeltaSeconds);
            return std::as_const(match.world).worldHash();
        };
        const auto bare = hashOf("bare.json");
        map["theme"] = "snow";
        map["decor"] = { { { "prop", "flowers" }, { "x", 600 }, { "y", 600 } } };
        expect(hashOf("dressed.json") == bare, "another land and flowers change nothing in the match");
    }
}

int main() {
    g_dir = fs::temp_directory_path() / ("rts_terrain_" + std::to_string(_getpid()));
    fs::create_directories(g_dir);
    if (!DataRegistry::global().loadFromDirectory(kData)) {
        std::cerr << "[rts_terrain] FAIL: the game data does not load\n";
        return 1;
    }
    testTheData();
    testJson();
    testTiled();
    testPalettes();
    testRealms();
    testPictures();
    testUnseenEnemies();
    testTheMatchStaysTheSame();

    std::error_code ec;
    fs::remove_all(g_dir, ec);
    if (g_failures != 0) {
        std::cerr << "[rts_terrain] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_terrain] all checks passed\n";
    return 0;
}
