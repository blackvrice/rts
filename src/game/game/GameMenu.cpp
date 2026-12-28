#include "game/game/GameMenu.hpp"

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
            case Choice::Back:             return "menu.back";
        }
        return "";
    }

    std::string GameMenu::speedText(const int percent) {
        const auto& registry = data::DataRegistry::global();
        return std::format("{} {:g}{}", registry.text("speed.title"), percent / 100.0, registry.text("speed.times"));
    }

    void GameMenu::back() noexcept {
        m_page = m_page == Page::Main ? Page::Closed : Page::Main;
    }

    GameMenu::Layout GameMenu::layout(const Match match, const model::Vector2D& viewport) const {
        std::vector<Row> rows;
        bool hint = false;
        switch (m_page) {
            case Page::Closed:
                return {};
            case Page::Main:
                rows = mainRows(match);
                break;
            case Page::Settings:
                rows = { { Choice::VolumeDown, Choice::VolumeUp }, { Choice::Slower, Choice::Faster }, { Choice::Back } };
                hint = true;
                break;
            case Page::ConfirmSurrender:
                rows = { { Choice::ConfirmSurrender }, { Choice::Back } };
                hint = true;
                break;
        }

        const float head = kPadding + kTitleHeight + (hint ? kHintHeight : 0.0f);
        const float height = head + static_cast<float>(rows.size()) * (kButtonHeight + kGap) - kGap + kPadding;
        const float left = (viewport.x - kPanelWidth) * 0.5f;
        const float top = viewport.y * kCenterY - height * 0.5f;

        Layout result;
        result.panel = { { left, top }, { left + kPanelWidth, top + height } };
        float y = top + head;
        for (const auto& row : rows) {
            const auto count = static_cast<float>(row.size());
            const float width = (kPanelWidth - 2.0f * kPadding - (count - 1.0f) * kGap) / count;
            float x = left + kPadding;
            for (const auto choice : row) {
                result.buttons.push_back({ choice, { { x, y }, { x + width, y + kButtonHeight } } });
                x += width + kGap;
            }
            y += kButtonHeight + kGap;
        }
        return result;
    }

    std::optional<GameMenu::Choice> GameMenu::choiceAt(
        const model::Vector2D& point, const Match match, const model::Vector2D& viewport) const {
        for (const auto& button : layout(match, viewport).buttons) {
            if (button.rect.contains(point)) {
                return button.choice;
            }
        }
        return std::nullopt;
    }

    render::UpdateGameMenu GameMenu::view(const Match match, const model::Vector2D& viewport,
                                          const model::Vector2D& mouse, const int volume, const int speed) const {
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
                view.hint = registry.text("menu.volume") + " " + std::to_string(volume) + "%      " + speedText(speed);
                break;
            case Page::ConfirmSurrender:
                view.title = registry.text("menu.surrender");
                view.hint = registry.text("menu.surrender_question");
                break;
        }
        const auto [panel, buttons] = layout(match, viewport);
        view.panel = panel;
        for (const auto& button : buttons) {
            view.buttons.push_back({ button.rect, registry.text(textKey(button.choice)),
                                     button.rect.contains(mouse) });
        }
        return view;
    }
}
