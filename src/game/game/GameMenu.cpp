#include "game/game/GameMenu.hpp"

#include <algorithm>
#include <format>
#include <string>

#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"

namespace rts::core::manager {
    namespace {
        constexpr float kPanelWidth = 380.0f;
        constexpr float kPadding = 24.0f;
        constexpr float kTitleHeight = 48.0f;
        constexpr float kHintHeight = 40.0f;
        constexpr float kButtonHeight = 48.0f;
        constexpr float kGap = 10.0f;
        constexpr float kNextHint = 28.0f;
        constexpr float kNotice = 52.0f;  // over the console (HudOverlay)
        constexpr float kEdge = 6.0f;
        // Above the middle, so that the console and the notice over it stay in view.
        constexpr float kCenterY = 0.34f;

        using Row = std::vector<GameMenu::Choice>;

        std::vector<Row> mainRows(const GameMenu::Match match) {
            using enum GameMenu::Choice;
            switch (match) {
                case GameMenu::Match::Playing: return { { Continue }, { Save }, { Load }, { Settings }, { Surrender } };
                case GameMenu::Match::Decided: return { { Restart }, { Load }, { Settings }, { Leave } };
                case GameMenu::Match::Replay:  return { { Continue }, { Settings }, { Leave } };
            }
            return {};
        }
    }

    const char* GameMenu::textKey(const Choice choice) {
        switch (choice) {
            case Choice::Continue:         return "menu.continue";
            case Choice::Save:             return "menu.save";
            case Choice::Load:             return "menu.load";
            case Choice::Settings:         return "menu.settings";
            case Choice::Surrender:        return "menu.surrender";
            case Choice::ConfirmSurrender: return "menu.surrender";
            case Choice::Restart:          return "menu.restart";
            case Choice::Leave:            return "menu.leave";
            case Choice::VolumeDown:       return "menu.volume_down";
            case Choice::VolumeUp:         return "menu.volume_up";
            case Choice::Slower:           return "menu.slower";
            case Choice::Faster:           return "menu.faster";
            case Choice::UiSmaller:        return "menu.ui_smaller";
            case Choice::UiLarger:         return "menu.ui_larger";
            case Choice::UiFitsScreen:     return "menu.ui_fits";
            case Choice::UiReset:          return "menu.ui_reset";
            case Choice::Back:             return "menu.back";
        }
        return "";
    }

    std::string GameMenu::speedText(const int percent) {
        const auto& registry = data::DataRegistry::global();
        return std::format("{} {:g}{}", registry.text("speed.title"), percent / 100.0, registry.text("speed.times"));
    }

    std::string GameMenu::uiSizeText(const int percent, const bool fitsScreen) {
        const auto& registry = data::DataRegistry::global();
        return registry.text("menu.ui_size") + " " + std::to_string(percent) + "%" +
               (fitsScreen ? " (" + registry.text("menu.ui_fits") + ")" : "");
    }

    std::string GameMenu::uiFitsText(const bool fitsScreen) {
        const auto& registry = data::DataRegistry::global();
        return registry.text("menu.ui_fits") + ": " + registry.text(fitsScreen ? "menu.on" : "menu.off");
    }

    void GameMenu::back() noexcept {
        m_page = m_page == Page::Main ? Page::Closed : Page::Main;
    }

    GameMenu::Layout GameMenu::layout(const Match match, const model::Vector2D& viewport,
                                       const Settings& settings) const {
        std::vector<Row> rows;
        int hints = 0;
        switch (m_page) {
            case Page::Closed:
                return {};
            case Page::Main:
                rows = mainRows(match);
                break;
            case Page::Settings:
                rows = { { Choice::VolumeDown, Choice::VolumeUp }, { Choice::Slower, Choice::Faster },
                         { Choice::UiSmaller, Choice::UiLarger }, { Choice::UiFitsScreen, Choice::UiReset }, { Choice::Back } };
                hints = 2;
                break;
            case Page::ConfirmSurrender:
                rows = { { Choice::ConfirmSurrender }, { Choice::Back } };
                hints = 1;
                break;
        }

        const float head = kPadding + kTitleHeight + (hints > 0 ? kHintHeight + kNextHint * static_cast<float>(hints - 1) : 0.0f);
        const float height = head + static_cast<float>(rows.size()) * (kButtonHeight + kGap) - kGap + kPadding;
        // As large as the HUD, unless the screen has no room for that over the console and its notice.
        const float hud = ui::hudScale(viewport, settings.uiFitsScreen, settings.uiPercent);
        const float free = viewport.y - ui::consoleHeight(viewport, hud) - kNotice * hud;
        const float scale = std::min(hud, free / (height + 2.0f * kEdge));
        const float left = (viewport.x / scale - kPanelWidth) * 0.5f;
        const float top = std::clamp(viewport.y / scale * kCenterY - height * 0.5f, kEdge, free / scale - kEdge - height);

        Layout result { .scale = scale };
        result.panel = ui::scaled({ { left, top }, { left + kPanelWidth, top + height } }, scale);
        float y = top + head;
        for (const auto& row : rows) {
            const auto count = static_cast<float>(row.size());
            const float width = (kPanelWidth - 2.0f * kPadding - (count - 1.0f) * kGap) / count;
            float x = left + kPadding;
            for (const auto choice : row) {
                result.buttons.push_back({ choice, ui::scaled({ { x, y }, { x + width, y + kButtonHeight } }, scale) });
                x += width + kGap;
            }
            y += kButtonHeight + kGap;
        }
        return result;
    }

    std::optional<GameMenu::Choice> GameMenu::choiceAt(
        const model::Vector2D& point, const Match match, const model::Vector2D& viewport,
        const Settings& settings) const {
        for (const auto& button : layout(match, viewport, settings).buttons) {
            if (button.rect.contains(point)) {
                return button.choice;
            }
        }
        return std::nullopt;
    }

    render::UpdateGameMenu GameMenu::view(const Match match, const model::Vector2D& viewport,
                                          const model::Vector2D& mouse, const Settings& settings) const {
        const auto& registry = data::DataRegistry::global();
        render::UpdateGameMenu view;
        switch (m_page) {
            case Page::Closed:
                return view;
            case Page::Main:
                view.title = registry.text("menu.title");
                break;
            case Page::Settings:
                view.title = registry.text("menu.settings");
                view.hint = registry.text("menu.volume") + " " + std::to_string(settings.volume) + "%      " + speedText(settings.speed);
                view.secondHint = uiSizeText(settings.uiPercent, settings.uiFitsScreen);
                break;
            case Page::ConfirmSurrender:
                view.title = registry.text("menu.surrender");
                view.hint = registry.text("menu.surrender_question");
                break;
        }
        const auto [panel, scale, buttons] = layout(match, viewport, settings);
        view.panel = panel;
        view.scale = scale;
        for (const auto& button : buttons) {
            // The choices with a picture have it under the key of their text.
            const std::string key = textKey(button.choice);
            view.buttons.push_back({ button.rect, button.choice == Choice::UiFitsScreen
                                         ? uiFitsText(settings.uiFitsScreen) : registry.text(key),
                                     button.rect.contains(mouse), registry.sprite(key) ? key : "" });
        }
        return view;
    }
}
