#pragma once

#include <memory>

namespace rts::core::model {
    class IGameElement;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class CollisionSystem;
    class MovementSystem;

    // Automatic target acquisition for units that are not under a direct attack
    // order: post-kill retargeting, attack-move, patrol, hold position and idle
    // auto-acquire. Direct attack orders themselves live in UnitOrderSystem;
    // damage is applied by the units/projectiles.
    class CombatSystem {
    public:
        // Runs the engagement passes in their fixed order (heal, retarget, attack-move,
        // patrol, hold, idle). The order matters for determinism and for which
        // pass claims a unit first. enemyAiPassive stops idle enemy units from
        // engaging on their own (MatchConfig debug switch).
        void update(world::GameWorld& world, MovementSystem& movement,
                    const CollisionSystem& collision, bool enemyAiPassive) const;

    private:
        // Healers look for a wounded friend before they look for an enemy.
        static void handleHealers(world::GameWorld& world);
        static void handleAttackRetargets(world::GameWorld& world, const CollisionSystem& collision);
        static void handleAttackMoveOrders(world::GameWorld& world, MovementSystem& movement,
                                           const CollisionSystem& collision);
        static void handlePatrolOrders(world::GameWorld& world, MovementSystem& movement,
                                       const CollisionSystem& collision);
        static void handleHoldPositionOrders(world::GameWorld& world);
        static void handleIdleAutoAcquire(world::GameWorld& world, const CollisionSystem& collision,
                                          bool enemyAiPassive);

        // Closest attackable enemy the unit notices (Unit::getAcquisitionRange), or else the one
        // that just shot it from farther away.
        static std::shared_ptr<model::IGameElement> findClosestAcquireTarget(
            const world::GameWorld& world, const model::Unit& unit, const CollisionSystem& collision);
        // The wounded friend in reach with the smallest share of its HP left. With `mayWalk` the
        // closest one the unit notices when nobody in reach needs it.
        static std::shared_ptr<model::IGameElement> findHealTarget(
            const world::GameWorld& world, const model::Unit& healer, bool mayWalk);
        // Closest attackable enemy already inside weapon range (+ target body radius).
        static std::shared_ptr<model::IGameElement> findClosestHoldTarget(
            const world::GameWorld& world, const model::Unit& unit);
    };
}
