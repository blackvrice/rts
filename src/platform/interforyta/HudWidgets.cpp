#include "platform/interforyta/HudWidgets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/data/SpriteData.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/ui/HudMetrics.hpp"

namespace rts::platform::interforyta::hud {
    using Type = core::ui::HudTypography;

    namespace {
        // Pixels of the corners in the pictures of scripts/ui_sheets.py, drawn in their own size.
        constexpr int kPanelCorner = 20;
        constexpr int kButtonCorner = 8;

        void drawSource(UiCanvas& canvas, TextureAsset* texture, const SourceRect& source, const Box& box,
                        const UiColor tint) {
            canvas.image(texture, static_cast<float>(source.x), static_cast<float>(source.y),
                         static_cast<float>(source.w), static_cast<float>(source.h), box.min, box.max, tint);
        }

        // Repeats a source rect over the box; the last tile is cropped so pieces end flush.
        void drawTiled(UiCanvas& canvas, TextureAsset* texture, const SourceRect& source, const Box& box,
                       const Vector2D tile, const UiColor tint) {
            if (tile.x <= 0.0f || tile.y <= 0.0f) {
                return;
            }
            for (float y = box.min.y; y < box.max.y; y += tile.y) {
                const float h = std::min(tile.y, box.max.y - y);
                for (float x = box.min.x; x < box.max.x; x += tile.x) {
                    const float w = std::min(tile.x, box.max.x - x);
                    canvas.image(texture, static_cast<float>(source.x), static_cast<float>(source.y),
                                 static_cast<float>(source.w) * w / tile.x, static_cast<float>(source.h) * h / tile.y,
                                 {x, y}, {x + w, y + h}, tint);
                }
            }
        }
    }

    void drawSpriteClip(UiCanvas& canvas, const core::data::SpriteClip& clip, const Box& box, const UiColor tint,
                        const int frame) {
        TextureAsset* texture = canvas.textures().load(clip.texture);
        if (!texture) {
            return;
        }
        SourceRect source{clip.sourceX + frame * clip.sourceW, clip.sourceY,
                          clip.sourceW > 0 ? clip.sourceW : texture->width,
                          clip.sourceH > 0 ? clip.sourceH : texture->height};
        if (clip.trim) {
            source = TextureStore::trim(*texture, source);
        }
        drawSource(canvas, texture, source, box, tint);
    }

