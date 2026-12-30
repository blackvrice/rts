#pragma once

#include "core/sim/Fixed.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::model {
    class Building;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // How finished buildings get HP back: in the one way of their race (data::BuildingRepairData,
    // ADR-0033). This is the only place that gives a building HP, so no aura, spell, zone or worker
    // of somebody else can add to it. RepairSystem is for machines only.
    class BuildingMendSystem {
    public:
        // Whether this kind of worker may repair that kind of building at all.
        static bool isRepairer(const model::Unit& worker, const model::Building& building);
        // Whether a worker of that kind repairs buildings at all. Others only finish what is being built.
        static bool repairsBuildings(type::TypeId worker);
        // Why the worker cannot begin to repair the building now; not refused when it can.
        static world::OrderRefusal repairRefusal(const world::GameWorld& world, const model::Unit& worker,
                                                 const model::Building& building);

        // The same for the button of a building: what it costs is there, it is hurt and not resting.
        static world::OrderRefusal mendRefusal(const world::GameWorld& world, const model::Building& building);
        // What the button would give it now.
        static sim::Fixed mendGain(const model::Building& building);
        // Pays and gives the HP. A refused one costs nothing and does not have to rest.
        static world::OrderRefusal mend(world::GameWorld& world, model::Building& building);
        // The one of the selected buildings that a press of the button is for: of those that can be
        // mended the one that has lost the largest part of its HP. Null when none has such a button.
        static std::shared_ptr<model::Building> nextToMend(const world::GameWorld& world,
                                                           const SelectionSystem::SelectedList& own);
        static void order(world::GameWorld& world, const SelectionSystem::SelectedList& own);

        // Runs before anybody attacks in this tick: a building completed just now has full health
        // then, so its builders are done and do not begin a repair that nobody ordered.
        static void update(world::GameWorld& world);
    };
}
