#pragma once

#include <cmath>
#include <cstddef>
#include <variant>

#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"

namespace rts::core::render {
    // Makes the texts and boxes from command `first` on this much larger, away from the upper left corner: from units
    // of the design (core/ui/HudMetrics.hpp) to pixels. Edges and text stay on whole pixels.
    inline void scaleCommands(RenderQueue& queue, const std::size_t first, const float scale) {
        if (scale == 1.0f) return;
        const auto at = [scale](const float value) { return std::round(value * scale); };
        queue.changeFrom(first, [&](RenderCommand& command) {
            if (auto* text = std::get_if<DrawText>(&command.data)) {
                text->pos = { at(text->pos.x), at(text->pos.y) };
                text->size = static_cast<int>(at(static_cast<float>(text->size)));
            } else if (auto* box = std::get_if<DrawRect>(&command.data)) {
                box->rect = { { at(box->rect.left()), at(box->rect.top()) }, { at(box->rect.right()), at(box->rect.bottom()) } };
            }
        });
    }
}
