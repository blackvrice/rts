#include "platform/interforyta/UiCanvas.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "core/font/FontManager.hpp"
#include "platform/interforyta/GpuContext.hpp"

namespace rts::platform::interforyta {
    namespace ui = graphics_ui::core;

    namespace {
        // Outside the range FontManager hands out, so ids never collide.
        constexpr ui::FontId kHudFont = 1'000'000;
        // Segoe UI leaves more room above its capitals than the 13px bitmap font the HUD
        // was laid out for; lifting the line keeps labels centred in their boxes.
        constexpr double kHudTextLift = 3.0;

        // DirectWrite rejects a whole frame over one malformed byte, so replace those.
        std::string validUtf8(const std::string_view text) {
            std::string result;
            result.reserve(text.size());
            for (std::size_t i = 0; i < text.size();) {
                const auto lead = static_cast<unsigned char>(text[i]);
                const std::size_t length = lead < 0x80 ? 1 : lead >= 0xC2 && lead < 0xE0 ? 2
                    : lead >= 0xE0 && lead < 0xF0 ? 3 : lead >= 0xF0 && lead < 0xF5 ? 4 : 0;
                bool valid = length != 0 && i + length <= text.size();
                for (std::size_t k = 1; valid && k < length; ++k) {
                    const auto next = static_cast<unsigned char>(text[i + k]);
                    // The second byte also excludes overlong forms, surrogates and > U+10FFFF.
                    const unsigned char low = k > 1 ? 0x80 : lead == 0xE0 ? 0xA0 : lead == 0xF0 ? 0x90 : 0x80;
                    const unsigned char high = k > 1 ? 0xBF : lead == 0xED ? 0x9F : lead == 0xF4 ? 0x8F : 0xBF;
                    valid = next >= low && next <= high;
                }
                result.append(valid ? text.substr(i, length) : std::string_view("?"));
                i += valid ? length : 1;
            }
            return result;
        }
    }

    UiCanvas::UiCanvas(GpuContext& gpu, TextureStore& textures)
        : m_gpu(gpu), m_textures(textures),
          m_tree(require(ui::ComponentTree::create(), "Create UI tree")) {
        require(m_tree->commit(std::array{ui::ComponentSpec{std::nullopt, 1, 0}}), "Mount UI root");
        require(gpu.ui().registerFont(kHudFont, "Segoe UI"), "Register HUD font");
    }

    void UiCanvas::begin(const int width, const int height) {
        m_draws.clear();
        if (width == m_width && height == m_height) {
            return;
        }
        const auto snapshot = require(m_tree->snapshot(), "Read UI tree");
        m_root = snapshot.components.front().handle;
        ui::LayoutStyle style;
        style.preferred_width = width;
        style.preferred_height = height;
        const auto measured = require(
            ui::measureLayout(snapshot, std::array{ui::LayoutNode{m_root, style, {}, {}}}), "Measure UI root");
        m_layout = require(ui::arrangeLayout(measured), "Arrange UI root");
        m_width = width;
        m_height = height;
    }

    ui::DisplayList UiCanvas::finish() {
        return require(ui::buildDisplayList(m_layout, std::array{ui::RenderNode{m_root, false, m_draws, {}}}),
                       "Build UI display list");
    }

    void UiCanvas::fill(const Vector2D& min, const Vector2D& max, const UiColor color) {
        if (color.alpha != 0 && max.x > min.x && max.y > min.y) {
            m_draws.emplace_back(ui::FillRect{{min.x, min.y, max.x - min.x, max.y - min.y}, color});
        }
    }

    void UiCanvas::frame(const Vector2D& min, const Vector2D& max, const UiColor color, const float thickness) {
        fill(min, {max.x, min.y + thickness}, color);
        fill({min.x, max.y - thickness}, max, color);
        fill({min.x, min.y + thickness}, {min.x + thickness, max.y - thickness}, color);
        fill({max.x - thickness, min.y + thickness}, {max.x, max.y - thickness}, color);
    }

