#pragma once

#include <string>

#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::manager {
    // The words the player reads for a refused order, from data/strings.
    std::string refusalText(const world::OrderRefusal& refusal);
    // The same for how a save or a load went.
    std::string saveText(world::SaveNotice notice);
}
