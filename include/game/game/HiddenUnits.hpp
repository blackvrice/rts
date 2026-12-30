#pragma once

namespace rts::core::model {
    class Rect;
}

namespace rts::core::render {
    class RenderQueue;
}

namespace rts::core::manager {
    // Buildings and gold cover who stands behind them. This shows those units through the picture, pale, and marks
    // the selected ones again. It only looks at what the queue draws already, so it gives away nothing that the fog
    // hides. Call it after every picture of the world is in the queue.
    void showHiddenUnits(render::RenderQueue& queue, const model::Rect& view);
}
