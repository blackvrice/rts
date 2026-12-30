// GameUIManager: the pause, the menu behind Esc, the volume and the speed of the match.
#include "game/game/GameUIManager.hpp"

#include <algorithm>
#include <chrono>

#include "core/app/SessionContext.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/render/ScaleCommands.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::manager {
    namespace {
        constexpr int kVolumeStep = 10;
    }

    GameMenu::Match GameUIManager::menuMatch() const {
        if (m_world.isReplayActive()) return GameMenu::Match::Replay;
        return m_world.gameResult() == core::world::GameResult::InProgress
            ? GameMenu::Match::Playing : GameMenu::Match::Decided;
    }

    void GameUIManager::syncPause() {
        if (isPaused() == m_pauseSent) {
            return;
        }
        m_pauseSent = isPaused();
        if (m_pauseSent) {
            m_logicBus.push(std::make_unique<command::PauseGameCommand>());
        } else {
            m_logicBus.push(std::make_unique<command::ResumeGameCommand>());
        }
    }

    void GameUIManager::endPause() {
        m_menu.close();
        m_pausedByKey = false;
        syncPause();
    }

    void GameUIManager::handleEscape() {
        if (m_menu.isOpen()) {
            m_menu.back();
        } else if (canOrder() && m_worldOrderMode != WorldOrderMode::Attack) {
            m_worldOrderMode = WorldOrderMode::Attack;
        } else if (canOrder() && m_buildMenuOpen) {
            m_buildMenuOpen = false;
        } else {
            m_menu.open();
        }
        syncPause();
    }

    void GameUIManager::choose(const GameMenu::Choice choice) {
        using Choice = GameMenu::Choice;
        switch (choice) {
            case Choice::Continue:
                endPause();
                break;
            case Choice::Save:
                m_logicBus.push(std::make_unique<command::SaveGameCommand>());
                break;
            case Choice::Load:
                // The menu stays until the save is loaded (renderNotice), in case it cannot be.
                m_logicBus.push(std::make_unique<command::LoadGameCommand>());
                break;
            case Choice::Settings:
                m_menu.openSettings();
                break;
            case Choice::Surrender:
                m_menu.askToSurrender();
                break;
            case Choice::ConfirmSurrender:
                endPause();  // first, since a paused match takes no orders
                m_logicBus.push(std::make_unique<command::SurrenderCommand>());
                break;
            case Choice::Restart:
                endPause();
                m_logicBus.push(std::make_unique<command::RestartCommand>());
                break;
            case Choice::Leave:
                m_logicBus.push(std::make_unique<command::QuitToLobbyCommand>());
                break;
            case Choice::VolumeDown:
                changeVolume(-kVolumeStep);
                break;
            case Choice::VolumeUp:
                changeVolume(kVolumeStep);
                break;
            case Choice::Slower:
                changeSpeed(core::sim::slowerThan(m_speedPercent));
                break;
            case Choice::Faster:
                changeSpeed(core::sim::fasterThan(m_speedPercent));
                break;
            case Choice::UiSmaller:
            case Choice::UiLarger:
            case Choice::UiFitsScreen:
            case Choice::UiReset: {
                auto& session = core::app::SessionContext::instance();
                auto settings = session.settings();
                if (choice == Choice::UiFitsScreen) {
                    settings.uiFitsScreen = !settings.uiFitsScreen;
                } else if (choice == Choice::UiReset) {
                    settings.resetUiSize();
                } else {
                    settings.changeUiSize(choice == Choice::UiLarger ? 1 : -1);
                }
                session.changeSettings(settings);
                break;
            }
            case Choice::Back:
                m_menu.back();
                break;
        }
    }

    GameMenu::Settings GameUIManager::menuSettings() const {
        const auto& settings = core::app::SessionContext::instance().settings();
        return { .volume = settings.volume, .speed = m_speedPercent,
                 .uiPercent = settings.uiPercent, .uiFitsScreen = settings.uiFitsScreen };
    }

    float GameUIManager::hudScale() const {
        return core::app::SessionContext::instance().settings().hudScale(m_camera.viewportSize());
    }

    void GameUIManager::changeVolume(const int by) {
        auto& session = core::app::SessionContext::instance();
        auto settings = session.settings();
        settings.volume = std::clamp(settings.volume + by, 0, core::app::UserSettings::kMaxVolume);
        session.changeSettings(settings);
        m_volumeChanged = true;
    }

    void GameUIManager::changeSpeed(const int percent) {
        m_speedPercent = percent;
        // Units glide from tick to tick; measuring the new length first would make them stutter.
        m_measuredTickSeconds = std::chrono::duration<float>(core::sim::tickInterval(percent)).count();
        m_logicBus.push(std::make_unique<command::SetGameSpeedCommand>(percent));
    }

    void GameUIManager::renderSpeed() {
        m_renderQueue.emplace(core::render::RenderLayer::UI, -96, core::render::SetAnimationSpeed {
            static_cast<float>(m_speedPercent) / core::sim::kNormalSpeed });
        if (m_speedPercent == core::sim::kNormalSpeed) {
            return;
        }
        const std::size_t first = m_renderQueue.commands().size();
        // Under the debug line, which has the corner.
        m_renderQueue.emplace(core::render::RenderLayer::UI, -61, core::render::DrawRect {
            .rect = { { 12.0f, 40.0f }, { 152.0f, 68.0f } }, .border_color = 0x467E8AD2u, .color = 0x081016E8u });
        m_renderQueue.emplace(core::render::RenderLayer::UI, -60, core::render::DrawText {
            .pos = { 82.0f, 43.0f }, .color = 0xFFD54AFFu, .fontId = 1u, .size = 16,
            .text = GameMenu::speedText(m_speedPercent), .centered = true });
        core::render::scaleCommands(m_renderQueue, first, hudScale());
    }

    void GameUIManager::renderMenu() {
        const int volume = core::app::SessionContext::instance().settings().volume;
        if (m_volumeChanged) {
            m_volumeChanged = false;
            m_renderQueue.emplace(core::render::RenderLayer::UI, -96,
                                  core::render::SetVolume { static_cast<float>(volume) });
            if (m_menu.isOpen()) {
                // Lets the player hear what was chosen.
                m_renderQueue.emplace(core::render::RenderLayer::UI, -96, core::render::PlaySound {
                    .cue = core::world::soundCueKey(core::world::SoundCue::Select)
                });
            }
        }
        if (m_menu.isOpen()) {
            m_renderQueue.emplace(core::render::RenderLayer::UI, -94,
                                  m_menu.view(menuMatch(), m_camera.viewportSize(), m_mousePos, menuSettings()));
        } else if (m_pausedByKey) {
            const auto& registry = core::data::DataRegistry::global();
            m_renderQueue.emplace(core::render::RenderLayer::UI, -94, core::render::UpdateGameMenu {
                .title = registry.text("pause.title"),
                .hint = registry.text("pause.hint")
            });
        }
    }
}
