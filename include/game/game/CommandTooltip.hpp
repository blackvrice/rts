#pragma once

#include <string>

#include "core/model/UnitType.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::model {
    class Building;
}

namespace rts::core::world {
    class GameWorld;
}

// The words of the window over the command card for a button that costs something. Those of the
// plain commands are only texts in data/strings ("command.<name>" and "command.<name>.about").
namespace rts::core::manager {
    // What the player reads for a type. One without a name in data/strings goes by its own data.
    std::string unitName(::rts::UnitType type);
    std::string buildingName(model::BuildingType type);
    // One line on what it is for. Empty for a type without one.
    std::string unitAbout(::rts::UnitType type);
    std::string buildingAbout(model::BuildingType type);

    // The fighting units that `type` beats and that beat it, by name. From the damage table, so that
    // it stays true when the numbers in units.json change.
    struct Matchups {
        std::string strongAgainst;
        std::string weakAgainst;
    };
    Matchups unitMatchups(::rts::UnitType type);

    // `refusal` is the answer an order would get now. Both need a read lock.
    render::HudTooltip trainTooltip(const world::GameWorld& world, const model::Building& building,
                                    ::rts::UnitType type, const world::OrderRefusal& refusal);
    render::HudTooltip buildTooltip(const world::GameWorld& world, int teamId, model::BuildingType type,
                                    const world::OrderRefusal& refusal);
}