    void UiCanvas::horizontalLine(const float left, const float right, const float y, const UiColor color,
                                  const float thickness) {
        fill({left, y}, {right, y + thickness}, color);
    }

    void UiCanvas::image(const ui::ImageHandle image, const Vector2D& min, const Vector2D& max) {
        m_draws.emplace_back(ui::DrawImage{{min.x, min.y, max.x - min.x, max.y - min.y}, image});
    }

    void UiCanvas::image(TextureAsset* texture, const Vector2D& min, const Vector2D& max, const UiColor tint) {
        if (texture) {
            image(texture, 0.0f, 0.0f, static_cast<float>(texture->width), static_cast<float>(texture->height),
                  min, max, tint);
        }
    }

    void UiCanvas::image(TextureAsset* texture, const float x, const float y, const float w, const float h,
                         const Vector2D& min, const Vector2D& max, const UiColor tint) {
        if (!texture || max.x <= min.x || max.y <= min.y) {
            return;
        }
        // The SDK rejects UVs outside 0..1, so clamp what data files or rounding overshoot.
        const double u0 = std::clamp(x / static_cast<double>(texture->width), 0.0, 1.0);
        const double v0 = std::clamp(y / static_cast<double>(texture->height), 0.0, 1.0);
        const double u1 = std::clamp((static_cast<double>(x) + w) / texture->width, 0.0, 1.0);
        const double v1 = std::clamp((static_cast<double>(y) + h) / texture->height, 0.0, 1.0);
        if (u1 > u0 && v1 > v0) {
            m_draws.emplace_back(ui::DrawImage{{min.x, min.y, max.x - min.x, max.y - min.y},
                                               m_textures.image(*texture), {u0, v0, u1 - u0, v1 - v0}, tint});
        }
    }

    void UiCanvas::text(const core::font::FontId font, const float size, const Vector2D& position,
                        const UiColor color, const std::string_view utf8, const Align align) {
        const auto* family = core::font::FontManager::instance().getNative<std::string>(font);
        if (!family) {
            return;
        }
        if (m_registeredFonts.insert(font).second) {
            require(m_gpu.ui().registerFont(font, *family), "Register font");
        }
        // Existing layouts expect the baseline one em below `position`. DirectWrite puts it
        // at the font ascent instead, 0.905 em for Arial.
        addText(font, size, position.x, position.y + size * 0.095, color, utf8, align);
    }

    void UiCanvas::hudText(const Vector2D& position, const UiColor color, const std::string_view utf8,
                           const Align align, const float size) {
        addText(kHudFont, size, position.x, position.y - kHudTextLift, color, utf8, align);
    }

    void UiCanvas::hudParagraph(const Vector2D& min, const Vector2D& max, const UiColor color,
                                const std::string_view utf8) {
        if (utf8.empty() || max.x <= min.x || max.y <= min.y) {
            return;
        }
        ui::DrawText draw{{min.x, min.y - kHudTextLift, max.x - min.x, max.y - min.y}, kHudFont, kHudTextSize,
                          validUtf8(utf8), color, {}};
        draw.style.wrapping = ui::TextWrapping::word_wrap;
        draw.style.trimming = ui::TextTrimming::character_ellipsis;
        m_draws.emplace_back(std::move(draw));
    }

    void UiCanvas::addText(const ui::FontId font, const double size, const double x, const double y,
                           const UiColor color, const std::string_view utf8, const Align align) {
        if (utf8.empty() || color.alpha == 0 || size <= 0.0) {
            return;
        }
        // DirectWrite aligns inside the box, so give it one that is wide enough either way.
        constexpr double kBox = 4096.0;
        ui::DrawText draw{{x, y, kBox, size * 2.0}, font, size, validUtf8(utf8), color, {}};
        if (align == Align::Center) {
            draw.bounds.x = x - kBox * 0.5;
            draw.style.alignment = ui::TextAlignment::center;
        } else if (align == Align::Right) {
            draw.bounds.x = x - kBox;
            draw.style.alignment = ui::TextAlignment::right;
        }
        m_draws.emplace_back(std::move(draw));
    }
}
