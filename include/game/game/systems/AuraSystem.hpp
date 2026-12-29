#pragma once

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Gives every unit the bonus of the auras it stands in (UnitStaticData::aura). Worked out
    // afresh at the start of each tick from where the units stand, so nothing of it has to be
    // saved or hashed.
    class AuraSystem {
    public:
        // Before the units act: they strike during MovementSystem::update.
        void update(const world::GameWorld& world) const;
    };
}
