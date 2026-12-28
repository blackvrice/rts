#pragma once

#include <optional>

#include "core/model/Vector2D.hpp"
#include "core/model/WorkArea.hpp"
#include "core/type/TypeId.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::model {
    class Building;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::data {
    struct BuildingStaticData;
}

namespace rts::core::manager {
    class MovementSystem;
    class ProductionSystem;

    // Building placement, construction orders and repairs. Stateless: everything it
    // needs lives in the world or is passed in.
    class ConstructionSystem {
    public:
        // Checks the whole w x h footprint (top-left origin in tiles) is walkable and free.
        static bool canPlaceBuilding(const world::GameWorld& world, int originX, int originY, int w, int h);

        // Where a building ordered at `position` goes up, and what is in the way there. One that
        // extracts a resource snaps to the node next to the position. The builder's way is
        // not looked at (canReachSite).
        struct Placement {
            model::Vector2D center {};
            world::RefusalReason problem { world::RefusalReason::None };
        };
        static Placement placementAt(const world::GameWorld& world,
                                     const data::BuildingStaticData& data,
                                     const model::Vector2D& position);

        // World position of a footprint placed at the tile origin: the footprint's
        // center, so the building's occupied cells and sprite match the validated area.
        static model::Vector2D footprintCenter(const world::GameWorld& world,
                                               int originX, int originY,
                                               const data::BuildingStaticData& data);

        // False when water or walls cut the worker off from a site at that position.
        static bool canReachSite(const world::GameWorld& world,
                                 const model::Unit& worker,
                                 const model::Vector2D& site,
                                 const data::BuildingStaticData& data);

        // Searches rings 5..14 tiles around center for a placeable footprint the worker can
        // walk to (used by the AI to site buildings near its town hall). In each ring the ones
        // nearest to `front` come first: looking from the same corner everywhere would give each
        // starting place a different base. Prefers one with no terrain between it and the center.
        static std::optional<model::Vector2D> findBuildSiteNear(
            const world::GameWorld& world,
            const model::Vector2D& center,
            const model::Vector2D& front,
            const data::BuildingStaticData& data,
            const model::Unit& worker);

        // Player build order: validates tech, placement, cost and that the worker can
        // walk there, creates the construction site centered on the clicked tile, pays,
        // and sends the worker to build it. Clears the worker's queued orders first.
        static void orderWorkerToBuild(world::GameWorld& world,
                                       ProductionSystem& production,
                                       MovementSystem& movement,
                                       model::Unit& worker,
                                       type::TypeId building,
                                       const model::Vector2D& position);

        // Sends the worker to finish a building of its player, or to repair it. Returns why
        // not when that is refused, and then leaves what the worker was doing alone.
        static world::OrderRefusal orderWorkerTo(world::GameWorld& world, MovementSystem& movement,
                                                 model::Unit& worker, model::Building& building);

        // Repairs what the workers have reached and takes the price of it from their player
        // (tick pass). Whoever cannot pay on stops, and the player is told. Runs before
        // anybody attacks in this tick: a building completed just now has full health then,
        // so its builders are done and do not begin a repair that nobody ordered.
        static void repairBuildings(world::GameWorld& world, float dt);
    };
}
