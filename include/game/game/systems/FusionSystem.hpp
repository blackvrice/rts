#pragma once

#include <memory>
#include <utility>
#include <vector>

#include "core/type/TypeId.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::model {
    class IGameElement;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Two spirits of different kinds that stand together become one (UnitStaticData::fusedFrom), and
    // that one can part again. It happens where they stand; no building is needed for it, only the
    // ones the new kind asks for. The one with the lower EntityId goes on as the new unit.
    //
    // The mana is paid at the start. All of it comes back when it is broken off: by a stop, a stun,
    // the death of one of them, or when they are pushed apart. Parting costs nothing and pays
    // nothing back.
    class FusionSystem {
    public:
        using UnitPtr = std::shared_ptr<model::Unit>;
        using UnitPair = std::pair<UnitPtr, UnitPtr>;
        using SelectedList = std::vector<std::weak_ptr<model::IGameElement>>;

        // The two of them can begin right now, apart from what it costs.
        static bool canFuse(const world::GameWorld& world, const model::Unit& a, const model::Unit& b);
        // Why nobody of these units can become `kind`; not refused when a pair can.
        static world::OrderRefusal fuseRefusal(const world::GameWorld& world, const SelectedList& units,
                                               type::TypeId kind);
        // The same for parting.
        static world::OrderRefusal splitRefusal(const world::GameWorld& world, const SelectedList& units);

        // As many pairs of these units as there are and as the mana lasts for.
        static void fuse(world::GameWorld& world, const SelectedList& units, type::TypeId kind);
        // Pays and starts for one pair that canFuse.
        static void begin(world::GameWorld& world, model::Unit& a, model::Unit& b, type::TypeId kind);
        static void split(world::GameWorld& world, const SelectedList& units);

        // Calls it off for the unit and for its partner.
        static void cancel(world::GameWorld& world, model::Unit& unit);

        // One tick for all of them. Returns those that parted: the old unit and the new one.
        static std::vector<UnitPair> update(world::GameWorld& world);
    };
}
