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

    // `refusal` is the answer an order would get now. Both need a read lock.
    render::HudTooltip trainTooltip(const world::GameWorld& world, const model::Building& building,
                                    ::rts::UnitType type, const world::OrderRefusal& refusal);
    render::HudTooltip buildTooltip(const world::GameWorld& world, int teamId, model::BuildingType type,
                                    const world::OrderRefusal& refusal);
}
