#pragma once

#include <cstdint>
#include <memory>
#include <utility>

#include <core/command/Command.hpp>

#include "core/model/Event.hpp"
#include "core/model/Key.hpp"
#include "core/model/Vector2D.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::manager {
    class ILogicManager;
}

namespace rts::core::command {
    // =========================================================
    // Base UICommand
    // =========================================================
    class UICommand : public Command {
    public:
        virtual ~UICommand() = default;
    };

    using UICommandPtr = std::unique_ptr<UICommand>;

    // =========================================================
    // Mouse
    // =========================================================
    class MouseLeftPressedCommand final : public UICommand {
    public:
        explicit MouseLeftPressedCommand(core::model::Vector2D position)
            : m_position(position) {
        }

        core::model::Vector2D position() const noexcept { return m_position; }

    private:
        core::model::Vector2D m_position;
    };

    class MouseRightPressedCommand final : public UICommand {
    public:
        explicit MouseRightPressedCommand(core::model::Vector2D position)
            : m_position(position) {
        }

        core::model::Vector2D position() const noexcept { return m_position; }

    private:
        core::model::Vector2D m_position;
    };

    class MouseLeftReleasedCommand final : public UICommand {
    public:
        MouseLeftReleasedCommand(core::model::Vector2D position)
            : m_position(position) {
        }

        core::model::Vector2D position() const noexcept { return m_position; }

    private:
        core::model::Vector2D m_position;
    };

    class MouseRightReleasedCommand final : public UICommand {
    public:
        MouseRightReleasedCommand(core::model::Vector2D position)
            : m_position(position) {
        }

        core::model::Vector2D position() const noexcept { return m_position; }

    private:
        core::model::Vector2D m_position;
    };

    class MouseMoveCommand final : public UICommand {
    public:
        explicit MouseMoveCommand(core::model::Vector2D position, bool overHud = false)
            : m_position(position), m_overHud(overHud) {
        }

        core::model::Vector2D position() const noexcept { return m_position; }
        // The HUD covers the world there, so the cursor points at nothing in it.
        bool isOverHud() const noexcept { return m_overHud; }

    private:
        core::model::Vector2D m_position;
        bool m_overHud;
    };

    // =========================================================
    // Keyboard
    // =========================================================
    class KeyPressedCommand final : public UICommand {
    public:
        explicit KeyPressedCommand(
            core::model::Key code,
            core::model::Scan scancode,
            core::model::KeyModifier mods,
            bool repeated = false
        ) : m_code(code), m_scancode(scancode), m_mods(mods), m_repeated(repeated) {
        }

        core::model::Key getCode() const { return m_code; }
        core::model::Scan getScanCode() const { return m_scancode; }
        core::model::KeyModifier getMods() const { return m_mods; }
        // Sent again by the system because the key is held down.
        bool isRepeated() const { return m_repeated; }

    private:
        core::model::Key m_code;
        core::model::Scan m_scancode;
        core::model::KeyModifier m_mods;
        bool m_repeated;
    };

    class KeyReleasedCommand final : public UICommand {
    public:
        explicit KeyReleasedCommand(
            core::model::Key code,
            core::model::Scan scancode,
            core::model::KeyModifier mods
        ) : m_code(code), m_scancode(scancode), m_mods(mods) {
        }

        core::model::Key getCode() const { return m_code; }
        core::model::Scan getScanCode() const { return m_scancode; }
        core::model::KeyModifier getMods() const { return m_mods; }

    private:
        core::model::Key m_code;
        core::model::Scan m_scancode;
        core::model::KeyModifier m_mods;
    };

    class TextEnteredCommand final : public UICommand {
    public:
        explicit TextEnteredCommand(char32_t ch)
            : m_char(ch) {
        }

        char32_t getChar() const { return m_char; }

    private:
        char32_t m_char;
    };

    // =========================================================
    // Gameplay Intent
    // =========================================================
    enum class GameplayInputAction : std::uint8_t {
        Move,
        Stop,
        HoldPosition,
        Attack,
        AttackMove,
        Patrol,
        TrainUnit,
        Build,
        CancelProduction,
        Gather,
        ReturnResource,
        Repair,
        UseAbility,
        Split,
        AutoRepair,
        Descend,
        HoldPacts,
        MendBuilding,
        CallLaborer
    };

