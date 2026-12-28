//
// Created by black on 25. 12. 22..
//

#pragma once
namespace rts::core::command {
    class UICommandBus;
}

namespace rts::platform {
    // Presentation is not part of this interface: the render manager owns the
    // swapchain and presents at the end of execute().
    class IWindow {
    public:
        explicit IWindow(core::command::UICommandBus& bus)
      : m_bus(bus) {}
        virtual ~IWindow() = default;

        virtual bool isOpen() const = 0;
        // Ends the game: the main loop runs while the window is open.
        virtual void close() = 0;
        virtual void pollEvents() = 0;
        virtual void* getNativeHandle() = 0;
    protected:
        core::command::UICommandBus& m_bus;
    };
}
