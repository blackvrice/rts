#pragma once

#include <string>
#include <string_view>

#include "platform/interforyta/UiCanvas.hpp"

namespace rts::core::data {
    struct SpriteClip;
}

namespace rts::core::render {
    struct HudTooltip;
    struct UpdateGameMenu;
    struct UpdateMinimap;
}

// Drawing helpers shared by the HUD panels. They hold no state and handle no input.
namespace rts::platform::interforyta::hud {
    inline constexpr UiColor kWhite{255, 255, 255, 255};
    inline constexpr UiColor kConsoleFill{10, 18, 26, 235};
    inline constexpr UiColor kPanelFill{18, 34, 48, 230};
    inline constexpr UiColor kPanelDark{5, 10, 15, 245};
    inline constexpr UiColor kPanelHigh{82, 145, 158, 230};
    inline constexpr UiColor kPanelEdge{145, 205, 212, 210};
    inline constexpr UiColor kTextMain{218, 240, 232, 255};
    inline constexpr UiColor kTextDim{126, 165, 162, 255};
    inline constexpr UiColor kMineral{75, 196, 235, 255};
    inline constexpr UiColor kGas{78, 218, 148, 255};
    inline constexpr UiColor kWarning{236, 198, 81, 255};
    inline constexpr UiColor kDanger{228, 86, 74, 255};

    struct Box {
        Vector2D min;
        Vector2D max;

        float width() const { return max.x - min.x; }
        float height() const { return max.y - min.y; }
        bool contains(const Vector2D& p) const {
            return p.x >= min.x && p.x < max.x && p.y >= min.y && p.y < max.y;
        }
        Box inset(const float amount) const {
            return {{min.x + amount, min.y + amount}, {max.x - amount, max.y - amount}};
        }
    };

    void drawSpriteClip(UiCanvas& canvas, const core::data::SpriteClip& clip, const Box& box, UiColor tint = kWhite);

    // HUD ADJUST: sourceEdge is the png corner size, targetEdge is the on-screen corner size.
    void drawNineSlice(UiCanvas& canvas, TextureAsset* texture, const Box& box,
                       int sourceEdge, float targetEdge, UiColor tint);

    void drawPanelFrame(UiCanvas& canvas, const Box& box, std::string_view title,
                        TextureAsset* texture, int sourceEdge, float targetEdge);

    // Black value box with an icon, label and right-aligned value. `icon` may be null.
    void drawResourcePill(UiCanvas& canvas, const Box& box, std::string_view label, std::string_view value,
                          UiColor color, const core::data::SpriteClip* icon, UiColor valueColor = kTextMain);

    void drawPortrait(UiCanvas& canvas, const Box& box, TextureAsset* art);

    // Green/amber/red by health fraction.
    UiColor healthColor(float ratio);
    // A framed bar filled left-to-right by ratio (0..1).
    void drawBar(UiCanvas& canvas, const Vector2D& position, const Vector2D& size, float ratio, UiColor color);
    // A label above a bar with a trailing percentage.
    void drawLabeledProgress(UiCanvas& canvas, const Vector2D& position, const Vector2D& size,
                             std::string_view label, float ratio, UiColor color);
    // A small stat icon, or a coloured swatch when the texture is missing.
    void drawStatIcon(UiCanvas& canvas, const Vector2D& position, TextureAsset* icon, UiColor fallback);

    // As tall as its lines need, up from `bottomLeft`.
    void drawTooltip(UiCanvas& canvas, const core::render::HudTooltip& tooltip, const Vector2D& bottomLeft, float width);

    // The menu over a match, or the title alone while the match is only paused.
    void drawGameMenu(UiCanvas& canvas, const core::render::UpdateGameMenu& menu);

    // Rect the map itself occupies in the minimap panel, letterboxed to the world aspect.
    Box minimapArea(const Box& panel, const core::render::UpdateMinimap& minimap);
    void drawMinimap(UiCanvas& canvas, const Box& panel, const core::render::UpdateMinimap& minimap);
}
