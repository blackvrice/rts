#include "platform/interforyta/InterforytaRenderManager.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "core/app/SessionContext.hpp"
#include "core/command/AudioCommand.hpp"
#include "core/command/AudioCommandBus.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderContext.hpp"
#include "core/render/RenderQueue.hpp"
#include "platform/win32/Win32Window.hpp"

namespace rts::platform::interforyta {
    namespace render = core::render;

    namespace {
        // 0xRRGGBBAA
        UiColor fromRgba(const std::uint32_t c) {
            return {static_cast<std::uint8_t>(c >> 24), static_cast<std::uint8_t>(c >> 16),
                    static_cast<std::uint8_t>(c >> 8), static_cast<std::uint8_t>(c)};
        }

        // Data the HUD needs from anywhere in the queue.
        struct HudState {
            const render::UpdateHudResources* resources = nullptr;
            const render::UpdateHudSelection* selection = nullptr;
            const render::UpdateMinimap* minimap = nullptr;
            int idleWorkers = 0;
            render::UpdateHudNotice notice;
            const render::UpdateGameMenu* menu = nullptr;  // only while the match stands still
            std::optional<render::DrawSprite> liveSprite;
            std::string cursor = "default";
            float animationSpeed = 1.0f;

            // Menu scenes push no HUD data, so the console must not cover them.
            bool visible() const { return resources || selection; }
        };

        HudState collectHud(const render::RenderQueue& queue) {
            HudState state;
            for (const auto& command : queue.commands()) {
                if (const auto* resources = std::get_if<render::UpdateHudResources>(&command.data)) {
                    if (!state.resources) state.resources = resources;
                } else if (const auto* selection = std::get_if<render::UpdateHudSelection>(&command.data)) {
                    if (!state.selection) state.selection = selection;
                } else if (const auto* minimap = std::get_if<render::UpdateMinimap>(&command.data)) {
                    if (!state.minimap) state.minimap = minimap;
                } else if (const auto* idle = std::get_if<render::UpdateIdleWorkers>(&command.data)) {
                    state.idleWorkers = idle->count;
                } else if (const auto* notice = std::get_if<render::UpdateHudNotice>(&command.data)) {
                    state.notice = *notice;
                } else if (const auto* menu = std::get_if<render::UpdateGameMenu>(&command.data)) {
                    state.menu = menu;
                } else if (const auto* animation = std::get_if<render::SetAnimationSpeed>(&command.data)) {
                    state.animationSpeed = animation->speed;
                } else if (const auto* cursor = std::get_if<render::UpdateHudCursor>(&command.data)) {
                    state.cursor = cursor->cursorKey;
                } else if (const auto* sprite = std::get_if<render::DrawSprite>(&command.data);
                           sprite && sprite->showInHud && !state.liveSprite &&
                           command.layer == render::RenderLayer::World) {
                    state.liveSprite = *sprite;
                }
            }
            return state;
        }
    }

    InterforytaRenderManager::InterforytaRenderManager(std::shared_ptr<win32::Win32Window> window,
                                                       core::command::UICommandBus& uiBus,
                                                       core::command::AudioCommandBus& audioBus)
        : m_window(std::move(window)), m_audioBus(audioBus),
          m_gpu(m_window->getNativeHandle(), m_window->width(), m_window->height()),
          m_textures(m_gpu), m_scene(m_gpu, m_textures), m_canvas(m_gpu, m_textures), m_hud(uiBus),
          m_width(m_window->width()), m_height(m_window->height()) {
    }

    void InterforytaRenderManager::execute(const render::RenderQueue& queue, const render::RenderContext& context) {
        if (!m_window->isOpen()) {
            return;
        }
        if (m_window->width() <= 0 || m_window->height() <= 0) {
            // Minimized: nothing to present to, and no vsync to pace the loop.
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            return;
        }
        try {
            drawFrame(queue, context);
        } catch (const GpuError& error) {
            std::cerr << "render failed, closing the game: " << error.what() << '\n';
            m_window->close();
        }
    }

