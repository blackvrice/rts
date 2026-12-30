#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/command/UICommand.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/Rect.hpp"
#include "core/render/RenderCommand.hpp"
#include "platform/interforyta/HudWidgets.hpp"
#include "platform/win32/Win32Window.hpp"

namespace rts::core::command {
    class UICommandBus;
}

namespace rts::platform::interforyta {
    // The in-game console: resources, minimap, selection panel and command card.
    // Immediate mode: every frame draws from the render queue's snapshot and turns the
    // mouse edges of that frame into UI commands.
    class HudOverlay {
    public:
        explicit HudOverlay(core::command::UICommandBus& uiBus);

        // Screen areas whose mouse input belongs to the HUD, in pixels. `scale` is that of the HUD (HudMetrics.hpp).
        static std::vector<core::model::Rect> areas(const Vector2D& screen, float scale, int idleWorkers);

        // `notice` is a line shown over the world, just above the console; it may be empty.
        // `liveSprite` is the world sprite of the selected unit as it looks in this frame, shown
        // as its portrait so the panel plays the same animation. Its texture may be null.
        // The button of the idle workers is there only while there are some.
        void draw(UiCanvas& canvas, const win32::MouseFrame& mouse,
                  const core::render::UpdateHudResources& resources,
                  const core::render::UpdateHudSelection& selection,
                  const core::render::UpdateMinimap& minimap, const core::render::UpdateHudNotice& notice,
                  const TextureRegion& liveSprite, int idleWorkers, float scale);

    private:
        struct Layout {
            hud::Box console, minimap, status, command, idleWorkers;
            bool compact;
        };
        struct Button {
            bool clicked = false;
            bool hovered = false;
            bool held = false;
        };
        struct CommandButton {
            // What a click does: fire a gameplay action, open/close the worker build
            // submenu (its state is GameUIManager's), arm a specific building, or train a
            // specific unit.
            enum class Kind { Action, OpenBuildMenu, OpenResearchMenu, SelectBuild, CloseBuildMenu, SelectTrain, SelectFusion,
                              SelectAbility };
            std::string label;
            std::string iconKey;       // data/animations.json key, e.g. command.move
            std::string hotkey;        // matches starCraftHotkeyAction
            Kind kind = Kind::Action;
            core::command::GameplayInputAction action{};
            core::type::TypeId target{};  // the building, unit or ability of the kinds that select one
            bool locked = false;       // greyed out; a click only asks why
            // Points into the selection of this frame; null for the plain commands.
            const core::render::HudTooltip* tooltip = nullptr;
            bool runsItself = false;   // an ability that needs no click
        };

        static Layout layout(const Vector2D& screen, float scale);

        // Clicks need the press and the release on the same button.
        Button button(const std::string& id, const hud::Box& box);

        void drawResources(UiCanvas& canvas, const core::render::UpdateHudResources& shown) const;
        void drawIdleWorkers(UiCanvas& canvas, const hud::Box& box, int count);
        void drawMinimapPanel(UiCanvas& canvas, const hud::Box& panel, const core::render::UpdateMinimap& minimap);
        void drawPortraitGrid(UiCanvas& canvas, const hud::Box& status, const core::render::UpdateHudSelection& selection);
        void drawSingleSelection(UiCanvas& canvas, const hud::Box& status, bool compact,
                                 const core::render::UpdateHudSelection& selection,
                                 const TextureRegion& liveSprite);
        // What a building trains and how far it is, from the upper left corner of the area down.
        void drawProduction(UiCanvas& canvas, const hud::Box& area, const core::render::UpdateHudSelection& selection);
        void drawCommandCard(UiCanvas& canvas, const hud::Box& panel, const core::render::UpdateHudSelection& selection);
        std::vector<CommandButton> commandButtons(const core::render::UpdateHudSelection& selection) const;
        static CommandButton trainButton(const core::render::HudTrainOption& option,
                                         CommandButton::Kind kind = CommandButton::Kind::SelectTrain);
        static core::render::HudTooltip tooltipOf(const CommandButton& command);
        void activate(const CommandButton& command);

        core::command::UICommandBus& m_uiBus;
        win32::MouseFrame m_mouse;
        std::string m_heldId;           // button that received the current press
        Vector2D m_lastMinimapDrag;
        std::optional<core::render::HudTooltip> m_tooltip;  // of the button under the mouse in this frame
    };
}
