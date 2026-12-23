#pragma once

#include <memory>
#include <string>

#include "core/render/IRenderManager.hpp"
#include "platform/interforyta/GpuContext.hpp"
#include "platform/interforyta/HudOverlay.hpp"
#include "platform/interforyta/SceneRenderer.hpp"
#include "platform/interforyta/TextureStore.hpp"
#include "platform/interforyta/UiCanvas.hpp"

namespace rts::core::command {
    class AudioCommandBus;
    class UICommandBus;
}

namespace rts::platform::win32 {
    class Win32Window;
}

namespace rts::platform::interforyta {
    // Turns the render queue into a frame: World layer through SceneRenderer, then the
    // UI layer, HUD and cursor through an Interforyta display list on top of it.
    class InterforytaRenderManager final : public core::render::IRenderManager {
    public:
        // Shares the window: the swapchain is bound to it, and the DI container destroys
        // its singletons in no particular order.
        InterforytaRenderManager(std::shared_ptr<win32::Win32Window> window, core::command::UICommandBus& uiBus,
                                 core::command::AudioCommandBus& audioBus);

        void execute(const core::render::RenderQueue& queue, const core::render::RenderContext& context) override;

    private:
        void drawFrame(const core::render::RenderQueue& queue, const core::render::RenderContext& context);
        void drawCursor(const std::string& cursorKey);

        std::shared_ptr<win32::Win32Window> m_window;
        core::command::AudioCommandBus& m_audioBus;
        // Declared in dependency order; destroyed in reverse, the device last.
        GpuContext m_gpu;
        TextureStore m_textures;
        SceneRenderer m_scene;
        UiCanvas m_canvas;
        HudOverlay m_hud;
        int m_width;
        int m_height;
    };
}
