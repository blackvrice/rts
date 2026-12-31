//
// Created by black on 25. 12. 27..
//
// render/RenderCommand.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "core/font/FontTypes.hpp"
#include "core/map/Level.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/Rect.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::render {

    enum class RenderLayer : uint8_t {
        World = 0,
        UI    = 1
    };

    // The picture that a box of the UI is drawn with. Without its file the box has its plain colors.
    // A chosen button keeps a line of its border color around it.
    enum class BoxLook : std::uint8_t { Plain, Panel, Button, ButtonHovered, ButtonOff, ButtonChosen };

    struct DrawRect {
        model::Rect rect;
        uint32_t border_color;  // 0xRRGGBBAA
        uint32_t color;         // 0xRRGGBBAA
        BoxLook look { BoxLook::Plain };  // in the UI layer only
        float frameScale { 1.0f };        // of the frame in that picture
    };

    // A picture of data/animations.json in the UI, over all boxes with a lower z-order.
    struct DrawIcon {
        model::Rect rect;
        std::string spriteKey;
        bool dimmed { false };  // its button does nothing now
        int frame { 0 };        // of the row of frames in the sprite's texture
    };

    struct DrawText {
        model::Vector2D pos;
        uint32_t color;  // 0xRRGGBBAA
        font::FontId fontId;
        int size;
        std::string text;
        bool centered { false };  // pos.x is the middle of the text, not its left end
    };

    // What a sprite of the world is, for those who stand behind a building (showHiddenUnits).
    enum class SpriteRole : std::uint8_t { Other, Unit, Structure };

    struct DrawSprite {
        float x;
        float y;
        float w;
        float h;
        // Texture file path relative to the asset root; the renderer loads and
        // caches by path. Empty means nothing is drawn.
        std::string texturePath {};
        int sourceX { 0 };
        int sourceY { 0 };
        int sourceW { 0 };
        int sourceH { 0 };
        int frameCount { 1 };
        float framesPerSecond { 0.0f };
        int frame { -1 };  // frame to show; -1 = the one the animation clock is at
        float clockOffset { 0.0f };  // seconds this picture is ahead of the animation clock
        bool trimTransparent { false };
        bool centered { false };  // trimmed art sits in the middle of the box, not at its bottom
        bool showInHud { false };
        float rotation { 0.0f };
        bool flipX { false };  // mirror horizontally (unit facing left)
        float whiteness { 0.0f };  // 0 the picture, 1 its shape in white
        float opacity { 1.0f };
        SpriteRole role { SpriteRole::Other };
    };

    struct DrawCircle {
        float cx;      // center x
        float cy;      // center y
        float radius;
        uint32_t border_color;  // 0xAARRGGBB, unlike the other commands
        uint32_t color;         // 0xAARRGGBB
    };

    // Shade on the ground under a unit whose sheet has none, centered on its feet.
    struct DrawShadow {
        model::Vector2D feet;
        float width;
    };

    struct DrawDashedLine {
        model::Vector2D from;
        model::Vector2D to;
        float width { 3.0f };
        uint32_t color { 0xFFFFFFFFu };  // 0xRRGGBBAA
    };

    // A small flag whose pole stands on `foot`.
    struct DrawFlag {
        model::Vector2D foot;
        uint32_t color { 0xFFFFFFFFu };  // 0xRRGGBBAA
    };

    // Cells the map itself covers with water, and the land of all cells. They change only when a map is loaded, so
    // the commands of every frame share one immutable grid instead of copying it.
    struct TerrainGrid {
        float tileSize { 0.0f };
        int width { 0 };
        int height { 0 };
        std::vector<uint8_t> blocked {};  // row-major width*height, 1 = water
        std::vector<uint8_t> ground {};   // the same, a place in DataRegistry::themes(); empty = all the first
        std::vector<map::Level> levels {};  // the same; empty = all low

        // The nearest cell of the map for one outside it, so that no edge runs along the border.
        uint8_t themeAt(const int x, const int y) const {
            if (ground.empty()) return 0;
            const int column = x < 0 ? 0 : x >= width ? width - 1 : x, row = y < 0 ? 0 : y >= height ? height - 1 : y;
            return ground[static_cast<std::size_t>(row) * width + column];
        }

        // The nearest cell of the map for one outside it.
        map::Level levelAt(const int x, const int y) const {
            if (levels.empty()) return map::Level::Low;
            const int column = x < 0 ? 0 : x >= width ? width - 1 : x, row = y < 0 ? 0 : y >= height ? height - 1 : y;
            return levels[static_cast<std::size_t>(row) * width + column];
        }

        // On the line where high meets low without a ramp; the cells MapLoader blocks for it.
        bool isCliff(const int x, const int y) const {
            const auto own = levelAt(x, y);
            if (levels.empty() || own == map::Level::Ramp) return false;
            for (int j = -1; j <= 1; ++j) {
                for (int i = -1; i <= 1; ++i) {
                    const auto other = levelAt(x + i, y + j);
                    if (other != own && other != map::Level::Ramp) return true;
                }
            }
            return false;
        }

        // False outside the map, so the map border is not drawn as a shore.
        bool isBlocked(const int x, const int y) const {
            return x >= 0 && y >= 0 && x < width && y < height &&
                   blocked[static_cast<std::size_t>(y) * width + x] != 0;
        }
    };

    // Blocked terrain over the grass. Must be emitted before the sprites that stand on it.
    struct DrawTerrain {
        std::shared_ptr<const TerrainGrid> grid {};
    };

    // One currently-seeing source (unit/building) for the smooth fog reveal, in
    // world coordinates. The renderer punches a soft circle of this radius out of
    // the shroud so the visible boundary is pixel-smooth rather than tile-blocky.
    struct FogVisionSource {
        float cx;
        float cy;
        float radius;  // world units
        bool looksUp;  // sees what is on high ground
    };

    // Fog-of-war shroud for the world layer. The explored/unexplored memory stays
    // tile-resolution (states grid, mirrors FogOfWar::State, row-major fogW*fogH),
    // but the currently-visible area is rendered from `sources` as smooth circles
    // composited on the GPU. Emitted once per frame above the world sprites.
    struct DrawFog {
        float tileSize { 0.0f };
        int fogW { 0 };
        int fogH { 0 };
        std::vector<uint8_t> states {};
        std::vector<FogVisionSource> sources {};
        std::shared_ptr<const TerrainGrid> terrain {};  // same cells as the states; high ground out of sight stays dark
        // 0xRRGGBBAA shroud tints; alpha is the last byte.
        uint32_t exploredColor { 0x05070A66u };    // seen before, not in sight now
        uint32_t unexploredColor { 0x05070AE6u };  // never seen
    };

    struct UpdateHudResources {
        model::PlayerResourceState resources;
        int mostRemains { 0 };  // 0: the player's race has no use for remains
        int pacts { -1 };       // soldiers that wait to be let out; below 0: the race has no pacts
    };

    // Kind of the primary selected element, so the HUD can show context-relevant
    // command buttons (a barracks gets Train, a worker gets Build/Gather, etc.).
    enum class HudSelectionKind : uint8_t {
        None,
        Worker,
        CombatUnit,
        Building,
        Resource
    };

    // One entry per selected unit, for the multi-selection portrait strip.
    struct HudPortrait {
        HudSelectionKind kind { HudSelectionKind::None };
        float hp01 { 1.0f };  // current/max health, 0..1 (drives the portrait HP tint/bar)
        type::TypeId unit {};       // unit avatar (units only; invalid otherwise)
        int team { 0 };             // owning team (selects the building art's colour)
        std::string iconPath {};    // data-driven portrait path (from JSON); preferred when set
        // EntityId of the represented element, so clicking the portrait re-selects it.
        std::uint32_t entityIndex { 0 };
        std::uint32_t entityGeneration { 0 };
    };

    // What the window over the command card says while the mouse is on a button.
    struct HudTooltip {
        struct Item {
            std::string text;
            bool missing { false };  // the player lacks it, so it is shown in red
            std::string iconKey {};  // data/animations.json sprite key in front of the text; may be empty
        };
        std::string title {};
        std::string hotkey {};       // the button shows it in its corner too
        std::vector<Item> costs {};  // side by side
        std::vector<Item> lines {};  // one below the other
    };

    // One constructible building shown in a worker's build submenu.
    struct HudBuildOption {
        type::TypeId building {};
        bool research { false };  // on the second page
        std::string label;
        bool locked { false };  // an order for it would be refused now
        std::string iconKey {};  // data/animations.json sprite key for the command HUD
        HudTooltip tooltip {};
    };

    // One trainable unit shown in a production building's command card.
    struct HudTrainOption {
        type::TypeId unit {};              // or a line of research
        bool finishedElsewhere { false };  // made here only in part: it goes on to another building
        std::string label;
        bool locked { false };  // an order for it would be refused now
        std::string iconKey {};  // data/animations.json sprite key for the command HUD
        HudTooltip tooltip {};
    };

    // An ability of the selected units.
    struct HudAbility {
        type::TypeId ability {};
        std::string label;
        std::string iconKey {};
        bool locked { false };     // none of them can use it now
        bool runsItself { false };  // all of them use it by themselves
        HudTooltip tooltip {};
    };

    // One unit currently queued inside a selected production building.
    struct HudProductionQueueItem {
        std::string label;
        std::string iconKey {};
        float progress01 { 0.0f };  // stays 0 for those that wait
    };

    struct UpdateHudSelection {
        int selectedCount {};
        bool hasPrimaryUnit {};
        std::string primaryName {};
        std::string action {};  // what it does now; empty for a resource
        std::string about {};  // what it is for
        // Names of the fighting units that it beats and that beat it; empty when there are none.
        std::string strongAgainst {};
        std::string weakAgainst {};
        float hp {};
        float maxHp {};
        bool hasCombatStats {};
        bool armed {};  // without a weapon there is no damage to show
        float attackDamage {};
        float attackBonus {};  // on top of it, from auras
        float armor {};
        int mp {};
        int maxMp {};  // 0 for a unit without an ability
        float attackRange {};
        bool groundOnly {};  // cannot hit flyers
        HudSelectionKind kind { HudSelectionKind::None };
        bool takesOrders { false };  // the player's own: only then are there command buttons
        bool hasQueue { false };       // building type can train units or research (even if not yet ready)
        // Building progress overlays (0..1; <0 means not applicable).
        bool underConstruction { false };
        float buildProgress01 { 0.0f };   // construction completion
        float trainProgress01 { 0.0f };   // front-of-queue training completion
        int trainQueueCount { 0 };
        int trainQueueCapacity { 0 };     // of all buildings that the queue is spread over
        // Portraits for every selected unit (capped); portraits.size()<=selectedCount.
        std::vector<HudPortrait> portraits {};
        // Constructible buildings for a worker's build submenu.
        std::vector<HudBuildOption> buildOptions {};
        bool buildMenuOpen { false };  // the submenu takes the place of the worker's commands
        bool buildMenuResearch { false };  // its second page is the one that is open
        // Trainable units for a selected production building.
        std::vector<HudTrainOption> trainOptions {};
        // The next step of every line that a selected building researches.
        std::vector<HudTrainOption> researchOptions {};
        bool researching { false };  // the front of the queue is a step of research
        // What the selected spirits can become together, and whether one of them can part.
        std::vector<HudTrainOption> fuseOptions {};
        std::vector<HudAbility> abilities {};
        bool showsSplit { false };
        bool splitLocked { false };
        bool canRepair { false };
        std::optional<HudTrainOption> mendOption {};     // a building that gets HP back at the press of a button
        std::optional<HudTrainOption> laborerOption {};  // a worker that can call another one
        bool showsAutoRepair { false };  // a building that can send workers to damaged machines
        bool autoRepairs { false };      // and does
        bool showsDescend { false };     // a rift gate
        bool descendLocked { false };
        bool showsHoldPacts { false };   // a throne that lets out pacts one by one
        bool holdsPacts { false };       // and leaves them to the gates
        // Actual in-progress/queued units for a selected production building.
        std::vector<HudProductionQueueItem> trainQueue {};
    };

    // Shows the button that selects the next idle worker. Sent on every frame there is one.
    struct UpdateIdleWorkers {
        int count { 0 };
    };

    // One line over the world, such as the reason why an order was refused. Sent on every
    // frame it is to be seen.
    struct UpdateHudNotice {
        std::string text {};
        bool important { false };  // an attack rather than an answer
    };

    // Sent on every frame while the match stands still. Without buttons the player paused it
    // and there is only the title and the hint to show.
    struct UpdateGameMenu {
        struct Button {
            model::Rect rect {};
            std::string label {};
            bool hovered { false };
            std::string iconKey {};  // data/animations.json sprite key; may be empty
        };
        std::string title {};
        std::string hint {};
        std::string secondHint {};
        model::Rect panel {};     // in pixels, as the buttons
        float scale { 1.0f };     // that its texts are drawn in (HudMetrics.hpp)
        std::vector<Button> buttons {};
    };

    struct UpdateHudCursor {
        // Semantic cursor state; the renderer resolves "cursor.<key>" against the
        // sprite registry (data/animations.json) to a texture.
        std::string cursorKey { "default" };
    };

    struct PlaySound {
        // Semantic cue resolved by the platform renderer. The audio backend currently
        // uses synthesized one-shot tones, so no external audio assets are required.
        std::string cue {};
        float volume { 70.0f };
    };

    // How fast moving pictures play in this frame; 1 without it.
    struct SetAnimationSpeed {
        float speed { 1.0f };
    };

    // How loud every sound is from now on, 0..100.
    struct SetVolume {
        float volume { 100.0f };
    };

    // A single blip on the minimap; position is normalized 0..1 over the world.
    struct MinimapDot {
        float u { 0.0f };
        float v { 0.0f };
        uint8_t team { 0 };  // 0 = player, 1 = enemy, 2 = neutral/resource
    };

    // A place on the minimap that calls for attention, like a base under attack.
    struct MinimapPing {
        float u { 0.0f };
        float v { 0.0f };
        float age { 0.0f };  // 0 = new, 1 = over
    };

    // Where a selected building sends what it trains.
    struct MinimapFlag {
        float u { 0.0f };
        float v { 0.0f };
    };

    // Snapshot the HUD needs to draw the minimap and translate clicks back to world
    // coordinates. Fog states (size fogW*fogH, row-major) mirror FogOfWar::State.
    struct UpdateMinimap {
        float worldW { 0.0f };
        float worldH { 0.0f };
        // Camera viewport as a normalized rect over the world (for the viewport box).
        float camU { 0.0f };
        float camV { 0.0f };
        float camW { 0.0f };
        float camH { 0.0f };
        int fogW { 0 };
        int fogH { 0 };
        std::vector<uint8_t> fog {};
        std::shared_ptr<const TerrainGrid> terrain {};  // same cells as the fog grid; may be null
        std::vector<MinimapDot> dots {};
        std::vector<MinimapFlag> flags {};
        std::vector<MinimapPing> pings {};
    };

    using RenderCommandData = std::variant<
        DrawRect,
        DrawIcon,
        DrawText,
        DrawSprite,
        DrawCircle,
        DrawShadow,
        DrawDashedLine,
        DrawFlag,
        DrawTerrain,
        DrawFog,
        UpdateHudResources,
        UpdateHudSelection,
        UpdateIdleWorkers,
        UpdateHudNotice,
        UpdateGameMenu,
        UpdateHudCursor,
        PlaySound,
        SetVolume,
        SetAnimationSpeed,
        UpdateMinimap
    >;

    struct RenderCommand {
        RenderLayer layer;
        int zOrder;
        RenderCommandData data;
        float depth { 0.0f };  // among those of one zOrder: the larger, the nearer
    };


} // namespace rts::render
