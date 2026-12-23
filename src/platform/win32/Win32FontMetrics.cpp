#include "platform/win32/Win32FontMetrics.hpp"

#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/font/FontManager.hpp"

namespace rts::platform::win32 {
    Win32FontMetrics::Win32FontMetrics()
        : m_dc(CreateCompatibleDC(nullptr)) {
    }

    Win32FontMetrics::~Win32FontMetrics() {
        // A font cannot be deleted while it is selected, so drop the DC first.
        DeleteDC(static_cast<HDC>(m_dc));
        for (const auto& [key, font] : m_fonts) {
            DeleteObject(static_cast<HFONT>(font));
        }
    }

    bool Win32FontMetrics::select(const core::font::FontId fontId, const int fontSize) const {
        const auto* family = core::font::FontManager::instance().getNative<std::string>(fontId);
        if (!family || fontSize <= 0) {
            return false;
        }

        const std::uint64_t key = (static_cast<std::uint64_t>(fontId) << 32) | static_cast<std::uint32_t>(fontSize);
        auto it = m_fonts.find(key);
        if (it == m_fonts.end()) {
            std::wstring wide(family->size() + 1, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, family->c_str(), -1, wide.data(), static_cast<int>(wide.size()));
            // A negative height selects by em size, which is what DirectWrite uses too.
            HFONT font = CreateFontW(-fontSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                     DEFAULT_PITCH | FF_DONTCARE, wide.c_str());
            it = m_fonts.emplace(key, font).first;
        }
        return SelectObject(static_cast<HDC>(m_dc), static_cast<HFONT>(it->second)) != nullptr;
    }

    float Win32FontMetrics::advance(const char32_t codepoint, const core::font::FontId fontId,
                                    const int fontSize) const {
        if (!select(fontId, fontSize)) {
            return 0.0f;
        }

        wchar_t units[2]{};
        int count = 1;
        if (codepoint > 0xFFFF) {
            units[0] = static_cast<wchar_t>(0xD800 + ((codepoint - 0x10000) >> 10));
            units[1] = static_cast<wchar_t>(0xDC00 + ((codepoint - 0x10000) & 0x3FF));
            count = 2;
        } else {
            units[0] = static_cast<wchar_t>(codepoint);
        }
        SIZE size{};
        GetTextExtentPoint32W(static_cast<HDC>(m_dc), units, count, &size);
        return static_cast<float>(size.cx);
    }

    float Win32FontMetrics::lineHeight(const core::font::FontId fontId, const int fontSize) const {
        if (!select(fontId, fontSize)) {
            return 0.0f;
        }
        TEXTMETRICW metrics{};
        GetTextMetricsW(static_cast<HDC>(m_dc), &metrics);
        return static_cast<float>(metrics.tmHeight + metrics.tmExternalLeading);
    }
}
