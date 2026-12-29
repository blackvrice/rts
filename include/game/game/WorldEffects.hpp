#pragma once

namespace rts::core::render { class RenderQueue; }
namespace rts::core::world {
    struct ActiveEffect;
    struct Remains;
}

namespace rts::core::manager {
    // The picture is "world.remains" in data/animations.json; without one a few bones are drawn.
    void emitRemains(core::render::RenderQueue& queue, const core::world::Remains& one);
    // One frame of a flash, a blast, a mark on the ground or the ring of an ability.
    void emitRuntimeEffect(core::render::RenderQueue& queue, const core::world::ActiveEffect& effect);
}
