#pragma once

#include "core/model/Vector2D.hpp"
#include "core/render/RenderQueue.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Who won, how long it took, and what every player gathered, trained and lost. Draws nothing
    // while the match runs and while the last building falls. Caller holds at least a world read lock.
    // `hudScale` is that of the HUD (core/ui/HudMetrics.hpp).
    void renderResultScreen(render::RenderQueue& out, const world::GameWorld& world, const model::Vector2D& screen,
                            float hudScale);
}
