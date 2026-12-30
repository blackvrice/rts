#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <graphics-ui/core/layout.hpp>
#include <graphics-ui/core/render.hpp>

#include "core/font/FontTypes.hpp"
#include "core/model/Vector2D.hpp"
#include "platform/interforyta/TextureStore.hpp"

namespace rts::platform::interforyta {
    using UiColor = graphics_ui::core::RenderColor;
    using core::model::Vector2D;

    // Collects screen-space draws for one frame, in paint order, and turns them into an
    // Interforyta display list. The game lays its UI out itself, so the component tree
    // behind the list is a single full-screen node.
    class UiCanvas {
    public:
        enum class Align { Left, Center, Right };

        UiCanvas(GpuContext& gpu, TextureStore& textures);

        void begin(int width, int height);
        graphics_ui::core::DisplayList finish();

        // Everything drawn from now on is this much larger, away from the upper left corner. begin() takes it back.
        // Text keeps whole pixels as its size and place, so that small Hangul stays sharp.
        void setScale(const float scale) { m_scale = scale; }
        // In the units that are drawn in.
        Vector2D size() const { return {static_cast<float>(m_width) / m_scale, static_cast<float>(m_height) / m_scale}; }
        TextureStore& textures() { return m_textures; }

        void fill(const Vector2D& min, const Vector2D& max, UiColor color);
        // Border of whole pixels drawn just inside min..max.
        void frame(const Vector2D& min, const Vector2D& max, UiColor color, float thickness = 1.0f);
        void horizontalLine(float left, float right, float y, UiColor color, float thickness = 1.0f);

        void image(graphics_ui::core::ImageHandle image, const Vector2D& min, const Vector2D& max);
        void image(TextureAsset* texture, const Vector2D& min, const Vector2D& max, UiColor tint = {255, 255, 255, 255});
        // Source coordinates are pixels and may be fractional for cropped tiles.
        void image(TextureAsset* texture, float x, float y, float w, float h,
                   const Vector2D& min, const Vector2D& max, UiColor tint = {255, 255, 255, 255});

        // Text of a font registered in FontManager. The baseline lies one em below `position`.
        void text(core::font::FontId font, float size, const Vector2D& position, UiColor color, std::string_view utf8,
                  Align align = Align::Left);
        // HUD text in one of the sizes of HudTypography. `position` is the left, centre or right end of the line, at
        // the top of its letters. Text wider than `maxWidth` gets a little smaller, and is cut if that is not enough.
        void hudText(const Vector2D& position, UiColor color, std::string_view utf8, float size,
                     Align align = Align::Left, float maxWidth = 0.0f);
        // HUD text that goes on in the next line, and is cut where the box ends.
        void hudParagraph(const Vector2D& min, const Vector2D& max, UiColor color, std::string_view utf8, float size);
        // How wide a line of HUD text comes out.
        float hudTextWidth(std::string_view utf8, float size) const;

    private:
        void addText(graphics_ui::core::FontId font, double size, double x, double y, UiColor color,
                     std::string_view utf8, Align align, double width = 0.0);

        GpuContext& m_gpu;
        TextureStore& m_textures;
        std::unique_ptr<graphics_ui::core::ComponentTree> m_tree;
        graphics_ui::core::ComponentHandle m_root;
        graphics_ui::core::LayoutFrame m_layout;
        std::vector<graphics_ui::core::DrawCommand> m_draws;
        std::unordered_set<core::font::FontId> m_registeredFonts;
        int m_width = 0;
        int m_height = 0;
        float m_scale = 1.0f;
        core::font::FontId m_measuredFont{};
        mutable std::unordered_map<char32_t, float> m_advances;  // of the HUD font, in ems
    };
}
