#pragma once

#include <optional>

#include "core/model/Vector2D.hpp"
#include "core/path/GridTypes.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Paths keep two cells clear around buildings and resources. A worker that did its job there,
    // or anybody next to a new building, stands in the middle of those and no path begins there.
    bool needsWayOut(const world::GameWorld& world, const model::Vector2D& from);

    // The free cell such a unit walks straight to first: of those around it the one closest to
    // `towards`. nullopt for a unit that needs none, and for one that is walled in.
    std::optional<path::GridPos> findWayOut(const world::GameWorld& world, const model::Vector2D& from,
                                            const model::Vector2D& towards);
}
