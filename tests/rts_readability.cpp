// tests/rts_readability.cpp
//
// How large things are on the screen: buildings and resources by data/visual_scale.json, the HUD by
// core/ui/HudMetrics.hpp. And that nothing of it reaches the rules.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/app/UserSettings.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/ui/HudMetrics.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/viewmodel/ResourceNodeViewModel.hpp"
#include "game/game/GameMenu.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/game/HiddenUnits.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using json = nlohmann::json;
    using rts::core::data::DataRegistry;
    using rts::core::data::SpriteClip;
    using rts::core::model::Building;
    using rts::core::model::Rect;
    using rts::core::model::ResourceNode;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::SimHarness;
    namespace command = rts::core::command;
    namespace queries = rts::core::manager::queries;
    namespace render = rts::core::render;
    namespace TeamId = rts::core::model::TeamId;
    namespace ui = rts::core::ui;
    namespace fs = std::filesystem;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_readability] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    bool near(const float a, const float b, const float by = 0.01f) { return std::abs(a - b) <= by; }

    json read(const fs::path& path) {
        std::ifstream in { path };
        return json::parse(in);
    }
    const fs::path kData { rts::core::data::DataRoot };

    // All of data/ with another visual_scale.json, or without one.
    bool loadWith(const std::optional<json>& scales) {
        const auto folder = fs::temp_directory_path() / "rts_readability_data";
        std::error_code ec;
        fs::remove_all(folder, ec);
        fs::copy(kData, folder, fs::copy_options::recursive);
        fs::remove(folder / "visual_scale.json");
        if (scales) std::ofstream { folder / "visual_scale.json" } << scales->dump();
        const bool ok = DataRegistry::global().loadFromDirectory(folder.string());
        fs::remove_all(folder, ec);
        return ok;
    }

    // ── Sizes from the data ──

    void testScaling() {
        SpriteClip clip { .displayW = 160.0f, .displayH = 120.0f, .anchorX = 80.0f, .anchorY = 90.0f, .shadowW = 40.0f };
        const auto large = clip.scaledTo(1.7f);
        expect(near(large.displayW, 272.0f) && near(large.displayH, 204.0f), "width and height grow alike");
        expect(near(large.anchorX, 136.0f) && near(large.anchorY, 153.0f) && near(large.shadowW, 68.0f), "so do the anchor and the shadow");
        expect(near(large.anchorY / large.displayH, clip.anchorY / clip.displayH), "it stands on the same row of the picture");
        const auto twice = large.scaledTo(1.7f);
        expect(near(twice.displayW, large.displayW) && near(twice.anchorY, large.anchorY), "twice is the same as once");
        expect(near(large.originalW(), 160.0f) && near(large.originalH(), 120.0f), "the original size is still known");
        expect(near(large.scaledTo(1.0f).displayW, 160.0f), "and comes back");
    }

    void testTheData() {
        const auto& registry = DataRegistry::global();
        const auto file = read(kData / "visual_scale.json"), sprites = read(kData / "animations.json");
        std::set<std::string> listed;
        for (const auto& [id, entry] : file["buildings"].items()) listed.insert(id);

        const auto original = [&](const std::string& key) { return sprites["sprites"][key]; };
        const auto check = [&](const std::string& key, const float scale) {
            const auto* clip = registry.sprite(key);
            const auto before = original(key);
            expect(clip && before.is_object(), key + " has a picture");
            if (!clip || !before.is_object()) return;
            expect(near(clip->visualScale, scale) && near(clip->displayW, before["displayW"].get<float>() * scale) &&
                   near(clip->displayH, before["displayH"].get<float>() * scale) &&
                   near(clip->anchorX, before["anchorX"].get<float>() * scale) &&
                   near(clip->anchorY, before["anchorY"].get<float>() * scale), key + " is as large as its category says, once");
            expect(clip->sourceW == before.value("sourceW", 0) && clip->sourceH == before.value("sourceH", 0) &&
                   clip->sourceX == before.value("sourceX", 0) && clip->sourceY == before.value("sourceY", 0),
                   key + " still shows the same part of its texture");
        };
        // An own scale would be taken over the category's, but nothing here needs one yet.
        const auto scaleOf = [&](const json& entry) {
            return entry.is_string() ? file["categories"][entry.get<std::string>()].get<float>() : entry["scale"].get<float>();
        };
        for (const auto& race : registry.races()) {
            for (const auto type : race.buildings) {
                const std::string id { type.str() };
                expect(listed.contains(id), id + " has a category");
                if (!listed.contains(id)) continue;
                const float scale = scaleOf(file["buildings"][id]);
                for (const std::string team : { "blue", "red" }) {
                    check("building." + id + "." + team, scale);
                    for (const std::string stage : { "site.", "ruin." }) {
                        const auto* own = registry.sprite(stage + id + "." + team);
                        expect(own && near(own->visualScale, scale), stage + id + " is as large as the building");
                    }
                }
                if (registry.buildingOrDefault(type).isMainBuilding) expect(near(scale, 1.7f), id + " is a hall");
            }
        }
        for (int stage = 1; stage <= 6; ++stage) check("resource.gold." + std::to_string(stage), 1.6f);
        check("resource.mana", 1.5f);
        // The bottom of every pile is on the same line, or it would jump when it shrinks.
        const auto* full = registry.sprite("resource.gold.6");
        for (int stage = 1; stage <= 5; ++stage) {
            const auto* clip = registry.sprite("resource.gold." + std::to_string(stage));
            expect(near(clip->displayH - clip->anchorY, full->displayH - full->anchorY) &&
                   near(clip->displayW * 0.5f - clip->anchorX, full->displayW * 0.5f - full->anchorX), "all piles of gold stand on one spot");
        }
        // Units stay as they are.
        for (const auto& [key, clip] : sprites["sprites"].items()) {
            if (!key.starts_with("unit.")) continue;
            const auto* unit = registry.sprite(key);
            expect(unit && unit->visualScale == 1.0f && near(unit->displayW, clip.value("displayW", unit->displayW)), key + " keeps its size");
        }
    }

    // What the simulation takes for the picture is as large as the picture.
    void testClickBoxes() {
        const auto& registry = DataRegistry::global();
        const auto same = [&](const rts::core::data::ClickBox& box, const SpriteClip& clip, const std::string& name) {
            expect(near(box.above, clip.anchorY, 1.0f) && near(box.below, clip.displayH - clip.anchorY, 1.0f) &&
                   near(box.halfWidth, std::max(clip.anchorX, clip.displayW - clip.anchorX), 1.0f),
                   name + ": clickBox in the data and the picture differ: " + std::to_string(box.halfWidth) + " " +
                   std::to_string(box.above) + " " + std::to_string(box.below) + " for " + std::to_string(clip.anchorX) + " " +
                   std::to_string(clip.anchorY) + " " + std::to_string(clip.displayH - clip.anchorY));
        };
        for (const auto& race : registry.races()) {
            for (const auto type : race.buildings) {
                const std::string id { type.str() };
                same(registry.buildingOrDefault(type).clickBox, *registry.sprite("building." + id + ".blue"), id);
            }
        }
        same(registry.resource(ResourceNode::ResourceType::Gold).clickBox, *registry.sprite("resource.gold.6"), "gold");
        same(registry.resource(ResourceNode::ResourceType::Mana).clickBox, *registry.sprite("resource.mana"), "mana");
    }

    void testOtherData() {
        const auto& registry = DataRegistry::global();
        const auto width = [&](const char* key) { return registry.sprite(key)->displayW; };
        const char* hall = "building.human_capital.blue";
        const float before = read(kData / "animations.json")["sprites"][hall]["displayW"].get<float>();

        expect(loadWith(std::nullopt) && near(width(hall), before), "without the file everything has its old size");
        expect(registry.sprite("site.human_capital.blue"), "and still has a site of its own");
        expect(loadWith(json { { "categories", { { "main", 1.5 } } }, { "buildings", { { "human_capital", "main" } } } }) &&
               near(width(hall), before * 1.5f) && near(width("building.human_quarters.blue") / registry.sprite("building.human_quarters.blue")->originalW(), 1.0f),
               "a building without an entry keeps its size");
        expect(loadWith(json { { "categories", { { "main", 1.5 } } },
                               { "buildings", { { "human_capital", { { "category", "main" }, { "scale", 2.0 } } } } } }) &&
               near(width(hall), before * 2.0f), "a scale of its own goes before the category");
        for (const json bad : { json(0), json(-2), json(9.0), json("large"), json(nullptr) }) {
            expect(!loadWith(json { { "buildings", { { "human_capital", { { "scale", bad } } } } } }) && near(width(hall), before),
                   "a scale of " + bad.dump() + " is refused, and the old size stays");
        }
        expect(!loadWith(json { { "buildings", { { "human_capital", "palace" } } } }), "an unknown category is told");
        expect(!loadWith(json { { "categories", { { "main", 1.5 } } }, { "buildings", { { "castle_in_the_air", "main" } } } }), "so is an unknown building");

        // Loading again must not make anything larger.
        for (int i = 0; i < 2; ++i) expect(DataRegistry::global().loadFromDirectory(kData.string()), "the game's own data loads");
        expect(near(width(hall), before * 1.7f), "loaded twice, enlarged once");
    }

    // ── The match ──

    struct Scene {
        SimHarness sim { std::string { RTS_TEST_DATA_DIR } + "/maps/sim_economy.json" };
        render::RenderQueue queue;
        command::UICommandRouter router;
        command::LogicCommandBus bus;
        rts::core::manager::CameraManager camera;

        Scene() { camera.setViewportSize({ 1920.0f, 1080.0f }); }

        std::shared_ptr<Building> build(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto building = std::make_shared<Building>(rts::test::buildingId(id), at, team);
            sim.world().addElement(building);
            return building;
        }
        std::shared_ptr<Unit> unit(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto unit = std::make_shared<Unit>(rts::test::unitId(id));
            unit->setPosition(at);
            unit->setTeamId(team);
            sim.world().addElement(unit);
            return unit;
        }
        auto clicked(const Vector2D& at) {
            const auto lock = sim.world().acquireReadLock();
            return queries::clickedElement(sim.world(), at);
        }
    };

    void testClicks() {
        Scene scene;
        const auto hall = scene.build("human_capital", { 1000.0f, 1000.0f });
        const auto* clip = DataRegistry::global().sprite("building.human_capital.blue");
        const float left = 1000.0f - clip->anchorX, top = 1000.0f - clip->anchorY;
        expect(scene.clicked({ 1000.0f, top + 30.0f }) == hall && scene.clicked({ left + 24.0f, 1000.0f }) == hall &&
               scene.clicked({ left + clip->displayW - 24.0f, 1000.0f }) == hall, "all of the enlarged hall can be clicked");
        expect(!scene.clicked({ left - 12.0f, 1000.0f }) && !scene.clicked({ 1000.0f, top - 12.0f }) &&
               !scene.clicked({ left + 2.0f, top + 2.0f }), "but not beside it, nor in the empty corner of its picture");

        // Friend and foe in front of it.
        const auto own = scene.unit("human_recruit", { 1060.0f, 1024.0f });
        const auto foe = scene.unit("orc_grunt", { 940.0f, 1024.0f }, TeamId::Enemy);
        expect(scene.clicked({ 1060.0f, 990.0f }) == own, "a unit in front of the hall can be chosen");
        expect(scene.clicked({ 940.0f, 975.0f }) == foe, "and an enemy in front of it attacked");
        expect(scene.clicked({ 1000.0f, 930.0f }) == hall, "between them it is the hall");

        // Two piles side by side.
        std::vector<std::shared_ptr<ResourceNode>> gold;
        {
            const auto lock = scene.sim.world().acquireWriteLock();
            for (const float x : { 400.0f, 480.0f }) {
                gold.push_back(std::make_shared<ResourceNode>(Vector2D { x, 1400.0f }, ResourceNode::ResourceType::Gold, 1500));
                scene.sim.world().addElement(gold.back());
            }
        }
        expect(scene.clicked({ 402.0f, 1350.0f }) == gold[0] && scene.clicked({ 478.0f, 1350.0f }) == gold[1] &&
               scene.clicked({ 430.0f, 1380.0f }) == gold[0] && scene.clicked({ 450.0f, 1380.0f }) == gold[1],
               "of two piles the nearer one is meant, up to its top");
    }

    // The same orders with and without larger pictures lead to the same world, but for where a click may land.
    void testTheRulesDoNotKnow() {
        const auto play = [] {
            Scene scene;
            const auto hall = scene.build("human_muster", { 1200.0f, 1200.0f });
            const auto units = [&] {
                const auto lock = scene.sim.world().acquireReadLock();
                return scene.sim.units(TeamId::Player, rts::test::unitId("human_recruit"));
            };
            scene.unit("human_recruit", { 900.0f, 1190.0f });
            scene.sim.select(units().front()->entityId());
            scene.sim.send(command::MoveCommand({ 1500.0f, 1190.0f }));
            scene.sim.tick(200);
            const auto lock = scene.sim.world().acquireReadLock();
            return scene.sim.world().worldHash();
        };
        const auto large = play();
        expect(loadWith(std::nullopt), "the old sizes load");
        const auto small = play();
        expect(DataRegistry::global().loadFromDirectory(kData.string()), "the game's own data loads again");
        expect(large == small && large == play(), "the size of the pictures changes nothing in the world");
    }

    std::vector<render::DrawSprite> spritesOf(const render::RenderQueue& queue, const int zOrder) {
        std::vector<render::DrawSprite> found;
        for (const auto& item : queue.commands()) {
            if (const auto* sprite = std::get_if<render::DrawSprite>(&item.data); sprite && item.zOrder == zOrder) found.push_back(*sprite);
        }
        return found;
    }

    void testThePreview() {
        Scene scene;
        rts::core::manager::GameUIManager manager(scene.router, scene.bus, scene.queue, scene.sim.world(), scene.camera);
        const auto worker = scene.unit("human_citizen", { 700.0f, 500.0f });
        scene.sim.select(worker->entityId());
        for (const char* id : { "human_capital", "human_quarters", "human_muster", "human_watchtower" }) {
            if (!DataRegistry::global().building(rts::test::buildingId(id))) continue;
            scene.router.dispatch(command::BuildMenuSelectCommand(rts::test::buildingId(id)));
            scene.router.dispatch(command::MouseMoveCommand({ 700.0f, 500.0f }));
            manager.syncWithWorld();
            manager.render();
            const auto ghosts = spritesOf(scene.queue, 49);
            std::optional<Rect> tiles;
            for (const auto& item : scene.queue.commands()) {
                if (const auto* rect = std::get_if<render::DrawRect>(&item.data); rect && item.zOrder == 50) tiles = rect->rect;
            }
            expect(ghosts.size() == 1 && tiles, std::string { id } + " is shown where it is to stand");
            if (ghosts.size() != 1 || !tiles) continue;

            const Vector2D center { (tiles->left() + tiles->right()) * 0.5f, (tiles->top() + tiles->bottom()) * 0.5f };
            const auto building = std::make_shared<Building>(rts::test::buildingId(id), center, TeamId::Player);
            render::RenderQueue drawn;
            rts::core::viewmodel::BuildingViewModel(building).buildRenderCommands(drawn);
            const auto done = spritesOf(drawn, 10);
            expect(done.size() == 1 && ghosts[0].texturePath == done[0].texturePath && near(ghosts[0].x, done[0].x, 1.0f) &&
                   near(ghosts[0].y, done[0].y, 1.0f) && near(ghosts[0].w, done[0].w) && near(ghosts[0].h, done[0].h),
                   std::string { id } + " will stand exactly where and as large as it was shown");
            const float tile = scene.sim.world().gridTransform().tileSize;
            const auto& type = DataRegistry::global().buildingOrDefault(rts::test::buildingId(id));
            expect(near(tiles->width(), tile * static_cast<float>(type.footprintWidth)), "the ground it takes is not enlarged");
        }
    }

    // Bars and numbers lie over the real top of the picture.
    void testMarksFollowThePicture() {
        for (const char* id : { "human_capital", "human_quarters", "human_muster" }) {
            const auto building = std::make_shared<Building>(rts::test::buildingId(id), Vector2D { 500.0f, 500.0f }, TeamId::Player);
            building->setSelected(true);
            render::RenderQueue queue;
            rts::core::viewmodel::BuildingViewModel(building).buildRenderCommands(queue);
            const auto picture = spritesOf(queue, 10).front();
            float lowest = 0.0f;
            for (const auto& item : queue.commands()) {
                if (const auto* rect = std::get_if<render::DrawRect>(&item.data); rect && item.zOrder >= 12) lowest = std::max(lowest, rect->rect.bottom());
            }
            expect(lowest > 0.0f && lowest <= picture.y && lowest > picture.y - 40.0f, std::string { id } + ": the health is just over the roof");
        }
        float before = 0.0f;
        for (const int left : { 1500, 700, 60 }) {
            const auto gold = std::make_shared<ResourceNode>(Vector2D { 500.0f, 500.0f }, ResourceNode::ResourceType::Gold, 1500);
            gold->setRemaining(left);
            render::RenderQueue queue;
            rts::core::viewmodel::ResourceNodeViewModel(gold).buildRenderCommands(queue);
            for (const auto& item : queue.commands()) {
                const auto* text = std::get_if<render::DrawText>(&item.data);
                if (!text) continue;
                expect(text->pos.y + static_cast<float>(text->size) < spritesOf(queue, 10).front().y, "the number is over the gold");
                expect(before == 0.0f || before == text->pos.y, "and stays there while the gold shrinks");
                before = text->pos.y;
            }
        }
        expect(before > 0.0f, "gold has a number");
    }

    void testWhoStandsBehind() {
        {
            Scene scene;
            const auto hall = scene.build("human_capital", { 500.0f, 500.0f });
            scene.sim.tick();
            render::RenderQueue queue;
            rts::core::viewmodel::BuildingViewModel(hall).buildRenderCommands(queue);
            for (const auto& item : queue.commands()) {
                if (item.zOrder != 10) continue;
                expect(item.depth > 500.0f && near(item.depth, 500.0f + hall->bodyHalfExtents().y.toFloat(), 1.0f),
                       "a hall covers whoever is not in front of the ground it takes up");
            }
        }
        const auto frame = [](const float feet, const float middle, const bool selected, const bool withUnit = true) {
            render::RenderQueue queue;
            queue.emplace(render::RenderLayer::World, 10, render::DrawSprite {
                .x = 400.0f, .y = 300.0f, .w = 270.0f, .h = 200.0f, .texturePath = "hall", .role = render::SpriteRole::Structure }, 460.0f);
            if (withUnit) {
                render::DrawSprite unit { .x = middle - 64.0f, .y = feet - 110.0f, .w = 128.0f, .h = 128.0f, .texturePath = "unit",
                                          .role = render::SpriteRole::Unit };
                unit.showInHud = selected;
                queue.emplace(render::RenderLayer::World, 10, unit, feet);
            }
            rts::core::manager::showHiddenUnits(queue, { { 0.0f, 0.0f }, { 1920.0f, 1080.0f } });
            queue.sort();
            return queue;
        };
        const auto behind = frame(440.0f, 535.0f, false);
        const auto shown = spritesOf(behind, 11);
        expect(shown.size() == 1 && shown[0].texturePath == "unit" && shown[0].opacity < 0.7f, "a unit behind a hall shows through it");
        expect(spritesOf(frame(480.0f, 535.0f, false), 11).empty(), "one in front of it needs no help");
        expect(spritesOf(frame(440.0f, 300.0f, false), 11).empty(), "nor does one beside it");
        const auto count = [](const render::RenderQueue& queue) {
            return std::ranges::count_if(queue.commands(), [](const auto& item) { return std::holds_alternative<render::DrawCircle>(item.data); });
        };
        expect(count(behind) == 0 && count(frame(440.0f, 535.0f, true)) == 1, "the ring of a chosen one is drawn again over the hall");
        // Units in the fog are not in the queue at all.
        expect(frame(440.0f, 535.0f, false, false).commands().size() == 1, "nobody who is not drawn is given away");
    }

    // ── The HUD ──

    struct Size { float w, h, text; };
    constexpr Size kSizes[] { { 1280, 720, 14 }, { 1366, 768, 14 }, { 1600, 900, 15 }, { 1920, 1080, 16 },
                              { 2560, 1440, 20 }, { 3440, 1440, 20 }, { 3840, 2160, 32 } };

    void testTextSizes() {
        for (const auto& [w, h, text] : kSizes) {
            expect(near(ui::autoTextSize({ w, h }), text, 0.05f), std::to_string(static_cast<int>(w)) + ": text is " +
                   std::to_string(ui::autoTextSize({ w, h })));
        }
        float before = 0.0f;
        for (float h = 600.0f; h <= 3000.0f; h += 1.0f) {
            const float text = ui::autoTextSize({ h * 16.0f / 9.0f, h });
            expect(text >= before && (before == 0.0f || text - before < 0.1f), "text grows without a jump at " + std::to_string(h));
            before = text;
        }
        expect(ui::validUiPercent(20) == 80 && ui::validUiPercent(900) == 150 && ui::validUiPercent(103) == 105 && ui::validUiPercent(101) == 100,
               "the player's size goes from 80 to 150 by 5");
        expect(near(ui::hudScale({ 3840.0f, 2160.0f }, false), 1.0f) && near(ui::hudScale({ 3840.0f, 2160.0f }, true, 150), 3.0f) &&
               near(ui::hudScale({ 1920.0f, 1080.0f }, true, 80), 0.8f), "both are multiplied");
    }

    void testLayouts() {
        for (const auto& [w, h, text] : kSizes) {
            for (const int percent : { 80, 100, 125, 150 }) {
                const std::string at = std::to_string(static_cast<int>(w)) + "x" + std::to_string(static_cast<int>(h)) + " " +
                                       std::to_string(percent) + "%: ";
                const Vector2D screen { w, h };
                const float scale = ui::hudScale(screen, true, percent);
                const auto hud = ui::hudLayout(screen, scale);
                const auto inside = [](const Rect& a, const Rect& b) {
                    return a.left() >= b.left() && a.right() <= b.right() + 0.01f && a.top() >= b.top() && a.bottom() <= b.bottom() + 0.01f;
                };
                const Rect all { { 0.0f, 0.0f }, hud.screen };
                expect(inside(hud.console, all) && inside(hud.idleWorkers, all), at + "the HUD is on the screen");
                for (const auto& panel : { hud.minimap, hud.status, hud.command }) expect(inside(panel, hud.console), at + "a panel leaves the console");
                expect(hud.minimap.right() < hud.status.left() && hud.status.right() < hud.command.left(), at + "the panels are apart");
                expect(hud.idleWorkers.bottom() < hud.console.top(), at + "the button of the idle workers is above the console");
                expect(hud.status.width() >= 260.0f && hud.status.height() >= 180.0f, at + "there is room for what is chosen: " +
                       std::to_string(hud.status.width()) + "x" + std::to_string(hud.status.height()));
                // Three columns and three rows, each with a name under its picture.
                expect((hud.command.width() - 40.0f) / 3.0f >= 84.0f && (hud.command.height() - 68.0f) / 3.0f >= 38.0f, at + "there is room for nine buttons: " +
                       std::to_string(hud.command.width()) + "x" + std::to_string(hud.command.height()));
                expect(near(ui::consoleHeight(screen, scale), (hud.screen.y - hud.console.top()) * scale, 0.1f), at + "the camera knows the same console");
                expect(ui::consoleHeight(screen, scale) <= h * 0.42f, at + "more than half of the screen is the world");

                using Menu = rts::core::manager::GameMenu;
                Menu menu;
                menu.open();
                for (const bool settings : { false, true }) {
                    if (settings) menu.openSettings();
                    const Menu::Settings values { .uiPercent = percent };
                    const auto view = menu.view(Menu::Match::Playing, screen, {}, values);
                    expect(view.panel.top() > 0.0f && view.panel.bottom() < h - ui::consoleHeight(screen, scale), at + "the menu is above the console");
                    expect(view.scale * ui::HudTypography::menuButton >= 12.0f, at + "and can be read");
                    for (const auto& button : view.buttons) {
                        expect(inside(button.rect, view.panel), at + button.label + " is in the menu");
                        const Vector2D middle { (button.rect.left() + button.rect.right()) * 0.5f, (button.rect.top() + button.rect.bottom()) * 0.5f };
                        const auto hit = menu.choiceAt(middle, Menu::Match::Playing, screen, values);
                        expect(hit && (*hit == Menu::Choice::UiFitsScreen || DataRegistry::global().text(Menu::textKey(*hit)) == button.label),
                               at + button.label + " is hit where it is drawn");
                    }
                }
            }
        }
    }

    void testSettings() {
        using rts::core::app::UserSettings;
        const auto path = (fs::temp_directory_path() / "rts_readability_settings.json").string();
        const auto load = [&](const std::string& text) {
            std::ofstream { path } << text;
            return UserSettings::load(path);
        };
        auto settings = load(R"({ "volume": 30 })");
        expect(settings.uiFitsScreen && settings.uiPercent == 100, "old settings mean the normal size");
        settings.changeUiSize(5);
        settings.uiFitsScreen = false;
        expect(settings.save(path), "saved");
        const auto kept = UserSettings::load(path);
        expect(kept.uiPercent == 125 && !kept.uiFitsScreen && kept.volume == 30, "the size is kept");
        for (int i = 0; i < 20; ++i) settings.changeUiSize(1);
        expect(settings.uiPercent == 150, "150 is the largest");
        for (int i = 0; i < 40; ++i) settings.changeUiSize(-1);
        expect(settings.uiPercent == 80, "80 the smallest");
        settings.resetUiSize();
        expect(settings.uiPercent == 100 && settings.uiFitsScreen, "and back to the normal size");
        expect(load(R"({ "uiPercent": 4000, "uiFitsScreen": 3 })").uiPercent == 150 && load(R"({ "uiPercent": "big" })").uiPercent == 100,
               "values that make no sense do no harm");
        fs::remove(path);
    }
}

int main() {
    if (!DataRegistry::global().loadFromDirectory(kData.string())) {
        std::cerr << "[rts_readability] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    testScaling();
    testTheData();
    testClickBoxes();
    testOtherData();
    testClicks();
    testTheRulesDoNotKnow();
    testThePreview();
    testMarksFollowThePicture();
    testWhoStandsBehind();
    testTextSizes();
    testLayouts();
    testSettings();
    if (g_failures > 0) {
        std::cerr << "[rts_readability] " << g_failures << " checks failed\n";
        return 1;
    }
    std::cout << "[rts_readability] all checks passed\n";
    return 0;
}
