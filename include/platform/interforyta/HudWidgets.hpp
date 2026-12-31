#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/interforyta/UiCanvas.hpp"

namespace rts::core::data {
    struct SpriteClip;
}

namespace rts::core::render {
    struct DrawIcon;
    struct DrawRect;
    struct HudTooltip;
    struct UpdateGameMenu;
    struct UpdateMinimap;
}

// Drawing helpers shared by the HUD panels. They hold no state and handle no input.
namespace rts::platform::interforyta::hud {
    inline constexpr UiColor kWhite{255, 255, 255, 255};
    inline constexpr UiColor kConsoleFill{14, 18, 22, 240};
    inline constexpr UiColor kPanelFill{38, 48, 56, 230};
    inline constexpr UiColor kPanelDark{5, 10, 15, 245};
    inline constexpr UiColor kPanelHigh{122, 84, 44, 255};
    inline constexpr UiColor kPanelEdge{174, 125, 53, 255};
    inline constexpr UiColor kTextMain{240, 234, 216, 255};
    inline constexpr UiColor kTextLit{255, 213, 74, 255};  // on a button under the mouse
    inline constexpr UiColor kTextDim{170, 164, 146, 255};
    inline constexpr UiColor kMineral{75, 196, 235, 255};
    inline constexpr UiColor kGas{78, 218, 148, 255};
    inline constexpr UiColor kWarning{236, 198, 81, 255};
    inline constexpr UiColor kDanger{228, 86, 74, 255};

    inline constexpr const char* kPanel = "../../art/ui/panel.png";
    inline constexpr const char* kButtonRegular = "../../art/ui/button.png";

    // From the 0xRRGGBBAA of the render commands.
    constexpr UiColor fromRgba(const std::uint32_t c) {
        return {static_cast<std::uint8_t>(c >> 24), static_cast<std::uint8_t>(c >> 16),
                static_cast<std::uint8_t>(c >> 8), static_cast<std::uint8_t>(c)};
    }

    constexpr UiColor buttonTint(const bool locked, const bool hovered) {
        return locked ? UiColor{120, 130, 134, 200} : hovered ? kWhite : UiColor{205, 210, 215, 255};
    }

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

    void drawSpriteClip(UiCanvas& canvas, const core::data::SpriteClip& clip, const Box& box, UiColor tint = kWhite,
                        int frame = 0);

    // sourceEdge is the png corner size, targetEdge is the on-screen corner size.
    void drawNineSlice(UiCanvas& canvas, TextureAsset* texture, const Box& box,
                       int sourceEdge, float targetEdge, UiColor tint);

    // A framed panel with its title. `texture` may be null.
    void drawPanelFrame(UiCanvas& canvas, const Box& box, std::string_view title, TextureAsset* texture);
    // What the title takes from the top of a panel.
    inline constexpr float kPanelHead = 40.0f;

    void drawButton(UiCanvas& canvas, TextureAsset* texture, const Box& box, UiColor tint);

    // A box or an icon that the game itself placed, in pixels.
    void draw(UiCanvas& canvas, const core::render::DrawRect& rect);
    void draw(UiCanvas& canvas, const core::render::DrawIcon& icon);

    // Black value box with an icon, label and right-aligned value. `icon` may be null.
    void drawResourcePill(UiCanvas& canvas, const Box& box, std::string_view label, std::string_view value,
                          float valueSize, UiColor color, const core::data::SpriteClip* icon, UiColor valueColor = kTextMain);
    // How wide it has to be for its words.
    float resourcePillWidth(const UiCanvas& canvas, std::string_view label, std::string_view value, float valueSize);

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

    // The words in lines of at most this width. A word that is too long on its own is broken.
    std::vector<std::string> wrapped(const UiCanvas& canvas, std::string_view utf8, float size, float width);

    // As tall as its lines need, up from `bottomRight`.
    void drawTooltip(UiCanvas& canvas, const core::render::HudTooltip& tooltip, const Vector2D& bottomRight, float width);

    // The menu over a match, or the title alone while the match is only paused.
    void drawGameMenu(UiCanvas& canvas, const core::render::UpdateGameMenu& menu);

    // Rect the map itself occupies in the minimap panel, letterboxed to the world aspect.
    Box minimapArea(const Box& panel, const core::render::UpdateMinimap& minimap);
    void drawMinimap(UiCanvas& canvas, const Box& panel, const core::render::UpdateMinimap& minimap);
}
