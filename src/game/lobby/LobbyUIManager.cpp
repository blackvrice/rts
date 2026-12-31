//
// Created by black on 26. 1. 1..
//

#include "game/lobby/LobbyUIManager.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "core/app/SessionContext.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/render/ScaleCommands.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameMenu.hpp"

namespace rts::core::manager {
    namespace {
        struct MenuEntry {
            LobbyUIManager::Choice choice;
            const char* key;  // of its text in data/strings and of its picture in data/animations.json
        };
        // Top to bottom.
        constexpr std::array<MenuEntry, 5> kMenu { {
            { LobbyUIManager::Choice::Start, "lobby.start" },
            { LobbyUIManager::Choice::Continue, "menu.load" },
            { LobbyUIManager::Choice::Replays, "lobby.replays" },
            { LobbyUIManager::Choice::Settings, "menu.settings" },
            { LobbyUIManager::Choice::Exit, "lobby.exit" },
        } };

        // 0xRRGGBBAA (R in the top byte).
        constexpr std::uint32_t kBg        = 0x0E1216FFu;
        constexpr std::uint32_t kTitle     = 0xF0EAD8FFu;
        constexpr std::uint32_t kSubtitle  = 0xD0C8B4FFu;
        constexpr std::uint32_t kBtnFill   = 0x343F49FFu;
        constexpr std::uint32_t kBtnHover  = 0x4E5C68FFu;
        constexpr std::uint32_t kBtnBorder = 0xAE7D35FFu;
        constexpr std::uint32_t kBtnText   = 0xF0EAD8FFu;

        constexpr std::uint32_t kTextHover = 0xFFD54AFFu;
        constexpr std::uint32_t kFooter    = 0x0E1216B0u;
        constexpr std::uint32_t kPanelFill = 0x263038FFu;
        constexpr std::uint32_t kBtnOff    = 0x4A5A62FFu;  // a button that does nothing now
        constexpr std::uint32_t kWarning   = 0xFFB454FFu;

        constexpr int kVolumeStep = 10;
        // The buttons of the settings page, as shares of the height. Labels stand above them.
        constexpr float kVolumeRow = 0.36f, kSizeRow = 0.56f, kFitRow = 0.665f, kLabelAbove = 0.07f;
        constexpr int kMaxReplayRows = 10;  // most-recent replays shown in the list

        std::string text(const char* key) {
            return core::data::DataRegistry::global().text(key);
        }
    }

