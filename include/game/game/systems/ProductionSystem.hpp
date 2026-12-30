#pragma once

#include <optional>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/model/Building.hpp"
#include "core/model/Vector2D.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class EconomySystem;
    class MovementSystem;

    // Unit production: train/cancel orders on buildings and spawning finished
    // units. Buildings report finished units through a callback; spawns are
    // buffered and flushed after the per-tick element sweep, since adding
    // elements mid-iteration would invalidate the world's element vector.
    class ProductionSystem {
    public:
        // Hooks the building's "unit finished" callback into this system. Must
        // be called for every building added to the world (map, build, load).
        void registerBuildingSpawn(const world::GameWorld& world, model::Building& building);

        // Spawns buffered units next to their building, then sends them to the
        // rally point (attack-move when an enemy is standing on it), or workers to
        // gather there.
        void flushPendingSpawns(world::GameWorld& world, MovementSystem& movement,
                                const EconomySystem& economy);

        // Puts one more unit next to the building and sends it to the rally point, as if it had just
        // been trained there. False when there is no room.
        static bool comeOut(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy,
                            const model::Building& building, type::TypeId unit);

        // Player train order on a building. An invalid unit trains the building's
        // default unit. Checks tech, queue room and cost, then pays. A kind that is made of another
        // one calls a free unit of that kind in; at the building that trains those it joins the
        // queue as what it will become (see ConversionSystem). A line of research (DataRegistry::researchLine)
        // is ordered in the same way and stands for its next step.
        void train(world::GameWorld& world, model::Building& building, type::TypeId ordered) const;

        // Carries out such an order that nothing stops (queries::trainRefusal).
        static void start(world::GameWorld& world, model::Building& building, type::TypeId unit);

        // Removes the last queued unit or step of research, or else the last conversion, and refunds its
        // cost to the owner.
        void cancelLast(world::GameWorld& world, model::Building& building) const;

        // True when a live opposing-team element sits near the point (rally on foe).
        static bool isEnemyNear(const world::GameWorld& world, const model::Vector2D& point, int team);

        // Drops buffered spawns (match restart / load).
        void clear() { m_pendingSpawns.clear(); }

        // Save/load of units that finished training but are still waiting for a
        // free tile next to their building.
        nlohmann::json saveState() const;
        void restoreState(const nlohmann::json& state);

        // First entry of the building's data-driven produces list; invalid when it is empty.
        static type::TypeId defaultUnitFor(type::TypeId building);

        // The free tile nearest to the anchor, one behind water or a wall only when there is no
        // other. Returns nullopt when every tile in range is blocked so the caller can wait. For a
        // flyer every tile of the map is free.
        static std::optional<model::Vector2D> findFreeSpawnPosition(
            const world::GameWorld& world, const model::Vector2D& anchor, bool flying);

    private:
        struct PendingSpawn {
            type::TypeId unit;
            model::Vector2D anchor;  // where it comes out, see exitPoint
            std::optional<model::Building::Rally> rally;
            int team;
        };

        static bool comeOut(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy,
                            const PendingSpawn& spawn);

        // Just outside the wall that faces the rally point, or right before water or a wall on that
        // side. Without one, towards the middle of the map: a side fixed for everybody would favour
        // some of the starting places.
        static model::Vector2D exitPoint(const world::GameWorld& world, const model::Building& building);

        std::vector<PendingSpawn> m_pendingSpawns;
    };
}
