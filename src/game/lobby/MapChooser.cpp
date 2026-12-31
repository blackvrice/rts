#include "game/lobby/MapChooser.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "game/PlayerColors.hpp"

namespace {
    using namespace rts::core;
    using model::Rect;
    using model::Vector2D;

    constexpr std::uint32_t kText = 0xF0EAD8FFu, kTextHover = 0xFFD54AFFu, kDim = 0xAAA492FFu;
    constexpr std::uint32_t kFill = 0x343F49FFu, kHover = 0x4E5C68FFu, kBorder = 0xAE7D35FFu;
    constexpr std::uint32_t kChosenFill = 0x5E4722FFu, kChosenBorder = 0xFFD54AFFu, kPanel = 0x263038FFu;

    void box(render::RenderQueue& out, const Rect& rect, const std::uint32_t fill, const std::uint32_t border,
             const int zOrder = -90, const render::BoxLook look = render::BoxLook::Plain) {
        out.emplace(render::RenderLayer::UI, zOrder, render::DrawRect {
            .rect = rect, .border_color = border, .color = fill, .look = look });
    }

    void write(render::RenderQueue& out, const float x, const float y, const std::uint32_t color, const int size,
               std::string text, const bool centered = true) {
        out.emplace(render::RenderLayer::UI, -80, render::DrawText {
            .pos = { x, y }, .color = color, .fontId = 1u, .size = size, .text = std::move(text), .centered = centered });
    }

    // What stands on the land shows as a darker spot of it.
    std::uint32_t darker(const std::uint32_t color) {
        return (color >> 24) * 3 / 5 << 24 | (color >> 16 & 0xFF) * 3 / 5 << 16 | (color >> 8 & 0xFF) * 3 / 5 << 8 | 0xFFu;
    }

    // High ground.
    std::uint32_t lighter(const std::uint32_t color) {
        const auto part = [&](const int shift) { return std::min(255u, (color >> shift & 0xFF) * 6 / 5) << shift; };
        return part(24) | part(16) | part(8) | 0xFFu;
    }

    // The map from above: land, what is blocked, resources and buildings.
    void drawMap(render::RenderQueue& out, const map::MapData& land, const Rect& picture) {
        constexpr std::uint32_t kGold = 0xFFD54AFFu, kMana = 0xA66BE8FFu;
        const auto& themes = data::DataRegistry::global().themes();
        box(out, picture, themes.front().mapLand, kBorder);
        if (land.width <= 0 || land.height <= 0 || land.tileSize <= 0.0f) return;

        const float cellWidth = picture.width() / static_cast<float>(land.width);
        const float cellHeight = picture.height() / static_cast<float>(land.height);
        // Whole pixels, or lines of land would show between the cells.
        const auto xAt = [&](const int column) { return std::round(picture.left() + cellWidth * static_cast<float>(column)); };
        const auto yAt = [&](const int row) { return std::round(picture.top() + cellHeight * static_cast<float>(row)); };
        const auto cells = static_cast<std::size_t>(land.width) * static_cast<std::size_t>(land.height);
        const auto& scenery = land.scenery;
        std::vector<std::uint32_t> colors(cells);
        const auto themeOf = [&](const std::size_t cell) -> const data::TerrainTheme& {
            return themes[scenery.ground.size() == cells ? std::min<std::size_t>(scenery.ground[cell], themes.size() - 1) : 0];
        };
        for (std::size_t cell = 0; cell < cells; ++cell) {
            colors[cell] = themeOf(cell).mapLand;
            if (land.levels.size() == cells && land.levels[cell] == map::Level::High) colors[cell] = lighter(colors[cell]);
        }
        for (const auto& tile : land.blockedTiles) {
            if (tile.x < 0 || tile.y < 0 || tile.x >= land.width || tile.y >= land.height) continue;
            const auto cell = static_cast<std::size_t>(tile.y) * land.width + tile.x;
            const bool dry = scenery.dry.size() == cells && scenery.dry[cell] != 0;
            colors[cell] = dry ? darker(themeOf(cell).mapLand) : themeOf(cell).mapLiquid;
        }
        // One rectangle for neighbours in a row. The first land is there already.
        for (int row = 0; row < land.height; ++row) {
            const auto* line = colors.data() + static_cast<std::size_t>(row) * land.width;
            for (int first = 0, end = 0; first < land.width; first = end) {
                while (end < land.width && line[end] == line[first]) ++end;
                if (line[first] == themes.front().mapLand) continue;
                box(out, { { xAt(first), yAt(row) }, { xAt(end), yAt(row + 1) } }, line[first], 0u, -89);
            }
        }

        const auto dot = [&](const Vector2D& position, const float half, const std::uint32_t color, const std::uint32_t border) {
            const float x = std::clamp(std::round(picture.left() + position.x / land.tileSize * cellWidth),
                                       picture.left() + half + 1.0f, picture.right() - half - 1.0f);
            const float y = std::clamp(std::round(picture.top() + position.y / land.tileSize * cellHeight),
                                       picture.top() + half + 1.0f, picture.bottom() - half - 1.0f);
            box(out, { { x - half, y - half }, { x + half, y + half } }, color, border, -88);
        };
        for (const auto& resource : land.resources) {
            dot(resource.position, 2.0f, resource.type == model::ResourceNode::ResourceType::Gold ? kGold : kMana, 0u);
        }
        for (const auto& building : land.buildings) {
            const bool main = data::DataRegistry::global().buildingOrDefault(building.type).isMainBuilding;
            dot(building.position, main ? 6.0f : 3.0f,
                manager::playerColorOnDark(model::defaultPlayerColor(building.teamId)), 0x000000FFu);
        }
    }
}

