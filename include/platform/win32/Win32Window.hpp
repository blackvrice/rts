#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "core/model/Key.hpp"
#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"
#include "platform/IWindow.hpp"

struct HWND__;

namespace rts::platform::win32 {
    // Mouse state for the HUD, accumulated between two frames. Press and release can
    // both be set when a fast click fits inside one frame.
    struct MouseFrame {
        core::model::Vector2D position;
        core::model::Vector2D leftPressPosition;
        core::model::Vector2D leftReleasePosition;
        core::model::Vector2D rightPressPosition;
        bool leftPressed = false;
        bool leftReleased = false;
        bool rightPressed = false;
    };

    // Borderless window covering the primary monitor. Translates OS input into
    // UICommands; clicks that belong to the HUD go to takeMouseFrame() instead.
    class Win32Window final : public IWindow {
    public:
        explicit Win32Window(core::command::UICommandBus& bus);
        ~Win32Window() override;

        Win32Window(const Win32Window&) = delete;
        Win32Window& operator=(const Win32Window&) = delete;

        bool isOpen() const override { return m_window != nullptr && !m_closeRequested; }
        void pollEvents() override;
        void* getNativeHandle() override { return m_window; }

        void close() override { m_closeRequested = true; }

        // Client size in physical pixels; 0x0 while minimized.
        int width() const { return m_width; }
        int height() const { return m_height; }

        core::model::Vector2D mousePosition() const;

        // Screen areas owned by the HUD this frame; none when no HUD is shown.
        void setHudAreas(std::vector<core::model::Rect> areas) { m_hudAreas = std::move(areas); }
        // Returns the edges seen since the previous call and clears them.
        MouseFrame takeMouseFrame();

    private:
        using WParam = std::uintptr_t;
        using LParam = std::intptr_t;
        using LResult = std::intptr_t;

        static LResult __stdcall windowProc(HWND__* window, unsigned message, WParam wParam, LParam lParam);
        LResult handle(unsigned message, WParam wParam, LParam lParam);

        void onMouseButton(bool left, bool pressed, core::model::Vector2D position);
        void onKey(bool pressed, WParam wParam, LParam lParam);
        void onCharacter(wchar_t unit);
        // True when the HUD, not the game world, should receive the mouse.
        bool hudOwnsMouse(const core::model::Vector2D& position) const;
        void confineCursor(bool confine) const;

        HWND__* m_window = nullptr;
        bool m_closeRequested = false;
        int m_width = 0;
        int m_height = 0;
        std::vector<core::model::Rect> m_hudAreas;
        MouseFrame m_mouse;
        bool m_leftDown = false;
        bool m_rightDown = false;
        bool m_dragStartedOnHud = false;
        wchar_t m_highSurrogate = 0;
    };
}