    void InterforytaRenderManager::drawFrame(const render::RenderQueue& queue, const render::RenderContext& context) {
        if (m_window->width() != m_width || m_window->height() != m_height) {
            m_width = m_window->width();
            m_height = m_window->height();
            m_gpu.resize(m_width, m_height);
        }
        m_gpu.waitForFrame();
        const Vector2D screen{static_cast<float>(m_width), static_cast<float>(m_height)};
        auto& camera = context.camera();
        camera.setViewportSize(screen);
        const Vector2D origin = camera.position();

        const HudState hud = collectHud(queue);
        m_scene.advanceAnimation(hud.menu ? 0.0f : hud.animationSpeed);
        m_scene.begin(m_width, m_height, origin);
        m_canvas.begin(m_width, m_height);
        m_scene.drawTileGrid();

        // The world is one image under the whole UI. Its content is recorded below; only
        // the texture identity is needed here.
        m_canvas.image(m_scene.target(), {0.0f, 0.0f}, screen);

        const auto drawLayer = [&](const render::RenderLayer layer) {
            const bool world = layer == render::RenderLayer::World;
            for (const auto& command : queue.commands()) {
                if (command.layer != layer) {
                    continue;
                }
                std::visit([&](const auto& data) {
                    using T = std::decay_t<decltype(data)>;
                    if constexpr (std::is_same_v<T, render::DrawText>) {
                        // World labels go to the UI pass too, above every sprite but below the fog.
                        m_canvas.text(data.fontId, static_cast<float>(data.size),
                                      world ? data.pos - origin : data.pos, fromRgba(data.color), data.text,
                                      data.centered ? UiCanvas::Align::Center : UiCanvas::Align::Left);
                    } else if constexpr (std::is_same_v<T, render::DrawRect>) {
                        if (world) {
                            m_scene.draw(data);
                            return;
                        }
                        const Vector2D min{data.rect.left(), data.rect.top()};
                        const Vector2D max{data.rect.right(), data.rect.bottom()};
                        m_canvas.fill(min, max, fromRgba(data.color));
                        // The 1px outline lies outside the rect.
                        m_canvas.frame({min.x - 1.0f, min.y - 1.0f}, {max.x + 1.0f, max.y + 1.0f},
                                       fromRgba(data.border_color));
                    } else if constexpr (std::is_same_v<T, render::DrawSprite> ||
                                         std::is_same_v<T, render::DrawCircle> ||
                                         std::is_same_v<T, render::DrawShadow> ||
                                         std::is_same_v<T, render::DrawDashedLine> ||
                                         std::is_same_v<T, render::DrawFlag> ||
                                         std::is_same_v<T, render::DrawTerrain>) {
                        m_scene.draw(data);
                    } else if constexpr (std::is_same_v<T, render::DrawFog>) {
                        // The game emits the fog last, so it shrouds everything before it.
                        if (m_scene.draw(data)) {
                            m_canvas.image(m_scene.fogMask(), {0.0f, 0.0f}, screen);
                        }
                    } else if constexpr (std::is_same_v<T, render::PlaySound>) {
                        m_audioBus.push(std::make_unique<core::command::PlayCueCommand>(data.cue, data.volume));
                    } else if constexpr (std::is_same_v<T, render::SetVolume>) {
                        m_audioBus.push(std::make_unique<core::command::SetMasterVolumeCommand>(data.volume));
                    }
                    // Update* commands carry HUD data and were read by collectHud.
                }, command.data);
            }
        };
        drawLayer(render::RenderLayer::World);
        m_scene.useScreenSpace();
        drawLayer(render::RenderLayer::UI);

        const float scale = core::app::SessionContext::instance().settings().hudScale(screen);
        auto mouse = m_window->takeMouseFrame();
        const bool menuOpen = hud.menu && !hud.menu->buttons.empty();
        if (hud.menu) {
            hud::drawGameMenu(m_canvas, *hud.menu);
            m_canvas.setScale(1.0f);
        }
        if (hud.visible()) {
            if (menuOpen) {
                // The menu has the mouse. The console sees it let go outside, so that nothing
                // stays pressed or lit there.
                mouse = {};
                mouse.leftReleased = true;
                mouse.position = mouse.leftReleasePosition = {-1.0f, -1.0f};
            }
            TextureRegion portrait;
            if (hud.liveSprite) {
                portrait.texture = m_textures.load(hud.liveSprite->texturePath);
                if (portrait.texture) {
                    portrait.source = m_scene.currentFigure(*portrait.texture, *hud.liveSprite);
                }
            }
            m_hud.draw(m_canvas, mouse,
                       hud.resources ? *hud.resources : render::UpdateHudResources{},
                       hud.selection ? *hud.selection : render::UpdateHudSelection{},
                       hud.minimap ? *hud.minimap : render::UpdateMinimap{}, hud.notice, portrait,
                       hud.idleWorkers, scale);
            m_window->setHudAreas(menuOpen ? std::vector<core::model::Rect>{}
                                           : HudOverlay::areas(screen, scale, hud.idleWorkers));
        } else {
            m_window->setHudAreas({});
        }
        m_canvas.setScale(1.0f);
        drawCursor(hud.cursor);

        m_scene.finish();
        m_gpu.present(m_canvas.finish());
    }

    void InterforytaRenderManager::drawCursor(const std::string& cursorKey) {
        // Cursor texture resolved from data ("cursor.<key>" in animations.json).
        const auto* clip = core::data::DataRegistry::global().sprite("cursor." + cursorKey);
        TextureAsset* texture = clip ? m_textures.load(clip->texture) : nullptr;
        if (!texture) {
            return;
        }
        // The anchor is the point of the picture that clicks.
        const Vector2D min = m_window->mousePosition() - Vector2D{clip->anchorX, clip->anchorY};
        m_canvas.image(texture, min, min + Vector2D{clip->displayW, clip->displayH});
    }
}
