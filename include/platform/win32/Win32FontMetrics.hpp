#pragma once

#include <cstdint>
#include <unordered_map>

#include "core/font/FontMetrics.hpp"

namespace rts::platform::win32 {
    // Text measurements for core widgets (TextBox caret). Fonts are registered in
    // FontManager as a std::string holding the Windows family name; the renderer
    // resolves the same name through DirectWrite.
    class Win32FontMetrics final : public core::font::FontMetrics {
    public:
        Win32FontMetrics();
        ~Win32FontMetrics() override;

        Win32FontMetrics(const Win32FontMetrics&) = delete;
        Win32FontMetrics& operator=(const Win32FontMetrics&) = delete;

        float advance(char32_t codepoint, core::font::FontId fontId, int fontSize) const override;
        float lineHeight(core::font::FontId fontId, int fontSize) const override;

    private:
        // Selects the GDI font into m_dc; false when the id is not registered.
        bool select(core::font::FontId fontId, int fontSize) const;

        void* m_dc = nullptr;  // HDC
        mutable std::unordered_map<std::uint64_t, void*> m_fonts;  // (id, size) -> HFONT
    };
}
