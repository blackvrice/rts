#include "platform/win32/Win32Window.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>

#include "core/command/UICommand.hpp"
#include "core/command/UICommandBus.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/font/FontManager.hpp"
#include "platform/win32/Win32FontMetrics.hpp"

namespace {
    using rts::core::model::Key;
    using rts::core::model::KeyModifier;
    using rts::core::model::Scan;

    constexpr const wchar_t* kWindowClass = L"RtsGameWindow";
    constexpr int kGameIcon = 1;  // in game.rc

    template<typename E>
    E offset(const E base, const unsigned index) {
        return static_cast<E>(static_cast<int>(base) + static_cast<int>(index));
    }

    // lParam bits 16-23 hold the set-1 scancode and bit 24 marks an extended key.
    unsigned scancodeOf(const LPARAM lParam) {
        return ((static_cast<unsigned>(lParam) >> 16) & 0xFFu) | ((lParam & (1 << 24)) ? 0xE000u : 0u);
    }

    Key toKey(const WPARAM virtualKey, const LPARAM lParam) {
        // Key keeps letters, F-keys and numpad digits contiguous, so ranges map by offset.
        if (virtualKey >= 'A' && virtualKey <= 'Z') return offset(Key::A, virtualKey - 'A');
        if (virtualKey >= '1' && virtualKey <= '9') return offset(Key::Num1, virtualKey - '1');
        if (virtualKey >= VK_F1 && virtualKey <= VK_F15) return offset(Key::F1, virtualKey - VK_F1);
        if (virtualKey >= VK_NUMPAD0 && virtualKey <= VK_NUMPAD9) return offset(Key::Numpad0, virtualKey - VK_NUMPAD0);

        const bool extended = (lParam & (1 << 24)) != 0;
        switch (virtualKey) {
            case '0': return Key::Num0;
            // Windows reports one virtual key for both sides; the scancode tells them apart.
            case VK_SHIFT:
                return MapVirtualKeyW((static_cast<unsigned>(lParam) >> 16) & 0xFFu, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT
                    ? Key::RShift : Key::LShift;
            case VK_CONTROL: return extended ? Key::RControl : Key::LControl;
            case VK_MENU: return extended ? Key::RAlt : Key::LAlt;
            case VK_LWIN: return Key::LSystem;
            case VK_RWIN: return Key::RSystem;
            case VK_APPS: return Key::Menu;
            case VK_ESCAPE: return Key::Escape;
            case VK_SPACE: return Key::Space;
            case VK_RETURN: return Key::Enter;
            case VK_BACK: return Key::Backspace;
            case VK_TAB: return Key::Tab;
            case VK_PRIOR: return Key::PageUp;
            case VK_NEXT: return Key::PageDown;
            case VK_END: return Key::End;
            case VK_HOME: return Key::Home;
            case VK_INSERT: return Key::Insert;
            case VK_DELETE: return Key::Delete;
            case VK_ADD: return Key::Add;
            case VK_SUBTRACT: return Key::Subtract;
            case VK_MULTIPLY: return Key::Multiply;
            case VK_DIVIDE: return Key::Divide;
            case VK_LEFT: return Key::Left;
            case VK_RIGHT: return Key::Right;
            case VK_UP: return Key::Up;
            case VK_DOWN: return Key::Down;
            case VK_PAUSE: return Key::Pause;
            case VK_OEM_1: return Key::Semicolon;
            case VK_OEM_2: return Key::Slash;
            case VK_OEM_3: return Key::Grave;
            case VK_OEM_4: return Key::LBracket;
            case VK_OEM_5: return Key::Backslash;
            case VK_OEM_6: return Key::RBracket;
            case VK_OEM_7: return Key::Apostrophe;
            case VK_OEM_COMMA: return Key::Comma;
            case VK_OEM_PERIOD: return Key::Period;
            case VK_OEM_PLUS: return Key::Equal;
            case VK_OEM_MINUS: return Key::Hyphen;
            default: return Key::Unknown;
        }
    }

    // Physical key positions (set-1 scancodes) for the keys the game can bind.
    Scan toScan(const LPARAM lParam) {
        static constexpr std::pair<unsigned, Scan> kScans[] = {
            {0x1E, Scan::A}, {0x30, Scan::B}, {0x2E, Scan::C}, {0x20, Scan::D}, {0x12, Scan::E},
            {0x21, Scan::F}, {0x22, Scan::G}, {0x23, Scan::H}, {0x17, Scan::I}, {0x24, Scan::J},
            {0x25, Scan::K}, {0x26, Scan::L}, {0x32, Scan::M}, {0x31, Scan::N}, {0x18, Scan::O},
            {0x19, Scan::P}, {0x10, Scan::Q}, {0x13, Scan::R}, {0x1F, Scan::S}, {0x14, Scan::T},
            {0x16, Scan::U}, {0x2F, Scan::V}, {0x11, Scan::W}, {0x2D, Scan::X}, {0x15, Scan::Y},
            {0x2C, Scan::Z},
            {0x02, Scan::Num1}, {0x03, Scan::Num2}, {0x04, Scan::Num3}, {0x05, Scan::Num4},
            {0x06, Scan::Num5}, {0x07, Scan::Num6}, {0x08, Scan::Num7}, {0x09, Scan::Num8},
            {0x0A, Scan::Num9}, {0x0B, Scan::Num0},
            {0x1C, Scan::Enter}, {0x01, Scan::Escape}, {0x0E, Scan::Backspace}, {0x0F, Scan::Tab},
            {0x39, Scan::Space}, {0x0C, Scan::Hyphen}, {0x0D, Scan::Equal}, {0x1A, Scan::LBracket},
            {0x1B, Scan::RBracket}, {0x2B, Scan::Backslash}, {0x27, Scan::Semicolon},
            {0x28, Scan::Apostrophe}, {0x29, Scan::Grave}, {0x33, Scan::Comma}, {0x34, Scan::Period},
            {0x35, Scan::Slash},
            {0x3B, Scan::F1}, {0x3C, Scan::F2}, {0x3D, Scan::F3}, {0x3E, Scan::F4}, {0x3F, Scan::F5},
            {0x40, Scan::F6}, {0x41, Scan::F7}, {0x42, Scan::F8}, {0x43, Scan::F9}, {0x44, Scan::F10},
            {0x57, Scan::F11}, {0x58, Scan::F12},
            {0x3A, Scan::CapsLock}, {0xE037, Scan::PrintScreen}, {0x46, Scan::ScrollLock}, {0x45, Scan::Pause},
            {0xE052, Scan::Insert}, {0xE047, Scan::Home}, {0xE049, Scan::PageUp}, {0xE053, Scan::Delete},
            {0xE04F, Scan::End}, {0xE051, Scan::PageDown},
            {0xE04D, Scan::Right}, {0xE04B, Scan::Left}, {0xE050, Scan::Down}, {0xE048, Scan::Up},
            {0xE045, Scan::NumLock}, {0xE035, Scan::NumpadDivide}, {0x37, Scan::NumpadMultiply},
            {0x4A, Scan::NumpadMinus}, {0x4E, Scan::NumpadPlus}, {0xE01C, Scan::NumpadEnter},
            {0x53, Scan::NumpadDecimal}, {0x4F, Scan::Numpad1}, {0x50, Scan::Numpad2}, {0x51, Scan::Numpad3},
            {0x4B, Scan::Numpad4}, {0x4C, Scan::Numpad5}, {0x4D, Scan::Numpad6}, {0x47, Scan::Numpad7},
            {0x48, Scan::Numpad8}, {0x49, Scan::Numpad9}, {0x52, Scan::Numpad0},
            {0x56, Scan::NonUsBackslash}, {0xE05D, Scan::Application},
            {0x1D, Scan::LControl}, {0x2A, Scan::LShift}, {0x38, Scan::LAlt}, {0xE05B, Scan::LSystem},
            {0xE01D, Scan::RControl}, {0x36, Scan::RShift}, {0xE038, Scan::RAlt}, {0xE05C, Scan::RSystem},
        };
        const unsigned scancode = scancodeOf(lParam);
        for (const auto& [code, scan] : kScans) {
            if (code == scancode) return scan;
        }
        return Scan::Unknown;
    }

    KeyModifier currentModifiers() {
        const auto down = [](const int key) { return (GetKeyState(key) & 0x8000) != 0; };
        KeyModifier mods = KeyModifier::None;
        if (down(VK_SHIFT)) mods = mods | KeyModifier::Shift;
        if (down(VK_CONTROL)) mods = mods | KeyModifier::Ctrl;
        if (down(VK_MENU)) mods = mods | KeyModifier::Alt;
        if (down(VK_LWIN) || down(VK_RWIN)) mods = mods | KeyModifier::System;
        return mods;
    }

    // The name of the game, for the taskbar and Alt+Tab. GameApp has read the texts before it opens the window.
    std::wstring gameTitle() {
        const std::string title = rts::core::data::DataRegistry::global().text("lobby.title");
        const int bytes = static_cast<int>(title.size());
        std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, title.data(), bytes, nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, title.data(), bytes, wide.data(), static_cast<int>(wide.size()));
        return wide;
    }
}