    LobbyUIManager::LobbyUIManager(command::UICommandRouter& router, command::LogicCommandBus& logicBus,
                                   core::render::RenderQueue& renderQueue, CameraManager& camera)
        : IUIManager(router, logicBus, renderQueue), m_camera(camera) {
        // The first time there is a choice to show: the first race against the next one.
        const auto& races = core::data::DataRegistry::global().races();
        if (auto& own = chosenRace(Side::Player); !own.valid()) own = races.front().typeId;
        if (auto& other = chosenRace(Side::Computer); !other.valid()) {
            other = races[races.size() > 1 ? 1 : 0].typeId;
        }

        router.on<command::MouseMoveCommand>(
            [this](const command::MouseMoveCommand& cmd) { m_mouse = cmd.position() / scale(); });

        router.on<command::KeyPressedCommand>([this](const command::KeyPressedCommand& cmd) {
            if (cmd.getCode() == core::model::Key::Escape && m_view != View::Menu) openMenu();
        });

        router.on<command::MouseLeftPressedCommand>(
            [this](const command::MouseLeftPressedCommand& cmd) {
                const auto p = cmd.position() / scale();
                if (m_view == View::Menu) {
                    if (const auto choice = menuChoiceAt(p)) choose(*choice);
                    return;
                }
                if (m_view == View::Settings) {
                    if (backButton().rect.contains(p)) openMenu();
                    if (settingButton(kVolumeRow, false).contains(p)) changeVolume(-kVolumeStep);
                    if (settingButton(kVolumeRow, true).contains(p)) changeVolume(kVolumeStep);
                    auto& session = core::app::SessionContext::instance();
                    auto settings = session.settings();
                    if (settingButton(kSizeRow, false).contains(p)) {
                        settings.changeUiSize(-1);
                    } else if (settingButton(kSizeRow, true).contains(p)) {
                        settings.changeUiSize(1);
                    } else if (settingButton(kFitRow, false).contains(p)) {
                        settings.uiFitsScreen = !settings.uiFitsScreen;
                    } else if (settingButton(kFitRow, true).contains(p)) {
                        settings.resetUiSize();
                    } else {
                        return;
                    }
                    session.changeSettings(settings);
                    m_mouse = cmd.position() / scale();  // the buttons move under it
                    return;
                }

                if (m_view == View::Maps) {
                    switch (m_maps.click(p, screen())) {
                        case MapChooser::Click::Nothing:
                        case MapChooser::Click::Mode:
                            break;
                        case MapChooser::Click::Back:
                            openMenu();
                            break;
                        case MapChooser::Click::PlayerRace:
                            takeNextRace(Side::Player);
                            break;
                        case MapChooser::Click::ComputerRace:
                            takeNextRace(Side::Computer);
                            break;
                        case MapChooser::Click::Start: {
                            auto& session = core::app::SessionContext::instance();
                            auto settings = session.settings();
                            settings.map = m_maps.chosen().id;
                            if (m_maps.hasModes()) settings.mode = core::app::matchModeId(m_maps.mode());
                            session.changeSettings(settings);
                            session.matchConfig().mapPath = m_maps.chosen().path;
                            session.matchConfig().alliances = m_maps.alliances();
                            startMatch();
                            break;
                        }
                    }
                    return;
                }

                // Replay list view.
                if (backButton().rect.contains(p)) {
                    openMenu();
                    return;
                }
                for (const auto& row : replayListButtons()) {
                    if (row.rect.contains(p)) {
                        core::app::SessionContext::instance().setReplayToPlay(row.replayPath);
                        m_logicBus.push(std::make_unique<command::SceneChangeCommand>("game"));
                        return;
                    }
                }
            });
        openMenu();
    }

    core::type::TypeId& LobbyUIManager::chosenRace(const Side side) {
        auto& config = core::app::SessionContext::instance().matchConfig();
        return side == Side::Player ? config.races[config.localPlayerId] : config.aiRace;
    }

    void LobbyUIManager::takeNextRace(const Side side) {
        const auto& races = core::data::DataRegistry::global().races();
        auto& chosen = chosenRace(side);
        const auto at = std::ranges::find(races, chosen, &core::data::RaceStaticData::typeId);
        chosen = at == races.end() || at + 1 == races.end() ? races.front().typeId : (at + 1)->typeId;
    }

    std::string LobbyUIManager::raceLabel(const Side side) {
        const auto& registry = core::data::DataRegistry::global();
        const auto& race = registry.raceOrDefault(chosenRace(side));
        const std::string key = "race." + std::string(race.typeId.str());
        const std::string name = registry.text(key);
        std::string label = text(side == Side::Player ? "lobby.your_race" : "lobby.computer_race");
        core::data::fillIn(label, "{race}", name == key ? race.displayName : name);
        return label;
    }

    void LobbyUIManager::openMenu() {
        m_view = View::Menu;
        m_notice.clear();
        std::error_code ec;
        m_hasSave = std::filesystem::is_regular_file(
            core::app::SessionContext::instance().matchConfig().quickSavePath(), ec);
    }

