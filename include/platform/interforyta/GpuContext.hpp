#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <graphics-ui/sdk/renderer.hpp>
#include <graphoryta/Device.hpp>

namespace rts::platform::interforyta {
    // Any SDK failure while setting up or drawing a frame. The render manager reports
    // it once and closes the game instead of leaving a frozen fullscreen window.
    class GpuError final : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
    };

    namespace detail {
        inline const std::string& errorText(const graphoryta::Error& error) { return error.message; }
        inline const std::string& errorText(const graphics_ui::sdk::Error& error) { return error.message; }
        inline std::string errorText(const graphics_ui::core::ErrorCode code) {
            return "core error " + std::to_string(static_cast<int>(code));
        }
    }

    // Unwraps a std::expected from either SDK, naming the step that failed.
    template<typename Result>
    decltype(auto) require(Result&& result, const char* step) {
        if (!result) {
            throw GpuError(std::string(step) + ": " + std::string(detail::errorText(result.error())));
        }
        if constexpr (!std::is_void_v<typename std::remove_cvref_t<Result>::value_type>) {
            return typename std::remove_cvref_t<Result>::value_type(std::move(*result));
        }
    }

    // The D3D12 device, the window swapchain and the Interforyta renderer sharing them.
    class GpuContext {
    public:
        GpuContext(void* window, int width, int height);
        ~GpuContext();

        GpuContext(const GpuContext&) = delete;
        GpuContext& operator=(const GpuContext&) = delete;

        graphoryta::Device& device() { return *m_device; }
        graphics_ui::sdk::Renderer& ui() { return *m_ui; }

        void resize(int width, int height);
        // Before each frame: waits until the display has room for one more.
        void waitForFrame();
        // Draws the list over the whole backbuffer and presents it.
        void present(const graphics_ui::core::DisplayList& list);

    private:
        std::shared_ptr<graphoryta::Device> m_device;
        std::unique_ptr<graphoryta::SwapChain> m_swapChain;
        std::unique_ptr<graphics_ui::sdk::Renderer> m_ui;
    };
}