    void drawNineSlice(UiCanvas& canvas, TextureAsset* texture, const Box& box,
                       const int sourceEdge, const float targetEdge, const UiColor tint) {
        if (!texture || sourceEdge <= 0) {
            return;
        }
        const int centerW = texture->width - sourceEdge * 2;
        const int centerH = texture->height - sourceEdge * 2;
        const float edge = std::min({targetEdge, box.width() * 0.5f, box.height() * 0.5f});
        const float scale = edge / static_cast<float>(sourceEdge);

        const std::array sourceX{0, sourceEdge, sourceEdge + centerW};
        const std::array sourceY{0, sourceEdge, sourceEdge + centerH};
        const std::array sourceW{sourceEdge, centerW, sourceEdge};
        const std::array sourceH{sourceEdge, centerH, sourceEdge};
        const std::array x{box.min.x, box.min.x + edge, box.max.x - edge, box.max.x};
        const std::array y{box.min.y, box.min.y + edge, box.max.y - edge, box.max.y};
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) {
                if (sourceW[column] <= 0 || sourceH[row] <= 0) {
                    continue;
                }
                // Transparent padding in a picture would open gaps between slices.
                const SourceRect source = TextureStore::trim(
                    *texture, {sourceX[column], sourceY[row], sourceW[column], sourceH[row]});
                // Edges and centre repeat along their free axis; corners fill their cell once.
                const Vector2D tile{column == 1 ? static_cast<float>(source.w) * scale : edge,
                                    row == 1 ? static_cast<float>(source.h) * scale : edge};
                drawTiled(canvas, texture, source, {{x[column], y[row]}, {x[column + 1], y[row + 1]}}, tile, tint);
            }
        }
    }

    void drawPanelFrame(UiCanvas& canvas, const Box& box, const std::string_view title, TextureAsset* texture) {
        if (texture) {
            drawNineSlice(canvas, texture, box, kPanelCorner, static_cast<float>(kPanelCorner), kWhite);
        } else {
            canvas.fill(box.min, box.max, kPanelFill);
            canvas.frame(box.min, box.max, kPanelEdge, 2.0f);
        }
        // Clear of the ornament in the corner.
        const float left = box.min.x + static_cast<float>(kPanelCorner) + 4.0f;
        canvas.hudText({left, box.min.y + 11.0f}, kTextDim, title, Type::panelTitle, UiCanvas::Align::Left,
                       box.max.x - 24.0f - left);
        canvas.horizontalLine(box.min.x + 14.0f, box.max.x - 14.0f, box.min.y + kPanelHead - 5.0f, kPanelHigh);
    }

    void drawButton(UiCanvas& canvas, TextureAsset* texture, const Box& box, const UiColor tint) {
        drawNineSlice(canvas, texture, box, kButtonCorner, static_cast<float>(kButtonCorner), tint);
    }

    void draw(UiCanvas& canvas, const core::render::DrawRect& rect) {
        using core::render::BoxLook;
        const Box box{rect.rect.min(), rect.rect.max()};
        const bool panel = rect.look == BoxLook::Panel;
        if (rect.look != BoxLook::Plain) {
            if (TextureAsset* texture = canvas.textures().load(panel ? kPanel : kButtonRegular)) {
                const int corner = panel ? kPanelCorner : kButtonCorner;
                drawNineSlice(canvas, texture, box, corner, static_cast<float>(corner) * rect.frameScale,
                              panel ? kWhite : buttonTint(rect.look == BoxLook::ButtonOff, rect.look != BoxLook::Button));
                if (rect.look == BoxLook::ButtonChosen) {
                    canvas.frame(box.min, box.max, fromRgba(rect.border_color), 2.0f * rect.frameScale);
                }
                return;
            }
        }
        canvas.fill(box.min, box.max, fromRgba(rect.color));
        // The 1px outline lies outside the rect.
        canvas.frame({box.min.x - 1.0f, box.min.y - 1.0f}, {box.max.x + 1.0f, box.max.y + 1.0f}, fromRgba(rect.border_color));
    }

    void draw(UiCanvas& canvas, const core::render::DrawIcon& icon) {
        if (const auto* clip = core::data::DataRegistry::global().sprite(icon.spriteKey)) {
            drawSpriteClip(canvas, *clip, {icon.rect.min(), icon.rect.max()}, icon.dimmed ? UiColor{120, 130, 134, 110} : kWhite,
                           icon.frame);
        }
    }

    std::vector<std::string> wrapped(const UiCanvas& canvas, const std::string_view utf8, const float size,
                                     const float width) {
        std::vector<std::string> lines;
        std::string line;
        const auto fits = [&](const std::string& words) { return canvas.hudTextWidth(words, size) <= width; };
        for (std::size_t at = 0; at < utf8.size();) {
            const std::size_t end = std::min(utf8.find(' ', at), utf8.size());
            std::string word{utf8.substr(at, end - at)};
            at = end + 1;
            if (const std::string longer = line.empty() ? word : line + " " + word; fits(longer)) {
                line = longer;
                continue;
            }
            if (!line.empty()) lines.push_back(std::exchange(line, {}));
            while (!fits(word)) {
                std::size_t taken = 0;
                for (std::size_t next = 1; next <= word.size(); ++next) {
                    // Only between two letters, never inside the bytes of one.
                    if (next < word.size() && (static_cast<unsigned char>(word[next]) & 0xC0u) == 0x80u) continue;
                    if (taken > 0 && !fits(word.substr(0, next))) break;
                    taken = next;
                }
                if (taken == word.size()) break;
                lines.push_back(word.substr(0, taken));
                word.erase(0, taken);
            }
            line = std::move(word);
        }
        if (!line.empty() || lines.empty()) lines.push_back(std::move(line));
        return lines;
    }

    void drawTooltip(UiCanvas& canvas, const core::render::HudTooltip& tooltip, const Vector2D& bottomRight,
                     const float width) {
        constexpr float kPadding = 14.0f, kTitleRow = 32.0f, kCostRow = 30.0f, kIcon = 28.0f, kCostGap = 16.0f;
        const float lineRow = Type::lineHeight(Type::tooltipText), inner = width - kPadding * 2.0f;
        const auto& registry = core::data::DataRegistry::global();

        std::vector<std::pair<std::string, bool>> lines;
        for (const auto& line : tooltip.lines) {
            for (auto& part : wrapped(canvas, line.text, Type::tooltipText, inner)) lines.emplace_back(std::move(part), line.missing);
        }
        const auto costWidth = [&](const auto& cost) {
            return (registry.sprite(cost.iconKey) ? kIcon : 0.0f) + canvas.hudTextWidth(cost.text, Type::tooltipText);
        };
        // The costs go on in another row where they do not fit.
        int costRows = tooltip.costs.empty() ? 0 : 1;
        float used = 0.0f;
        for (const auto& cost : tooltip.costs) {
            if (used > 0.0f && used + costWidth(cost) > inner) {
                ++costRows;
                used = 0.0f;
            }
            used += costWidth(cost) + kCostGap;
        }

        const float height = kPadding * 2.0f + kTitleRow + kCostRow * static_cast<float>(costRows) +
                             lineRow * static_cast<float>(lines.size());
        const Box box{{bottomRight.x - width, bottomRight.y - height}, bottomRight};
        canvas.fill(box.min, box.max, kPanelDark);
        canvas.frame(box.min, box.max, kPanelEdge, 2.0f);

        const float left = box.min.x + kPadding;
        float y = box.min.y + kPadding;
        float titleRoom = inner;
        if (!tooltip.hotkey.empty()) {
            std::string hotkey = registry.text("tooltip.hotkey");
            core::data::fillIn(hotkey, "{key}", tooltip.hotkey);
            canvas.hudText({box.max.x - kPadding, y + 2.0f}, kWarning, hotkey, Type::tooltipText, UiCanvas::Align::Right);
            titleRoom -= canvas.hudTextWidth(hotkey, Type::tooltipText) + 12.0f;
        }
        canvas.hudText({left, y}, kTextMain, tooltip.title, Type::tooltipTitle, UiCanvas::Align::Left, titleRoom);
        y += kTitleRow;

        float x = left;
        for (const auto& cost : tooltip.costs) {
            if (x > left && x + costWidth(cost) > left + inner) {
                x = left;
                y += kCostRow;
            }
            const auto* icon = registry.sprite(cost.iconKey);
            if (icon) {
                // The art fills the middle three quarters of its frame, so the frame reaches into the padding.
                const Vector2D min{x - 4.0f, y - 5.0f};
                drawSpriteClip(canvas, *icon, {min, {min.x + kIcon, min.y + kIcon}});
            }
            canvas.hudText({icon ? x + kIcon : x, y}, cost.missing ? kDanger : kTextMain, cost.text, Type::tooltipText);
            x += costWidth(cost) + kCostGap;
        }
        y += tooltip.costs.empty() ? 0.0f : kCostRow;

        for (const auto& [text, missing] : lines) {
            canvas.hudText({left, y}, missing ? kDanger : kTextDim, text, Type::tooltipText, UiCanvas::Align::Left, inner);
            y += lineRow;
        }
    }

    void drawGameMenu(UiCanvas& canvas, const core::render::UpdateGameMenu& menu) {
        const float centerX = canvas.size().x * 0.5f;
        if (menu.buttons.empty()) {
            // The match stays in view, so only the words get a dark ground.
            const float top = canvas.size().y * 0.12f;
            canvas.fill({centerX - 170.0f, top - 14.0f}, {centerX + 170.0f, top + 72.0f}, {0, 0, 0, 150});
            canvas.hudText({centerX, top}, kTextMain, menu.title, Type::menuTitle, UiCanvas::Align::Center);
            canvas.hudText({centerX, top + 42.0f}, kWarning, menu.hint, Type::menuHint, UiCanvas::Align::Center, 320.0f);
            return;
        }

        // The game laid it out in pixels, and in its own scale if the screen has no room for this one.
        canvas.setScale(menu.scale);
        using core::render::BoxLook;
        const auto boxOf = [&](const core::model::Rect& rect) { return Box{rect.min() / menu.scale, rect.max() / menu.scale}; };
        const auto drawBox = [&](const Box& box, const std::uint32_t fill, const BoxLook look) {
            draw(canvas, core::render::DrawRect{.rect = {box.min, box.max}, .border_color = 0xAE7D35FFu, .color = fill, .look = look});
        };
        const float middle = canvas.size().x * 0.5f;
        const Box panel = boxOf(menu.panel);
        canvas.fill({0.0f, 0.0f}, canvas.size(), {0, 0, 0, 130});
        drawBox(panel, 0x050A0FF5u, BoxLook::Panel);
        const float room = panel.width() - 32.0f;
        canvas.hudText({middle, panel.min.y + 22.0f}, kTextMain, menu.title, Type::menuTitle, UiCanvas::Align::Center, room);
        canvas.hudText({middle, panel.min.y + 74.0f}, kWarning, menu.hint, Type::menuHint, UiCanvas::Align::Center, room);
        canvas.hudText({middle, panel.min.y + 102.0f}, kWarning, menu.secondHint, Type::menuHint, UiCanvas::Align::Center, room);
        for (const auto& button : menu.buttons) {
            const Box box = boxOf(button.rect);
            drawBox(box, button.hovered ? 0x4E5C68FFu : 0x343F49FFu, button.hovered ? BoxLook::ButtonHovered : BoxLook::Button);
            if (!button.iconKey.empty()) {
                constexpr float kIcon = 36.0f;
                const float top = box.min.y + (box.height() - kIcon) * 0.5f, left = box.min.x + 12.0f;
                draw(canvas, core::render::DrawIcon{.rect = {{left, top}, {left + kIcon, top + kIcon}}, .spriteKey = button.iconKey});
            }
            canvas.hudText({(box.min.x + box.max.x) * 0.5f, box.min.y + (box.height() - Type::menuButton) * 0.5f},
                           button.hovered ? kTextLit : kTextMain, button.label, Type::menuButton, UiCanvas::Align::Center, box.width() - 12.0f);
        }
    }

    void drawResourcePill(UiCanvas& canvas, const Box& box, const std::string_view label,
                          const std::string_view value, const float valueSize, const UiColor color,
                          const core::data::SpriteClip* icon,
                          const UiColor valueColor) {
        canvas.fill(box.min, box.max, {8, 16, 22, 232});
        canvas.frame(box.min, box.max, kPanelEdge);
        constexpr float kIcon = 26.0f;
        const float iconTop = box.min.y + (box.height() - kIcon) * 0.5f;
        const Box iconBox{{box.min.x + 8.0f, iconTop}, {box.min.x + 8.0f + kIcon, iconTop + kIcon}};
        if (icon && canvas.textures().load(icon->texture)) {
            drawSpriteClip(canvas, *icon, iconBox);
        } else {
            const Box swatch = iconBox.inset(5.0f);
            canvas.fill(swatch.min, swatch.max, color);
        }
        const auto lineTop = [&](const float size) { return box.min.y + (box.height() - size) * 0.5f; };
        canvas.hudText({box.min.x + 40.0f, lineTop(Type::resourceName)}, kTextDim, label, Type::resourceName);
        canvas.hudText({box.max.x - 12.0f, lineTop(valueSize)}, valueColor, value, valueSize, UiCanvas::Align::Right);
    }

    float resourcePillWidth(const UiCanvas& canvas, const std::string_view label, const std::string_view value,
                            const float valueSize) {
        return 40.0f + canvas.hudTextWidth(label, Type::resourceName) + 14.0f + canvas.hudTextWidth(value, valueSize) + 12.0f;
    }

    void drawPortrait(UiCanvas& canvas, const Box& box, TextureAsset* art) {
        canvas.fill(box.min, box.max, kPanelDark);
        canvas.frame(box.min, box.max, kPanelHigh, 2.0f);
        if (art) {
            const Box inner = box.inset(10.0f);
            const float w = static_cast<float>(art->width), h = static_cast<float>(art->height);
            const float fits = std::min(inner.width() / w, inner.height() / h);
            // Enlarged by whole steps only, so the dots stay square.
            const float scale = fits > 1.0f ? std::floor(fits) : fits;
            const Vector2D min{inner.min.x + std::round((inner.width() - w * scale) * 0.5f),
                               inner.min.y + std::round((inner.height() - h * scale) * 0.5f)};
            canvas.image(art, min, {min.x + w * scale, min.y + h * scale});
        }
    }

    UiColor healthColor(const float ratio) {
        if (ratio > 0.6f) return {78, 200, 96, 255};
        if (ratio > 0.3f) return kWarning;
        return kDanger;
    }

    void drawBar(UiCanvas& canvas, const Vector2D& position, const Vector2D& size, const float ratio,
                 const UiColor color) {
        const Vector2D max = position + size;
        canvas.fill(position, max, {12, 18, 22, 230});
        canvas.fill(position, {position.x + size.x * std::clamp(ratio, 0.0f, 1.0f), max.y}, color);
        canvas.frame(position, max, kPanelHigh);
    }

    void drawLabeledProgress(UiCanvas& canvas, const Vector2D& position, const Vector2D& size,
                             const std::string_view label, const float ratio, const UiColor color) {
        const float top = position.y - Type::progress - 5.0f;
        const float percentWidth = canvas.hudTextWidth("100%", Type::progress);
        canvas.hudText({position.x, top}, kTextDim, label, Type::progress, UiCanvas::Align::Left, size.x - percentWidth - 8.0f);
        drawBar(canvas, position, size, ratio, color);
        const int percent = static_cast<int>(std::lround(std::clamp(ratio, 0.0f, 1.0f) * 100.0f));
        canvas.hudText({position.x + size.x, top}, kTextMain, std::to_string(percent) + "%", Type::progress,
                       UiCanvas::Align::Right);
    }

    void drawStatIcon(UiCanvas& canvas, const Vector2D& position, TextureAsset* icon, const UiColor fallback) {
        const Vector2D max{position.x + 18.0f, position.y + 18.0f};
        if (icon) {
            canvas.image(icon, position, max);
        } else {
            canvas.fill(position, max, fallback);
        }
    }

    Box minimapArea(const Box& panel, const core::render::UpdateMinimap& minimap) {
        const Box inner{{panel.min.x + 14.0f, panel.min.y + kPanelHead}, {panel.max.x - 14.0f, panel.max.y - 14.0f}};
        float aspect = 1.0f;
        if (minimap.worldW > 0.0f && minimap.worldH > 0.0f &&
            std::isfinite(minimap.worldW) && std::isfinite(minimap.worldH)) {
            aspect = minimap.worldW / minimap.worldH;
        } else if (minimap.fogW > 0 && minimap.fogH > 0) {
            aspect = static_cast<float>(minimap.fogW) / static_cast<float>(minimap.fogH);
        }

        const float w = std::min(inner.width(), inner.height() * aspect);
        const float h = w / aspect;
        const Vector2D min{inner.min.x + (inner.width() - w) * 0.5f, inner.min.y + (inner.height() - h) * 0.5f};
        return {min, {min.x + w, min.y + h}};
    }

    void drawMinimap(UiCanvas& canvas, const Box& panel, const core::render::UpdateMinimap& minimap) {
        const Box area = minimapArea(panel, minimap);
        canvas.fill({panel.min.x + 14.0f, panel.min.y + kPanelHead}, {panel.max.x - 14.0f, panel.max.y - 14.0f}, {3, 8, 10, 255});
        canvas.fill(area.min, area.max, {6, 14, 16, 255});

        // Terrain tinted by the fog, one cell per tile. Equal neighbours merge into runs, which turns
        // thousands of rects per frame into a few hundred.
        if (minimap.fogW > 0 && minimap.fogH > 0 &&
            minimap.fog.size() >= static_cast<std::size_t>(minimap.fogW) * static_cast<std::size_t>(minimap.fogH)) {
            const float cellW = area.width() / static_cast<float>(minimap.fogW);
            const float cellH = area.height() / static_cast<float>(minimap.fogH);
            // Explored and visible cells each have a land and a water colour of their theme. Unexplored cells look
            // the same either way, so the map gives nothing away.
            constexpr UiColor kUnexplored{8, 16, 18, 255};
            const auto& themes = core::data::DataRegistry::global().themes();
            // 0 for unexplored cells, then four of every theme, and the same again for each kind of height.
            enum Height : std::size_t { Low, High, Cliff };
            const std::size_t perHeight = themes.size() * 4;
            const auto colorOf = [&](std::size_t index) {
                if (index == 0) {
                    return kUnexplored;
                }
                const auto height = static_cast<Height>((index - 1) / perHeight);
                index = (index - 1) % perHeight + 1;
                const auto& theme = themes[(index - 1) / 4];
                const std::uint32_t c = (index - 1) % 2 ? theme.mapLiquid : theme.mapLand;
                // What is out of sight now is darker.
                const std::uint32_t seen = (index - 1) % 4 < 2 ? 55 : 100;
                const std::uint32_t share = seen * (height == High ? 122 : height == Cliff ? 45 : 100) / 100;
                const auto part = [&](const int shift) {
                    return static_cast<std::uint8_t>(std::min<std::uint32_t>(255, (c >> shift & 0xFF) * share / 100));
                };
                return UiColor{part(24), part(16), part(8), 255};
            };
            const auto colorIndex = [&](const int x, const int y) -> std::size_t {
                const std::size_t state = minimap.fog[static_cast<std::size_t>(y) * minimap.fogW + x];
                if (state == 0) {
                    return 0;
                }
                const bool water = minimap.terrain && minimap.terrain->isBlocked(x, y);
                const std::size_t theme = minimap.terrain ? std::min<std::size_t>(minimap.terrain->themeAt(x, y), themes.size() - 1) : 0;
                const Height height = !minimap.terrain || water ? Low : minimap.terrain->isCliff(x, y) ? Cliff
                    : minimap.terrain->levelAt(x, y) == core::map::Level::High ? High : Low;
                return height * perHeight + theme * 4 + state * 2 - (water ? 0 : 1);
            };
            for (int y = 0; y < minimap.fogH; ++y) {
                for (int x = 0; x < minimap.fogW;) {
                    const std::size_t index = colorIndex(x, y);
                    int end = x + 1;
                    while (end < minimap.fogW && colorIndex(end, y) == index) {
                        ++end;
                    }
                    canvas.fill({area.min.x + static_cast<float>(x) * cellW, area.min.y + static_cast<float>(y) * cellH},
                                {area.min.x + static_cast<float>(end) * cellW,
                                 area.min.y + static_cast<float>(y + 1) * cellH}, colorOf(index));
                    x = end;
                }
            }
        }

        // Entity blips; GameUIManager already omits fogged enemies.
        for (const auto& dot : minimap.dots) {
            const Vector2D p{area.min.x + std::clamp(dot.u, 0.0f, 1.0f) * area.width(),
                             area.min.y + std::clamp(dot.v, 0.0f, 1.0f) * area.height()};
            const UiColor color = dot.team == 1 ? UiColor{232, 86, 74, 255}  // enemy
                : dot.team == 2 ? kWarning                                   // neutral / resource
                : UiColor{86, 200, 235, 255};                                // player
            canvas.fill({p.x - 2.0f, p.y - 2.0f}, {p.x + 2.0f, p.y + 2.0f}, color);
        }

        if (minimap.camW > 0.0f && minimap.camH > 0.0f) {
            const auto at = [&](const float u, const float v) {
                return Vector2D{area.min.x + std::clamp(u, 0.0f, 1.0f) * area.width(),
                                area.min.y + std::clamp(v, 0.0f, 1.0f) * area.height()};
            };
            canvas.frame(at(minimap.camU, minimap.camV),
                         at(minimap.camU + minimap.camW, minimap.camV + minimap.camH), {220, 240, 232, 235});
        }

        for (const auto& flag : minimap.flags) {
            const Vector2D p{area.min.x + std::clamp(flag.u, 0.0f, 1.0f) * area.width(),
                             area.min.y + std::clamp(flag.v, 0.0f, 1.0f) * area.height()};
            constexpr UiColor kOutline{12, 14, 18, 255}, kFlag{255, 255, 255, 255};
            const float top = std::max(p.y - 9.0f, area.min.y + 1.0f);
            canvas.fill({p.x - 2.0f, top - 1.0f}, {p.x + 7.0f, top + 5.0f}, kOutline);
            canvas.fill({p.x - 2.0f, top + 5.0f}, {p.x + 2.0f, p.y + 1.0f}, kOutline);
            canvas.fill({p.x - 1.0f, top}, {p.x + 6.0f, top + 4.0f}, kFlag);
            canvas.fill({p.x - 1.0f, top + 4.0f}, {p.x + 1.0f, p.y}, kFlag);
        }

        // Each ping closes in on its place again and again, which draws the eye from far off.
        for (const auto& ping : minimap.pings) {
            constexpr float kRounds = 4.0f;
            const float round = ping.age * kRounds - std::floor(ping.age * kRounds);
            const float reach = 6.0f + 30.0f * (1.0f - round);
            const Vector2D p{area.min.x + ping.u * area.width(), area.min.y + ping.v * area.height()};
            canvas.frame({std::max(p.x - reach, area.min.x), std::max(p.y - reach, area.min.y)},
                         {std::min(p.x + reach, area.max.x), std::min(p.y + reach, area.max.y)},
                         {255, 92, 64, 255}, 2.0f);
        }
        canvas.frame(area.min, area.max, kPanelHigh);
    }
}