    void LobbyUIManager::choose(const Choice choice) {
        auto& session = core::app::SessionContext::instance();
        switch (choice) {
            case Choice::Start:
                m_maps.open(core::data::DataRoot, session.settings().map,
                            core::app::matchModeById(session.settings().mode));
                if (session.matchConfig().mapFixed || m_maps.isEmpty()) {
                    startMatch();
                } else {
                    m_view = View::Maps;
                }
                break;
            case Choice::Continue: {
                if (!m_hasSave) break;
                // A torn file would leave the player in a match they did not ask for.
                std::ifstream in { std::filesystem::path(session.matchConfig().quickSavePath()) };
                if (!nlohmann::json::accept(in)) {
                    m_notice = text("save.not_loaded");
                    break;
                }
                session.takeReplayToPlay();
                session.setSaveToContinue();
                m_logicBus.push(std::make_unique<command::SceneChangeCommand>("game"));
                break;
            }
            case Choice::Replays:
                refreshReplayList();
                m_view = View::Replays;
                break;
            case Choice::Settings:
                m_view = View::Settings;
                break;
            case Choice::Exit:
                session.requestExit();
                break;
        }
    }

    void LobbyUIManager::changeVolume(const int by) {
        auto& session = core::app::SessionContext::instance();
        auto settings = session.settings();
        settings.volume = std::clamp(settings.volume + by, 0, core::app::UserSettings::kMaxVolume);
        session.changeSettings(settings);
        m_volumeChanged = true;
    }

    void LobbyUIManager::startMatch() {
        // Fresh match: make sure no stale replay is queued, then record.
        core::app::SessionContext::instance().takeReplayToPlay();
        m_logicBus.push(std::make_unique<command::SceneChangeCommand>("game"));
    }

    core::model::Rect LobbyUIManager::menuRect(const std::size_t row) const {
        constexpr float w = 380.0f, h = 64.0f, gap = 14.0f;
        const auto vp = screen();
        const float top = vp.y * 0.40f + static_cast<float>(row) * (h + gap);
        return { { (vp.x - w) * 0.5f, top }, { (vp.x + w) * 0.5f, top + h } };
    }

    std::optional<LobbyUIManager::Choice> LobbyUIManager::menuChoiceAt(const core::model::Vector2D& point) const {
        for (std::size_t i = 0; i < kMenu.size(); ++i) {
            if (menuRect(i).contains(point)) return kMenu[i].choice;
        }
        return std::nullopt;
    }

    float LobbyUIManager::scale() const {
        // The pages need this much room.
        constexpr float kWidth = 1280.0f, kHeight = 720.0f;
        const auto& pixels = m_camera.viewportSize();
        return std::min({ core::app::SessionContext::instance().settings().hudScale(pixels),
                          pixels.x / kWidth, pixels.y / kHeight });
    }

    core::model::Vector2D LobbyUIManager::screen() const {
        return m_camera.viewportSize() / scale();
    }

    core::model::Rect LobbyUIManager::settingButton(const float row, const bool second) const {
        constexpr float w = 220.0f, h = 60.0f, gap = 20.0f;
        const auto vp = screen();
        const float left = vp.x * 0.5f + (second ? gap * 0.5f : -gap * 0.5f - w);
        return { { left, vp.y * row }, { left + w, vp.y * row + h } };
    }

    LobbyUIManager::MenuButton LobbyUIManager::backButton() const {
        const auto vp = screen();
        const float w = 200.0f;
        const float h = 60.0f;
        return MenuButton {
            core::model::Rect{ { vp.x * 0.5f - w * 0.5f, vp.y * 0.86f - h * 0.5f },
                               { vp.x * 0.5f + w * 0.5f, vp.y * 0.86f + h * 0.5f } },
            text("lobby.back"), "", ""
        };
    }

    std::vector<LobbyUIManager::MenuButton> LobbyUIManager::replayListButtons() const {
        std::vector<MenuButton> rows;
        const auto vp = screen();
        const float w = 560.0f;
        const float cx = vp.x * 0.5f;
        const float top = vp.y * 0.30f;
        // A full list ends above the way back, however little room a large UI leaves.
        const float room = (backButton().rect.top() - top) / static_cast<float>(kMaxReplayRows);
        const float step = std::min(62.0f, room);
        const float gap = std::round(step * 0.16f), h = step - gap;
        for (std::size_t i = 0; i < m_replayFiles.size() && i < kMaxReplayRows; ++i) {
            const float y = top + static_cast<float>(i) * (h + gap);
            const std::string name = std::filesystem::path(m_replayFiles[i]).stem().string();
            rows.push_back(MenuButton {
                core::model::Rect{ { cx - w * 0.5f, y }, { cx + w * 0.5f, y + h } },
                name, "game", m_replayFiles[i]
            });
        }
        return rows;
    }

