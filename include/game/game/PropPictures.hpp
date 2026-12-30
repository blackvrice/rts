#pragma once

#include <unordered_set>

#include "core/model/Rect.hpp"

namespace rts::core::render { class RenderQueue; }
namespace rts::core::world { class GameWorld; }

namespace rts::core::manager {
    // The trees, stones and flowers of the map within `view`, a part of the world. A standing one
    // covers what is behind it, and lets a unit there shine through, but not one of `unseen`:
    // that would give away an enemy in the fog. Needs a read lock.
    void emitProps(core::render::RenderQueue& queue, const core::world::GameWorld& world,
                   const core::model::Rect& view, const std::unordered_set<const void*>& unseen);
}
