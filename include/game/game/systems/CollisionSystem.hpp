#pragma once

#include <optional>

#include "core/model/Vector2D.hpp"

namespace rts::core::model {
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class CollisionSystem {
    public:
        struct CollisionHit {
            model::Vector2D center {};
            float radius {};
            bool hasCenter {};
            bool isUnit {};
        };

        // Terrain blocks a unit by its center, like the tiles of its paths. A unit that
        // is already inside (placed there by the map) may walk on to get out. Never blocks a flyer.
        static bool entersBlockedTerrain(const world::GameWorld& world,
                                         const model::Unit& unit,
                                         const model::Vector2D& from,
                                         const model::Vector2D& to);

        bool canMoveUnitTo(const world::GameWorld& world,
                           const model::Unit& unit,
                           const model::Vector2D& pos) const;

        // Only the map edge stops a flyer.
        // For a step that began at `from`: a unit that is already too close to a structure may take
        // any that does not lead into one. Otherwise it could never leave.
        std::optional<CollisionHit> findMoveBlocker(const world::GameWorld& world,
                                                    const model::Unit& unit,
                                                    const model::Vector2D& pos,
                                                    std::optional<model::Vector2D> from = std::nullopt) const;

        std::optional<model::Vector2D> localAvoidancePush(const world::GameWorld& world,
                                                          const model::Unit& unit,
                                                          const model::Vector2D& pos) const;

        // False where only a structure, the map edge or blocked terrain keeps the unit
        // out; other units are ignored. `from` as above.
        bool canApplyUnitSeparationTo(const world::GameWorld& world,
                                      const model::Unit& unit,
                                      const model::Vector2D& pos,
                                      std::optional<model::Vector2D> from = std::nullopt) const;

        // Outward push to evict a unit overlapping a static structure's footprint
        // rectangle (units spawned/pushed inside a building escape over a few ticks).
        std::optional<model::Vector2D> structureEscapePush(const world::GameWorld& world,
                                                           const model::Unit& unit,
                                                           const model::Vector2D& pos) const;

        float movingUnitRadius() const noexcept;
    };
}
