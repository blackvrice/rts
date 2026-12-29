#pragma once

#include <optional>

#include "core/model/Vector2D.hpp"
#include "core/type/TypeId.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::data {
    struct AbilityData;
}

namespace rts::core::model {
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // The abilities that cost MP (ADR-0030): who may cast what on whom, the wind-up, what happens then,
    // the zones that stay on the ground, and the units that cast by themselves. What an ability does is
    // data (AbilityData); what a unit has of it is Unit::cast() and Unit::effects().
    class AbilitySystem {
    public:
        // One tick, before anybody moves or strikes. The units of an AI cast only when `aiCasts`.
        static void update(world::GameWorld& world, const CollisionSystem& collision, bool aiCasts);

        // Orders the ability at the place, or on the unit that stands there. Only one of `own` casts it:
        // the nearest one that can, then the one with the most MP, then the lowest id.
        static void order(world::GameWorld& world, const SelectionSystem::SelectedList& own, type::TypeId ability,
                          const model::Vector2D& at);
        // Leaves the ability to those units, or takes it back.
        static void leaveToUnits(const SelectionSystem::SelectedList& own, type::TypeId ability, bool on);

        // Why the unit cannot cast now, whatever the target.
        static world::OrderRefusal casterRefusal(const model::Unit& caster);
        // The same for the units that have it: none if one of them can.
        static world::OrderRefusal castersRefusal(const SelectionSystem::SelectedList& own, type::TypeId ability);
        // The answer that an order of this unit for the place would get.
        static world::OrderRefusal refusalAt(const world::GameWorld& world, const model::Unit& caster,
                                             const model::Vector2D& at);
        // Whether it does anything for or to that unit when `caster` is the one who casts it.
        static bool affects(const world::GameWorld& world, const data::AbilityData& ability, int casterTeam,
                            const model::Unit& caster, const model::Unit& other);
    };
}