    void LobbyUIManager::refreshReplayList() {
        m_replayFiles.clear();
        std::error_code ec;
        const std::string dir = core::app::SessionContext::replaysDir();
        for (std::filesystem::directory_iterator it(dir, ec), end; it != end; it.increment(ec)) {
            if (ec) break;
            if (it->is_regular_file(ec) && it->path().extension() == ".json") {
                m_replayFiles.push_back(it->path().string());
            }
        }
        // Timestamped names sort lexicographically; reverse for newest-first.
        std::sort(m_replayFiles.begin(), m_replayFiles.end(), std::greater<>());
    }

    void LobbyUIManager::update() {
    }

    void LobbyUIManager::render() {
        m_renderQueue.clear();  // the last frame of this scene, or of the match before it
        renderBackground();
        switch (m_view) {
            case View::Menu:     renderMenu(); break;
            case View::Maps:
                m_maps.render(m_renderQueue, screen(), m_mouse,
                              { .player = raceLabel(Side::Player), .computer = raceLabel(Side::Computer) });
                break;
            case View::Replays:  renderReplays(); break;
            case View::Settings: renderSettings(); break;
        }
        core::render::scaleCommands(m_renderQueue, 0, scale());
    }

    void LobbyUIManager::renderBackground() {
        const auto vp = screen();
        m_renderQueue.emplace(core::render::RenderLayer::UI, -100,
            core::render::DrawRect{
                .rect = core::model::Rect{ { 0.0f, 0.0f }, { vp.x, vp.y } },
                .border_color = 0x00000000u,
                .color = kBg
            });
        // The land covers the screen in its own shape: what is too wide or too high for it lies outside.
        constexpr float kWidth = 640.0f, kHeight = 360.0f;
        const float size = std::max(vp.x / kWidth, vp.y / kHeight);
        const core::model::Vector2D half { kWidth * size * 0.5f, kHeight * size * 0.5f }, middle { vp.x * 0.5f, vp.y * 0.5f };
        m_renderQueue.emplace(core::render::RenderLayer::UI, -99,
            core::render::DrawIcon{ .rect = { middle - half, middle + half }, .spriteKey = "lobby.background" });

        // What moves in it: rows of frames that hold only the dots that differ. The anchor is their place in the land.
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_openedAt).count();
        for (const char* part : { "lobby.background.tree", "lobby.background.river", "lobby.background.flags", "lobby.background.fire" }) {
            const auto* clip = core::data::DataRegistry::global().sprite(part);
            if (!clip) continue;
            const core::model::Vector2D from = middle - half + core::model::Vector2D { -clip->anchorX * size, -clip->anchorY * size };
            m_renderQueue.emplace(core::render::RenderLayer::UI, -98,
                core::render::DrawIcon{
                    .rect = { from, from + core::model::Vector2D { clip->displayW * size, clip->displayH * size } },
                    .spriteKey = part,
                    .frame = static_cast<int>(seconds * clip->fps) % std::max(1, clip->frameCount)
                });
        }
    }

    void LobbyUIManager::renderMenu() {
        const auto vp = screen();
        const float cx = vp.x * 0.5f;
        using core::render::RenderLayer;

        // Title + subtitle.
        const std::string subtitle = text("lobby.subtitle");
        if (const auto* logo = core::data::DataRegistry::global().sprite("lobby.title")) {
            // Its foot is over the subtitle, however large it is.
            const auto width = static_cast<float>(logo->displayW), height = static_cast<float>(logo->displayH);
            const float left = std::round(cx - width * 0.5f), foot = std::round(vp.y * 0.12f) + 108.0f;
            m_renderQueue.emplace(RenderLayer::UI, -80,
                core::render::DrawIcon{
                    .rect = { { left, foot - height }, { left + width, foot } }, .spriteKey = "lobby.title"
                });
        } else {
            m_renderQueue.emplace(RenderLayer::UI, -80,
                core::render::DrawText{
                    .pos = { cx, vp.y * 0.12f },
                    .color = kTitle, .fontId = 1u, .size = 88, .text = text("lobby.title"), .centered = true
                });
        }
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { cx, vp.y * 0.12f + 118.0f },
                .color = kSubtitle, .fontId = 1u, .size = 22, .text = subtitle, .centered = true
            });

        // Less room above and below than at the sides: the hint is close on a low screen.
        const auto first = menuRect(0), last = menuRect(kMenu.size() - 1);
        drawPanel({ { first.left() - 30.0f, first.top() - 18.0f }, { last.right() + 30.0f, last.bottom() + 18.0f } });
        for (std::size_t i = 0; i < kMenu.size(); ++i) {
            const auto& [choice, key] = kMenu[i];
            drawButton(menuRect(i), text(key), choice != Choice::Continue || m_hasSave, key);
        }

        // Footer: what went wrong, or a hint. The land is bright there.
        m_renderQueue.emplace(RenderLayer::UI, -95,
            core::render::DrawRect{
                .rect = { { 0.0f, vp.y * 0.95f - 6.0f }, { vp.x, vp.y } }, .border_color = 0u, .color = kFooter
            });
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { cx, vp.y * 0.95f },
                .color = m_notice.empty() ? kSubtitle : kWarning, .fontId = 1u, .size = 20,
                .text = m_notice.empty() ? text("lobby.hint") : m_notice, .centered = true
            });
    }

    void LobbyUIManager::drawPanel(const core::model::Rect& rect) {
        m_renderQueue.emplace(core::render::RenderLayer::UI, -95,
            core::render::DrawRect{
                .rect = rect, .border_color = kBtnBorder, .color = kPanelFill, .look = core::render::BoxLook::Panel
            });
    }

    void LobbyUIManager::drawButton(const core::model::Rect& rect, const std::string& label, const bool enabled,
                                    const std::string& icon) {
        using core::render::BoxLook;
        const bool hovered = enabled && rect.contains(m_mouse);
        constexpr int kSize = 28;
        constexpr float kLine = kSize * 1.35f;  // with the room over the letters
        using core::render::RenderLayer;
        m_renderQueue.emplace(RenderLayer::UI, -90,
            core::render::DrawRect{
                .rect = rect,
                .border_color = enabled ? kBtnBorder : kBtnOff,
                .color = !enabled ? kBg : hovered ? kBtnHover : kBtnFill,
                .look = !enabled ? BoxLook::ButtonOff : hovered ? BoxLook::ButtonHovered : BoxLook::Button
            });
        if (!icon.empty()) {
            constexpr float kIcon = 48.0f;  // 24 dots, doubled
            const float top = rect.top() + (rect.height() - kIcon) * 0.5f, left = rect.left() + 14.0f;
            m_renderQueue.emplace(RenderLayer::UI, -85,
                core::render::DrawIcon{
                    .rect = { { left, top }, { left + kIcon, top + kIcon } }, .spriteKey = icon, .dimmed = !enabled
                });
        }
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { (rect.left() + rect.right()) * 0.5f, rect.top() + (rect.height() - kLine) * 0.5f },
                .color = !enabled ? kBtnOff : hovered ? kTextHover : kBtnText, .fontId = 1u, .size = kSize, .text = label, .centered = true
            });
    }

    void LobbyUIManager::renderSettings() {
        const auto vp = screen();
        const float cx = vp.x * 0.5f;
        using core::render::RenderLayer;
        const int volume = core::app::SessionContext::instance().settings().volume;
        drawPanel({ { cx - 290.0f, vp.y * 0.12f }, { cx + 290.0f, backButton().rect.bottom() + 30.0f } });
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { cx, vp.y * 0.16f },
                .color = kTitle, .fontId = 1u, .size = 56, .text = text("menu.settings"), .centered = true
            });
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { cx, vp.y * (kVolumeRow - kLabelAbove) }, .color = kBtnText, .fontId = 1u, .size = 28,
                .text = text("menu.volume") + " " + std::to_string(volume) + "%", .centered = true
            });
        drawButton(settingButton(kVolumeRow, false), text("menu.volume_down"), volume > 0);
        drawButton(settingButton(kVolumeRow, true), text("menu.volume_up"), volume < core::app::UserSettings::kMaxVolume);

        const auto& settings = core::app::SessionContext::instance().settings();
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { cx, vp.y * (kSizeRow - kLabelAbove) }, .color = kBtnText, .fontId = 1u, .size = 28,
                .text = GameMenu::uiSizeText(settings.uiPercent, settings.uiFitsScreen), .centered = true
            });
        drawButton(settingButton(kSizeRow, false), text("menu.ui_smaller"), settings.uiPercent > core::ui::kLeastUiPercent);
        drawButton(settingButton(kSizeRow, true), text("menu.ui_larger"), settings.uiPercent < core::ui::kMostUiPercent);
        drawButton(settingButton(kFitRow, false), GameMenu::uiFitsText(settings.uiFitsScreen));
        drawButton(settingButton(kFitRow, true), text("menu.ui_reset"));
        drawButton(backButton().rect, backButton().label);

        if (m_volumeChanged) {
            m_volumeChanged = false;
            m_renderQueue.emplace(RenderLayer::UI, -96,
                core::render::SetVolume { static_cast<float>(volume) });
            // Lets the player hear what was chosen.
            m_renderQueue.emplace(RenderLayer::UI, -96, core::render::PlaySound {
                .cue = core::world::soundCueKey(core::world::SoundCue::Select) });
        }
    }

    void LobbyUIManager::renderReplays() {
        const auto vp = screen();
        const float cx = vp.x * 0.5f;
        using core::render::RenderLayer;

        drawPanel({ { cx - 340.0f, vp.y * 0.12f }, { cx + 340.0f, backButton().rect.bottom() + 30.0f } });
        const std::string title = text("lobby.replays");
        m_renderQueue.emplace(RenderLayer::UI, -80,
            core::render::DrawText{
                .pos = { cx, vp.y * 0.16f },
                .color = kTitle, .fontId = 1u, .size = 56, .text = title, .centered = true
            });

        const auto rows = replayListButtons();
        if (rows.empty()) {
            const std::string empty = text("lobby.no_replays");
            m_renderQueue.emplace(RenderLayer::UI, -80,
                core::render::DrawText{
                    .pos = { cx, vp.y * 0.40f },
                    .color = kSubtitle, .fontId = 1u, .size = 22, .text = empty, .centered = true
                });
        } else {
            const float textSize = std::min(24.0f, std::floor(rows.front().rect.height() * 0.7f));
            for (const auto& row : rows) {
                const bool hover = row.rect.contains(m_mouse);
                m_renderQueue.emplace(RenderLayer::UI, -90,
                    core::render::DrawRect{
                        .rect = row.rect,
                        .border_color = kBtnBorder,
                        .color = hover ? kBtnHover : kBtnFill,
                        .look = hover ? core::render::BoxLook::ButtonHovered : core::render::BoxLook::Button
                    });
                m_renderQueue.emplace(RenderLayer::UI, -80,
                    core::render::DrawText{
                        .pos = { row.rect.left() + 20.0f,
                                 row.rect.top() + (row.rect.height() - textSize * 1.35f) * 0.5f },
                        .color = hover ? kTextHover : kBtnText, .fontId = 1u, .size = static_cast<int>(textSize), .text = row.label
                    });
            }
        }

        drawButton(backButton().rect, backButton().label);
    }

    void LobbyUIManager::syncWithWorld() {
    }
}
