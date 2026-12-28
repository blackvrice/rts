#pragma once

#include "core/model/Vector2D.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::command {
    class AttackCommand;
    class AttackMoveCommand;
    class GatherCommand;
    class MoveCommand;
    class PatrolCommand;
}

namespace rts::core::model {
    class Unit;
    struct UnitOrder;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class EconomySystem;
    class MovementSystem;

    // Player orders for the selected units (move, smart right-click, attack-move,
    // patrol, gather, stop, hold) and Shift-queued order chains. Callers hold the
    // world write lock, have already rejected input (replay / match over) and pass
    // only what the local player owns as `selected`.
    class UnitOrderSystem {
    public:
        UnitOrderSystem(MovementSystem& movement, EconomySystem& economy)
            : m_movement(movement), m_economy(economy) {}

        void move(world::GameWorld& world, const SelectionSystem::SelectedList& selected,
                  const command::MoveCommand& cmd);
        // Smart right-click: resource -> gather, enemy -> attack, friendly or
        // empty ground -> move. Shift appends to the order queue instead.
        // For a selected building this and move() set the rally point, wherever the click lands.
        void attack(world::GameWorld& world, const SelectionSystem::SelectedList& selected,
                    const command::AttackCommand& cmd);
        void attackMove(world::GameWorld& world, const SelectionSystem::SelectedList& selected,
                        const command::AttackMoveCommand& cmd);
        void patrol(world::GameWorld& world, const SelectionSystem::SelectedList& selected,
                    const command::PatrolCommand& cmd);
        void gather(world::GameWorld& world, const SelectionSystem::SelectedList& selected,
                    const command::GatherCommand& cmd);
        // Also calls off the conversion of a unit that is becoming another kind.
        void stop(world::GameWorld& world, const SelectionSystem::SelectedList& selected);
        void hold(const SelectionSystem::SelectedList& selected);

        // Starts the next queued order for every idle unit that has one (tick pass).
        void handleQueuedOrders(world::GameWorld& world);

    private:
        // Sends what the selected buildings train from now on to `point`, workers to gather
        // the resource there. True when that is all to do, because no unit is selected.
        bool rallySelectedBuildings(world::GameWorld& world,
                                    const SelectionSystem::SelectedList& selected,
                                    const model::Vector2D& point);
        void clearSelectedUnitOrderQueues(const SelectionSystem::SelectedList& selected);
        void queueMoveOrderForSelected(world::GameWorld& world,
                                       const SelectionSystem::SelectedList& selected,
                                       const model::Vector2D& target);
        // Appends one order to every selected unit's queue (gatherersOnly skips
        // units that cannot gather), starting it immediately if the unit is idle.
        void enqueueOrderForSelected(world::GameWorld& world,
                                     const SelectionSystem::SelectedList& selected,
                                     const model::UnitOrder& order, bool gatherersOnly);
        void issueNextQueuedOrder(world::GameWorld& world, model::Unit& unit);

        MovementSystem& m_movement;
        EconomySystem& m_economy;
    };
}
