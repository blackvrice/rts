#pragma once

#include <optional>
#include <vector>

#include "core/sim/Fixed.hpp"

namespace rts::core::model {
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class CollisionSystem;

    // Friends make room for each other instead of pushing until one of them gives up:
    //   - an idle one steps out of the lane of a walking one and goes back afterwards;
    //   - two that walk toward each other both keep to their right.
    // Units on hold, fighting or at work, and enemies, stand their ground.

    // `other` does not hold up `walker`: it is making room for it, or does so right now.
    bool letsPass(const world::GameWorld& world, const model::Unit& walker, const model::Unit& other);

    // One tick of making room. Create it once per tick, before any unit has moved.
    class GiveWay {
    public:
        GiveWay(const world::GameWorld& world, const CollisionSystem& collision);

        // Moves an idle unit out of the way, or back to its post. True when it had to
        // squeeze in between its neighbours, who then move over in turn.
        bool stepAside(model::Unit& standing, float dt) const;

        // Moves a walking unit past the friends that come toward it.
        void keepRight(model::Unit& walker) const;

    private:
        // Where `standing` is out of the way of the nearest friend about to walk into it.
        std::optional<sim::FixedVec2> roomBesideLane(const model::Unit& standing, bool& inTheWay) const;
        bool isOpen(const model::Unit& unit, const sim::FixedVec2& spot) const;

        const world::GameWorld& m_world;
        const CollisionSystem& m_collision;
        std::vector<const model::Unit*> m_units;
    };
}
