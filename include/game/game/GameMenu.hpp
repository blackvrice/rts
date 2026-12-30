#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"
#include "core/ui/HudMetrics.hpp"

namespace rts::core::render {
    struct UpdateGameMenu;
}

namespace rts::core::manager {
    // The menu over a match (Esc): which page is open, where its buttons are and which one
    // was hit. What a button does to the match is up to GameUIManager.
    class GameMenu {
    public:
        enum class Choice : std::uint8_t {
            Continue,
            Save,
            Load,
            Settings,
            Surrender,
            ConfirmSurrender,
            Restart,
            Leave,
            VolumeDown,
            VolumeUp,
            Slower,
            Faster,
            UiSmaller,
            UiLarger,
            UiFitsScreen,  // on or off
            UiReset,
            Back
        };
        // What there is to choose depends on whether the match can still be played.
        enum class Match : std::uint8_t { Playing, Decided, Replay };

        // What the settings page shows. The size of the HUD is that of the menu too.
        struct Settings {
            int volume { 0 };
            int speed { 100 };  // in percent
            int uiPercent { ui::kNormalUiPercent };
            bool uiFitsScreen { true };
        };

        bool isOpen() const noexcept { return m_page != Page::Closed; }
        void open() noexcept { m_page = Page::Main; }
        void close() noexcept { m_page = Page::Closed; }
        // To the page before this one; closes the menu from its first page.
        void back() noexcept;
        void openSettings() noexcept { m_page = Page::Settings; }
        void askToSurrender() noexcept { m_page = Page::ConfirmSurrender; }

        std::optional<Choice> choiceAt(const model::Vector2D& point, Match match,
                                       const model::Vector2D& viewport, const Settings& settings) const;
        // Everything the renderer needs.
        render::UpdateGameMenu view(Match match, const model::Vector2D& viewport,
                                    const model::Vector2D& mouse, const Settings& settings) const;

        // "화면 글자 100% (화면에 맞춤)"
        static std::string uiSizeText(int percent, bool fitsScreen);
        // "화면에 맞춤: 켬"
        static std::string uiFitsText(bool fitsScreen);
        // "게임 속도 1.5배"
        static std::string speedText(int percent);

        // Key of the button's text in data/strings.
        static const char* textKey(Choice choice);

    private:
        enum class Page : std::uint8_t { Closed, Main, Settings, ConfirmSurrender };
        struct Button {
            Choice choice;
            model::Rect rect;
        };
        struct Layout {
            model::Rect panel;  // in pixels
            float scale { 1.0f };
            std::vector<Button> buttons;
        };
        Layout layout(Match match, const model::Vector2D& viewport, const Settings& settings) const;

        Page m_page { Page::Closed };
    };
}
