#pragma once

#include <string>

#include "core/render/RenderCommand.hpp"
#include "core/type/TypeId.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::data {
    struct AbilityData;
    struct BuildingStaticData;
    struct ResearchStep;
}

namespace rts::core::model {
    class Building;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

// The words of the window over the command card for a button that costs something. Those of the
// plain commands are only texts in data/strings ("command.<name>" and "command.<name>.about").
namespace rts::core::manager {
    // What the player reads for a type. One without a name in data/strings goes by its own data.
    std::string unitName(type::TypeId id);
    std::string buildingName(type::TypeId id);
    // One line on what it is for. Empty for a type without one.
    std::string unitAbout(type::TypeId id);
    std::string buildingAbout(type::TypeId id);

    // The fighting units of the unit's enemies that it beats and that beat it, by name. From the damage
    // table, so that it stays true when the numbers in units.json change. Needs a read lock.
    struct Matchups {
        std::string strongAgainst;
        std::string weakAgainst;
    };
    Matchups unitMatchups(const world::GameWorld& world, const model::Unit& unit);

    // `refusal` is the answer an order would get now. All need a read lock.
    render::HudTooltip trainTooltip(const world::GameWorld& world, const model::Building& building,
                                    type::TypeId id, const world::OrderRefusal& refusal);
    render::HudTooltip buildTooltip(const world::GameWorld& world, int teamId, type::TypeId id,
                                    const world::OrderRefusal& refusal);
    // For two selected units that become this kind together.
    // How a finished building of this kind gets HP back, in one line.
    std::string repairWay(const data::BuildingStaticData& building);
    // The button of a building that does it at once: what it costs and what it would give now.
    render::HudTooltip mendTooltip(const world::GameWorld& world, const model::Building& building,
                                   const world::OrderRefusal& refusal);
    render::HudTooltip laborerTooltip(const world::GameWorld& world, const model::Unit& caller,
                                      const world::OrderRefusal& refusal);
    render::HudTooltip fuseTooltip(const world::GameWorld& world, int teamId, type::TypeId id,
                                   const world::OrderRefusal& refusal);
    // `mp` is what the caster with the most of it has.
    render::HudTooltip abilityTooltip(const data::AbilityData& ability, int mp, bool runsItself,
                                      const world::OrderRefusal& refusal);
    std::string abilityName(type::TypeId id);

    // With its number when its line has several steps.
    std::string researchName(const data::ResearchStep& step);
    // `step` is the one that an order would begin, or the last one when all are done.
    render::HudTooltip researchTooltip(const world::GameWorld& world, int teamId, const data::ResearchStep& step,
                                       const world::OrderRefusal& refusal);
}