    class GameplayInputCommand final : public UICommand {
    public:
        explicit GameplayInputCommand(GameplayInputAction action)
            : m_action(action) {
        }

        GameplayInputAction action() const noexcept { return m_action; }

    private:
        GameplayInputAction m_action;
    };

    // A click on the minimap, in normalized 0..1 world coordinates. The left button
    // recenters the camera; the right button issues a world order at that point.
    class MinimapCommand final : public UICommand {
    public:
        // A drag is the left button moved on after it was pressed.
        MinimapCommand(float u, float v, bool rightButton, bool drag = false)
            : m_u(u), m_v(v), m_right(rightButton), m_drag(drag) {}

        float u() const noexcept { return m_u; }
        float v() const noexcept { return m_v; }
        bool isRight() const noexcept { return m_right; }
        bool isDrag() const noexcept { return m_drag; }

    private:
        float m_u;
        float m_v;
        bool m_right;
        bool m_drag;
    };

    // The button of the idle workers: selects the next one of them.
    class SelectIdleWorkerCommand final : public UICommand {
    };

    // The Build button of a worker opens its submenu, Research the second page of it, and Cancel
    // closes it.
    class ShowBuildMenuCommand final : public UICommand {
    public:
        explicit ShowBuildMenuCommand(bool open, bool research = false)
            : m_open(open), m_research(research) {}

        bool open() const noexcept { return m_open; }
        bool research() const noexcept { return m_research; }

    private:
        bool m_open;
        bool m_research;
    };

    // Chosen from a worker's build submenu: arm placement of this building type.
    class BuildMenuSelectCommand final : public UICommand {
    public:
        explicit BuildMenuSelectCommand(core::type::TypeId building)
            : m_building(building) {}

        core::type::TypeId building() const noexcept { return m_building; }

    private:
        core::type::TypeId m_building;
    };

    // Clicking a portrait in the multi-selection list selects that single entity.
    class SelectEntityUICommand final : public UICommand {
    public:
        SelectEntityUICommand(std::uint32_t index, std::uint32_t generation)
            : m_index(index), m_generation(generation) {}

        std::uint32_t index() const noexcept { return m_index; }
        std::uint32_t generation() const noexcept { return m_generation; }

    private:
        std::uint32_t m_index;
        std::uint32_t m_generation;
    };

    // Chosen from a production building's command card: train this unit type.
    class TrainMenuSelectCommand final : public UICommand {
    public:
        explicit TrainMenuSelectCommand(core::type::TypeId unit)
            : m_unit(unit) {}

        core::type::TypeId unit() const noexcept { return m_unit; }

    private:
        core::type::TypeId m_unit;
    };

    // Chosen from the commands of selected spirits: join in pairs and become this kind.
    class FuseMenuSelectCommand final : public UICommand {
    public:
        explicit FuseMenuSelectCommand(core::type::TypeId kind)
            : m_kind(kind) {}

        core::type::TypeId kind() const noexcept { return m_kind; }

    private:
        core::type::TypeId m_kind;
    };

    // The button of an ability: use it, or with the right button leave it to the units themselves.
    class AbilitySelectCommand final : public UICommand {
    public:
        AbilitySelectCommand(const core::type::TypeId ability, const bool toggles)
            : m_ability(ability), m_toggles(toggles) {}

        core::type::TypeId ability() const noexcept { return m_ability; }
        bool toggles() const noexcept { return m_toggles; }

    private:
        core::type::TypeId m_ability;
        bool m_toggles;
    };

    class ChangeUILogicSourceCommand final : public UICommand {
    public:
        explicit ChangeUILogicSourceCommand(
            std::shared_ptr<manager::ILogicManager> logicManager)
            : m_logicManager(std::move(logicManager)) {}

        const std::shared_ptr<manager::ILogicManager>& logic() const {
            return m_logicManager;
        }

    private:
        std::shared_ptr<manager::ILogicManager> m_logicManager;
    };
} // namespace rts::command
