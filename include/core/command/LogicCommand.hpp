#pragma once

#include <memory>
#include <string>
#include <cstdint>



#include "Command.hpp"
#include "core/ecs/EntityId.hpp"
#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::manager {
    class ILogicManager;
}

namespace rts::core::command {
    // =========================================================
    // Base LogicCommand
    // =========================================================
    class LogicCommand : public Command {
    public:
        ~LogicCommand() override = default;
    };

    using LogicCommandPtr = std::unique_ptr<LogicCommand>;

    // =========================================================
    // Scene / Game State
    // =========================================================
    class SceneChangeCommand final : public LogicCommand {
    public:
        explicit SceneChangeCommand(std::string sceneName)
            : m_sceneName(std::move(sceneName)) {
        }

        const std::string &sceneName() const noexcept { return m_sceneName; }

    private:
        std::string m_sceneName;
    };

    // Stops the match between two ticks: until it is resumed no tick runs and no order counts.
    class PauseGameCommand final : public LogicCommand {
    };

    // Changes how fast the ticks follow each other. It is no order: it counts in a pause and in a
    // replay too, and is not recorded.
    class SetGameSpeedCommand final : public LogicCommand {
    public:
        explicit SetGameSpeedCommand(const int percent) : m_percent(percent) {
        }
        int percent() const noexcept { return m_percent; }

    private:
        int m_percent;
    };

    // Resets the match to its initial state (handled only once the game is over).
    class RestartCommand final : public LogicCommand {
    };

    // Quick-save / quick-load the current match to a fixed slot (F5 / F9).
    class SaveGameCommand final : public LogicCommand {
    };
    class LoadGameCommand final : public LogicCommand {
    };

    // Replay: toggle recording (writes the log on stop), or restart + play back the
    // saved replay (F6 / F7).
    class ToggleRecordCommand final : public LogicCommand {
    };
    class PlayReplayCommand final : public LogicCommand {
    };

    // The local player gives up, which decides the match as a defeat.
    class SurrenderCommand final : public LogicCommand {
    };

    // Leave the current match: the logic layer saves the recorded replay, then the
    // scene returns to the lobby.
    class QuitToLobbyCommand final : public LogicCommand {
    };

    class ResumeGameCommand final : public LogicCommand {
    };

    class ToggleDebugDrawCommand final : public LogicCommand {
    };

    // =========================================================
    // Selection
    // =========================================================
    class SelectCommand final : public LogicCommand {
    public:
        // additive = shift held (add/toggle into the current selection).
        // sameType = ctrl-click or double-click (select all units of that type).
        SelectCommand(const core::model::Vector2D &first, const core::model::Vector2D &second,
                      bool additive = false, bool sameType = false)
            : m_area(first, second), m_additive(additive), m_sameType(sameType) {
        }

        core::model::Rect area() const noexcept { return m_area; }
        bool additive() const noexcept { return m_additive; }
        bool sameType() const noexcept { return m_sameType; }

    private:
        core::model::Rect m_area;
        bool m_additive { false };
        bool m_sameType { false };
    };

    class SelectUnitCommand final : public LogicCommand {
    public:
        explicit SelectUnitCommand(int unitId)
            : m_unitId(unitId) {
        }

        int unitId() const noexcept { return m_unitId; }

    private:
        int m_unitId;
    };

    class ClearSelectionCommand final : public LogicCommand {
    };

    // Selects exactly one entity by handle (clicking a multi-selection portrait).
    class SelectEntityCommand final : public LogicCommand {
    public:
        SelectEntityCommand(std::uint32_t index, std::uint32_t generation)
            : m_index(index), m_generation(generation) {}

        std::uint32_t index() const noexcept { return m_index; }
        std::uint32_t generation() const noexcept { return m_generation; }

    private:
        std::uint32_t m_index;
        std::uint32_t m_generation;
    };

    // Selects the local player's whole army.
    class SelectArmyCommand final : public LogicCommand {
    };

    // =========================================================
    // Unit Orders
    // =========================================================
    class MoveCommand final : public LogicCommand {
    public:
        MoveCommand(core::model::Vector2D target, bool append = false)
            : m_target(target), m_append(append) {
        }

        core::model::Vector2D target() const noexcept { return m_target; }
        bool append() const noexcept { return m_append; }

    private:
        core::model::Vector2D m_target;
        bool m_append { false };
    };

    class StopCommand final : public LogicCommand {
    public:
        explicit StopCommand(int unitId)
            : m_unitId(unitId) {
        }

        int unitId() const noexcept { return m_unitId; }

    private:
        int m_unitId;
    };

    class HoldPositionCommand final : public LogicCommand {
    public:
        explicit HoldPositionCommand(int unitId)
            : m_unitId(unitId) {
        }

        int unitId() const noexcept { return m_unitId; }

