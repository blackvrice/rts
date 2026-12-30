#include "platform/interforyta/GpuContext.hpp"

#include <chrono>

#include <graphics-ui/sdk/external_context.hpp>

namespace rts::platform::interforyta {
    namespace sdk = graphics_ui::sdk;

    GpuContext::GpuContext(void* window, const int width, const int height)
        : m_device(require(graphoryta::createDevice(), "Create D3D12 device")) {
        graphoryta::SwapChainDesc chain;
        chain.width = static_cast<std::uint32_t>(width);
        chain.height = static_cast<std::uint32_t>(height);
        chain.vsync = true;
        // Windows hands a window that fills the screen from the compositor to the display about half a
        // second after it opens. With two buffers, or without waitForFrame, the GPU sometimes never got a
        // buffer back from that and the game closed. See DEVELOPMENT_LOG.md, 2026-12-30.
        chain.buffers = 3;
        m_swapChain = require(
            m_device->createSwapChain({graphoryta::SurfaceKind::Win32, window}, chain), "Create swapchain");

        // The device is shared so the world texture can be sampled by the UI without a copy.
        sdk::Options options;
        options.exact_adapter = sdk::AdapterId{sdk::Backend::d3d12, m_device->caps().adapterId.value};
        options.reuse_composition_targets = true;
        options.reuse_upload_buffers = true;
        options.reuse_command_lists = true;
        options.batch_clipped_glyphs = true;
        m_ui = require(sdk::Renderer::createExternal(
            {m_device, &m_device->queue(), sdk::SubmissionOwner::renderer, {}, {}}, options), "Create UI renderer");
    }

    GpuContext::~GpuContext() {
        // Destruction cannot report an error; the resources are released either way.
        (void)m_device->queue().waitIdle();
    }

    void GpuContext::waitForFrame() {
        // Longer than any display's frame. A display that is not ready by then costs a late frame, not the
        // match, so running out of time is no error.
        constexpr std::chrono::milliseconds kLongest { 100 };
        if (const auto ready = m_swapChain->waitForNextFrame(kLongest);
            !ready && ready.error().code != graphoryta::ErrorCode::Timeout) {
            require(ready, "Wait for the display");
        }
    }

    void GpuContext::resize(const int width, const int height) {
        require(m_device->queue().waitIdle(), "Wait before resize");
        require(m_swapChain->resize(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)),
                "Resize swapchain");
    }

    void GpuContext::present(const graphics_ui::core::DisplayList& list) {
        {
            // The backbuffer reference must be gone before the next present or resize.
            const auto backbuffer = require(m_swapChain->acquire(), "Acquire backbuffer");
            require(m_ui->submitExternalSurfaceFrame(list, backbuffer, {0, 0, 0, 255}), "Draw UI frame");
        }
        require(m_swapChain->present(), "Present");
    }
}