namespace rts::core::manager {
    void MapChooser::open(const std::string& dataDirectory, const std::string& lastId, const app::MatchMode lastMode) {
        m_mode = lastMode;
        m_maps.clear();
        for (auto& entry : map::loadMapList(dataDirectory)) {
            auto data = map::loadMap(entry.path);
            m_maps.push_back({ std::move(entry), std::move(data) });
        }
        const auto last = std::ranges::find(m_maps, lastId, [](const Map& each) { return each.entry.id; });
        m_chosen = last == m_maps.end() ? 0 : static_cast<std::size_t>(last - m_maps.begin());
    }

    std::map<int, int> MapChooser::alliances() const {
        return isEmpty() ? std::map<int, int> {} : app::alliancesFor(m_mode, m_maps[m_chosen].data.playerIds());
    }

    MapChooser::Layout MapChooser::layout(const model::Vector2D& screen) const {
        constexpr float kRowWidth = 400.0f, kRowHeight = 60.0f, kRowGap = 10.0f, kColumnGap = 40.0f;
        const float side = std::round(std::min(screen.y * 0.46f, 480.0f));
        const float left = std::round((screen.x - kRowWidth - kColumnGap - side) * 0.5f), top = std::round(screen.y * 0.22f);
        Layout result;
        for (std::size_t i = 0; i < m_maps.size(); ++i) {
            const float y = top + static_cast<float>(i) * (kRowHeight + kRowGap);
            result.maps.push_back({ { left, y }, { left + kRowWidth, y + kRowHeight } });
        }
        const float pictureLeft = left + kRowWidth + kColumnGap;
        result.picture = { { pictureLeft, top }, { pictureLeft + side, top + side } };
        const float middle = screen.x * 0.5f, buttons = std::round(screen.y * 0.86f) - 30.0f;
        result.back = { { middle - 230.0f, buttons }, { middle - 30.0f, buttons + 60.0f } };
        result.start = { { middle - 10.0f, buttons }, { middle + 230.0f, buttons + 60.0f } };
        const float races = buttons - 56.0f;
        // Without modes the races take the middle for themselves.
        const float first = hasModes() ? middle - 470.0f : middle - 630.0f;
        result.mode = { { first, races }, { first + 300.0f, races + 44.0f } };
        result.playerRace = { { first + 320.0f, races }, { first + 620.0f, races + 44.0f } };
        result.computerRace = { { first + 640.0f, races }, { first + 940.0f, races + 44.0f } };
        return result;
    }

    MapChooser::Click MapChooser::click(const model::Vector2D& point, const model::Vector2D& screen) {
        const auto places = layout(screen);
        if (places.back.contains(point)) return Click::Back;
        if (places.start.contains(point)) return Click::Start;
        if (hasModes() && places.mode.contains(point)) {
            m_mode = app::nextMatchMode(m_mode);
            return Click::Mode;
        }
        if (places.playerRace.contains(point)) return Click::PlayerRace;
        if (places.computerRace.contains(point)) return Click::ComputerRace;
        for (std::size_t i = 0; i < places.maps.size(); ++i) {
            if (places.maps[i].contains(point)) m_chosen = i;
        }
        return Click::Nothing;
    }

    void MapChooser::render(render::RenderQueue& out, const model::Vector2D& screen, const model::Vector2D& mouse,
                            const RaceLabels& races) const {
        const auto& texts = data::DataRegistry::global();
        const auto places = layout(screen);
        using render::BoxLook;
        const float side = 40.0f;
        const float left = isEmpty() ? places.playerRace.left() : places.maps.front().left();
        box(out, { { left - side, screen.y * 0.04f }, { places.picture.right() + side, places.start.bottom() + 30.0f } },
            kPanel, kBorder, -95, BoxLook::Panel);
        write(out, screen.x * 0.5f, screen.y * 0.08f, kText, 48, texts.text("lobby.choose_map"));

        for (std::size_t i = 0; i < m_maps.size(); ++i) {
            const auto& rect = places.maps[i];
            const bool chosen = i == m_chosen, hovered = rect.contains(mouse);
            box(out, rect, chosen ? kChosenFill : hovered ? kHover : kFill, chosen ? kChosenBorder : kBorder, -90,
                chosen ? BoxLook::ButtonChosen : hovered ? BoxLook::ButtonHovered : BoxLook::Button);
            write(out, rect.left() + 20.0f, rect.top() + 17.0f, hovered ? kTextHover : kText, 24, texts.text("map." + m_maps[i].entry.id), false);
            write(out, rect.right() - 50.0f, rect.top() + 20.0f, kDim, 18,
                  std::to_string(m_maps[i].data.playerIds().size()) + texts.text("lobby.players"));
        }
        if (!isEmpty()) {
            drawMap(out, m_maps[m_chosen].data, places.picture);
            write(out, screen.x * 0.5f, places.picture.bottom() + 24.0f, kDim, 20,
                  texts.text("map." + chosen().id + ".about"));
        }
        const auto button = [&](const model::Rect& rect, const std::string& label, const int size) {
            const bool hovered = rect.contains(mouse);
            box(out, rect, hovered ? kHover : kFill, kBorder, -90, hovered ? BoxLook::ButtonHovered : BoxLook::Button);
            write(out, (rect.left() + rect.right()) * 0.5f,
                  rect.top() + (rect.height() - static_cast<float>(size) * 1.35f) * 0.5f, hovered ? kTextHover : kText, size, label);
        };
        if (hasModes()) button(places.mode, texts.text("lobby.mode." + std::string(app::matchModeId(m_mode))), 22);
        button(places.playerRace, races.player, 22);
        button(places.computerRace, races.computer, 22);
        button(places.back, texts.text("lobby.back"), 28);
        button(places.start, texts.text("lobby.play"), 28);
    }
}