    private:
        int m_unitId;
    };

    class AttackCommand final : public LogicCommand {
    public:
        // targetEntityId optionally names the exact element under the cursor; the
        // logic prefers it over positional resolution when it is a live, valid
        // target near the click (see GameLogicManager::handleAttackCommand).
        explicit AttackCommand(core::model::Vector2D target, bool append = false,
                               core::ecs::EntityId targetEntityId = core::ecs::InvalidEntityId)
            : m_target(target), m_targetEntityId(targetEntityId),
              m_hasWorldTarget(true), m_append(append) {
        }

        AttackCommand(int unitId, int targetId, bool append = false)
            : m_unitId(unitId), m_targetId(targetId), m_append(append) {
        }

        int unitId() const noexcept { return m_unitId; }
        int targetId() const noexcept { return m_targetId; }
        core::ecs::EntityId targetEntityId() const noexcept { return m_targetEntityId; }
        core::model::Vector2D target() const noexcept { return m_target; }
        bool hasWorldTarget() const noexcept { return m_hasWorldTarget; }
        bool append() const noexcept { return m_append; }

    private:
        int m_unitId { -1 };
        int m_targetId { -1 };
        core::ecs::EntityId m_targetEntityId { core::ecs::InvalidEntityId };
        core::model::Vector2D m_target {};
        bool m_hasWorldTarget { false };
        bool m_append { false };
    };

    class AttackMoveCommand final : public LogicCommand {
    public:
        AttackMoveCommand(int unitId, core::model::Vector2D target)
            : m_unitId(unitId), m_target(target) {
        }

        int unitId() const noexcept { return m_unitId; }
        core::model::Vector2D target() const noexcept { return m_target; }

    private:
        int m_unitId;
        core::model::Vector2D m_target;
    };

    class PatrolCommand final : public LogicCommand {
    public:
        PatrolCommand(int unitId, core::model::Vector2D from, core::model::Vector2D to)
            : m_unitId(unitId), m_from(from), m_to(to) {
        }

        int unitId() const noexcept { return m_unitId; }
        core::model::Vector2D from() const noexcept { return m_from; }
        core::model::Vector2D to() const noexcept { return m_to; }

    private:
        int m_unitId;
        core::model::Vector2D m_from;
        core::model::Vector2D m_to;
    };

    // =========================================================
    // Production / Build
    // =========================================================
    class TrainUnitCommand final : public LogicCommand {
    public:
        // An invalid unit stands for the building's default unit.
        explicit TrainUnitCommand(int buildingId, core::type::TypeId unit = {})
            : m_buildingId(buildingId), m_unit(unit) {
        }

        int buildingId() const noexcept { return m_buildingId; }
        core::type::TypeId unit() const noexcept { return m_unit; }

    private:
        int m_buildingId;
        core::type::TypeId m_unit;
    };

    class BuildCommand final : public LogicCommand {
    public:
        BuildCommand(core::type::TypeId building, core::model::Vector2D position)
            : m_building(building), m_position(position) {
        }

        core::type::TypeId building() const noexcept { return m_building; }
        core::model::Vector2D position() const noexcept { return m_position; }

    private:
        core::type::TypeId m_building;
        core::model::Vector2D m_position;
    };

    class ControlGroupSelectCommand final : public LogicCommand {
    public:
        explicit ControlGroupSelectCommand(uint16_t groupId) : m_groupId(groupId) {
        }

        uint16_t groupId() const noexcept { return m_groupId; }

    private:
        uint16_t m_groupId;
    };

    class ControlGroupAssignCommand final : public LogicCommand {
    public:
        explicit ControlGroupAssignCommand(uint16_t groupId) : m_groupId(groupId) {
        }

        uint16_t groupId() const noexcept { return m_groupId; }

    private:
        uint16_t m_groupId;
    };

    class ControlGroupAddCommand final : public LogicCommand {
    public:
        explicit ControlGroupAddCommand(uint16_t groupId) : m_groupId(groupId) {
        }

        uint16_t groupId() const noexcept { return m_groupId; }

    private:
        uint16_t m_groupId;
    };

    // The selected spirits join in pairs and become units of this kind.
    class FuseCommand final : public LogicCommand {
    public:
        explicit FuseCommand(core::type::TypeId kind) : m_kind(kind) {
        }

        core::type::TypeId kind() const noexcept { return m_kind; }

    private:
        core::type::TypeId m_kind;
    };

    // The selected fused spirits part again.
    class SplitCommand final : public LogicCommand {
    };

    class CancelProductionCommand final : public LogicCommand {
    public:
        explicit CancelProductionCommand(int buildingId)
            : m_buildingId(buildingId) {
        }

        int buildingId() const noexcept { return m_buildingId; }

    private:
        int m_buildingId;
    };