namespace rts::platform::win32 {
    Win32Window::Win32Window(core::command::UICommandBus& bus)
        : IWindow(bus) {
        // Without this Windows would scale the game up and report virtual pixels.
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = reinterpret_cast<WNDPROC>(&Win32Window::windowProc);
        windowClass.hInstance = instance;
        windowClass.lpszClassName = kWindowClass;
        const auto icon = [instance](const int width, const int height) {
            return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(kGameIcon), IMAGE_ICON,
                                                 GetSystemMetrics(width), GetSystemMetrics(height), LR_SHARED));
        };
        windowClass.hIcon = icon(SM_CXICON, SM_CYICON);
        windowClass.hIconSm = icon(SM_CXSMICON, SM_CYSMICON);
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            throw std::runtime_error("Win32Window: RegisterClassExW failed, error " + std::to_string(GetLastError()));
        }

        // WM_NCCREATE stores `this`, so size messages sent during creation are handled.
        CreateWindowExW(0, kWindowClass, gameTitle().c_str(), WS_POPUP,
                        0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                        nullptr, nullptr, instance, this);
        if (!m_window) {
            throw std::runtime_error("Win32Window: CreateWindowExW failed, error " + std::to_string(GetLastError()));
        }
        ShowWindow(m_window, SW_SHOW);
        SetForegroundWindow(m_window);

        auto& fonts = core::font::FontManager::instance();
        fonts.setMetricsProvider(std::make_unique<Win32FontMetrics>());
        fonts.registerFont("UI", std::make_shared<std::string>("Arial"));
    }

    Win32Window::~Win32Window() {
        if (m_window) {
            confineCursor(false);
            DestroyWindow(m_window);
        }
    }

    void Win32Window::pollEvents() {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    core::model::Vector2D Win32Window::mousePosition() const {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(m_window, &point);
        return {static_cast<float>(point.x), static_cast<float>(point.y)};
    }

    MouseFrame Win32Window::takeMouseFrame() {
        m_mouse.position = mousePosition();
        return std::exchange(m_mouse, {});
    }

    LRESULT __stdcall Win32Window::windowProc(HWND__* window, const unsigned message,
                                              const WParam wParam, const LParam lParam) {
        if (message == WM_NCCREATE) {
            auto* self = static_cast<Win32Window*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            self->m_window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        return self ? self->handle(message, wParam, lParam)
                    : DefWindowProcW(window, message, wParam, lParam);
    }

    Win32Window::LResult Win32Window::handle(const unsigned message, const WParam wParam, const LParam lParam) {
        const auto position = [lParam] {
            return core::model::Vector2D{static_cast<float>(GET_X_LPARAM(lParam)),
                                         static_cast<float>(GET_Y_LPARAM(lParam))};
        };

        switch (message) {
            case WM_CLOSE:
                // The window must outlive the swapchain, so it is destroyed by the destructor.
                m_closeRequested = true;
                return 0;
            case WM_DESTROY:
                m_window = nullptr;
                return 0;
            case WM_SIZE:
                m_width = LOWORD(lParam);
                m_height = HIWORD(lParam);
                return 0;
            case WM_DISPLAYCHANGE:
                SetWindowPos(m_window, nullptr, 0, 0, LOWORD(lParam), HIWORD(lParam), SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_SETCURSOR:
                // The game draws its own cursor sprite.
                SetCursor(nullptr);
                return TRUE;
            case WM_SETFOCUS:
                // Edge scrolling needs the cursor to stop at the border on multi-monitor setups.
                confineCursor(true);
                return 0;
            case WM_KILLFOCUS:
                confineCursor(false);
                m_leftDown = m_rightDown = m_dragStartedOnHud = false;
                return 0;
            case WM_LBUTTONDOWN: onMouseButton(true, true, position()); return 0;
            case WM_LBUTTONUP: onMouseButton(true, false, position()); return 0;
            case WM_RBUTTONDOWN: onMouseButton(false, true, position()); return 0;
            case WM_RBUTTONUP: onMouseButton(false, false, position()); return 0;
            case WM_MOUSEMOVE:
                m_bus.push(std::make_unique<core::command::MouseMoveCommand>(position(), hudOwnsMouse(position())));
                return 0;
            case WM_KEYDOWN:
            case WM_KEYUP:
                onKey(message == WM_KEYDOWN, wParam, lParam);
                return 0;
            case WM_SYSKEYDOWN:
            case WM_SYSKEYUP:
                onKey(message == WM_SYSKEYDOWN, wParam, lParam);
                break;  // DefWindowProc turns Alt+F4 into WM_CLOSE
            case WM_SYSCOMMAND:
                // A lone Alt or F10 would otherwise freeze the loop in the system menu.
                if ((wParam & 0xFFF0) == SC_KEYMENU) return 0;
                break;
            case WM_CHAR:
                onCharacter(static_cast<wchar_t>(wParam));
                return 0;
            default:
                break;
        }
        return DefWindowProcW(m_window, message, wParam, lParam);
    }

    bool Win32Window::hudOwnsMouse(const core::model::Vector2D& position) const {
        if (m_hudAreas.empty()) {
            return false;
        }
        // A drag belongs to whoever received the press: a selection box dragged over the
        // console must still end in the world, and a HUD press must not leak out of it.
        if (m_leftDown || m_rightDown) {
            return m_dragStartedOnHud;
        }
        return std::ranges::any_of(m_hudAreas, [&](const auto& area) { return area.contains(position); });
    }

    void Win32Window::onMouseButton(const bool left, const bool pressed, const core::model::Vector2D position) {
        const bool hud = hudOwnsMouse(position);
        if (pressed) {
            if (!m_leftDown && !m_rightDown) {
                m_dragStartedOnHud = hud;
                SetCapture(m_window);
            }
            (left ? m_leftDown : m_rightDown) = true;
        } else {
            (left ? m_leftDown : m_rightDown) = false;
            if (!m_leftDown && !m_rightDown) {
                ReleaseCapture();
            }
        }

        if (hud) {
            if (left && pressed) {
                m_mouse.leftPressed = true;
                m_mouse.leftPressPosition = position;
            } else if (left) {
                m_mouse.leftReleased = true;
                m_mouse.leftReleasePosition = position;
            } else if (pressed) {
                m_mouse.rightPressed = true;
                m_mouse.rightPressPosition = position;
            }
            return;
        }

        using namespace core::command;
        if (left && pressed) m_bus.push(std::make_unique<MouseLeftPressedCommand>(position));
        else if (left) m_bus.push(std::make_unique<MouseLeftReleasedCommand>(position));
        else if (pressed) m_bus.push(std::make_unique<MouseRightPressedCommand>(position));
        else m_bus.push(std::make_unique<MouseRightReleasedCommand>(position));
    }

    void Win32Window::onKey(const bool pressed, const WParam wParam, const LParam lParam) {
        const Key key = toKey(wParam, lParam);
        const Scan scan = toScan(lParam);
        const KeyModifier mods = currentModifiers();
        if (pressed) {
            const bool repeated = (lParam & (LParam{1} << 30)) != 0;  // it was down before this message
            m_bus.push(std::make_unique<core::command::KeyPressedCommand>(key, scan, mods, repeated));
        } else {
            m_bus.push(std::make_unique<core::command::KeyReleasedCommand>(key, scan, mods));
        }
    }

    void Win32Window::onCharacter(const wchar_t unit) {
        if (IS_HIGH_SURROGATE(unit)) {
            m_highSurrogate = unit;
            return;
        }
        char32_t codepoint = unit;
        if (IS_LOW_SURROGATE(unit)) {
            if (!m_highSurrogate) return;
            codepoint = 0x10000 + ((static_cast<char32_t>(m_highSurrogate) - 0xD800) << 10) + (unit - 0xDC00);
        }
        m_highSurrogate = 0;
        // Control characters (Enter, Backspace, ...) are handled through KeyPressed.
        if (codepoint >= 32) {
            m_bus.push(std::make_unique<core::command::TextEnteredCommand>(codepoint));
        }
    }

    void Win32Window::confineCursor(const bool confine) const {
        if (!confine) {
            ClipCursor(nullptr);
            return;
        }
        RECT area{};
        GetWindowRect(m_window, &area);
        ClipCursor(&area);
    }
}