    // =========================================================
    // Resource
    // =========================================================
    class GatherCommand final : public LogicCommand {
    public:
        explicit GatherCommand(core::model::Vector2D target)
            : m_target(target), m_hasWorldTarget(true) {
        }

        GatherCommand(int workerId, int resourceId)
            : m_workerId(workerId), m_resourceId(resourceId) {
        }

        int workerId() const noexcept { return m_workerId; }
        int resourceId() const noexcept { return m_resourceId; }
        core::model::Vector2D target() const noexcept { return m_target; }
        bool hasWorldTarget() const noexcept { return m_hasWorldTarget; }

    private:
        int m_workerId { -1 };
        int m_resourceId { -1 };
        core::model::Vector2D m_target {};
        bool m_hasWorldTarget { false };
    };

    class ReturnResourceCommand final : public LogicCommand {
    public:
        explicit ReturnResourceCommand(int workerId)
            : m_workerId(workerId) {
        }

        int workerId() const noexcept { return m_workerId; }

    private:
        int m_workerId;
    };

    class RepairCommand final : public LogicCommand {
    public:
        explicit RepairCommand(core::model::Vector2D target, bool append = false)
            : m_target(target), m_append(append) {
        }

        core::model::Vector2D target() const noexcept { return m_target; }
        bool append() const noexcept { return m_append; }

    private:
        core::model::Vector2D m_target;
        bool m_append;
    };

    // Whether the selected buildings send workers to damaged machines by themselves.
    class AutoRepairCommand final : public LogicCommand {
    public:
        explicit AutoRepairCommand(const bool on) : m_on(on) {}

        bool on() const noexcept { return m_on; }

    private:
        bool m_on;
    };

    // One of the selected buildings gets HP back at once, for what its race pays (BuildingMendSystem).
    class MendBuildingCommand final : public LogicCommand {};

    // The first selected worker that can calls one more to help for a while (RemainsSystem).
    class CallLaborerCommand final : public LogicCommand {};

    // Lets waiting pacts come down there through a selected rift gate.
    class DescendCommand final : public LogicCommand {
    public:
        explicit DescendCommand(const core::model::Vector2D target) : m_target(target) {}

        core::model::Vector2D target() const noexcept { return m_target; }

    private:
        core::model::Vector2D m_target;
    };

    // Whether the player's pacts wait for a rift instead of being called in by the throne.
    class HoldPactsCommand final : public LogicCommand {
    public:
        explicit HoldPactsCommand(const bool on) : m_on(on) {}

        bool on() const noexcept { return m_on; }

    private:
        bool m_on;
    };

    // =========================================================
    // Ability
    // =========================================================
    // One of the selected units that have it uses the ability there, or on whoever stands there.
    class UseAbilityCommand final : public LogicCommand {
    public:
        UseAbilityCommand(const core::type::TypeId ability, const core::model::Vector2D target)
            : m_ability(ability), m_target(target) {}

        core::type::TypeId ability() const noexcept { return m_ability; }
        core::model::Vector2D target() const noexcept { return m_target; }

    private:
        core::type::TypeId m_ability;
        core::model::Vector2D m_target;
    };

    // Whether the selected units use the ability by themselves (AbilityData::canRunItself).
    class LeaveAbilityCommand final : public LogicCommand {
    public:
        LeaveAbilityCommand(const core::type::TypeId ability, const bool on) : m_ability(ability), m_on(on) {}

        core::type::TypeId ability() const noexcept { return m_ability; }
        bool on() const noexcept { return m_on; }

    private:
        core::type::TypeId m_ability;
        bool m_on;
    };

    // =========================================================
    // Tick / Network
    // =========================================================
    class TickCommand final : public LogicCommand {
    public:
        explicit TickCommand(uint32_t tick)
            : m_tick(tick) {
        }

        uint32_t tick() const noexcept { return m_tick; }

    private:
        uint32_t m_tick;
    };

    class NetworkCommand final : public LogicCommand {
    public:
        NetworkCommand(uint32_t playerId, LogicCommandPtr payload)
            : m_playerId(playerId), m_payload(std::move(payload)) {
        }

        uint32_t playerId() const noexcept { return m_playerId; }
        const LogicCommand *payload() const noexcept { return m_payload.get(); }

    private:
        uint32_t m_playerId;
        LogicCommandPtr m_payload;
    };


    class ChangeLogicManagerCommand final : public LogicCommand {
    public:
        explicit ChangeLogicManagerCommand(
            std::shared_ptr<manager::ILogicManager> logicManager)
            : m_logicManager(std::move(logicManager)) {
        }

        const std::shared_ptr<manager::ILogicManager> &logic() const {
            return m_logicManager;
        }

    private:
        std::shared_ptr<manager::ILogicManager> m_logicManager;
    };
} // namespace rts::core::command
