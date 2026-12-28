#pragma once

#include <cstdint>

#include "core/model/PlayerSlot.hpp"

namespace rts::core::manager {
    // A player's colour (0xRRGGBBAA) for text and lines on a dark ground.
    constexpr std::uint32_t playerColorOnDark(const model::PlayerColor color) {
        using enum model::PlayerColor;
        switch (color) {
            case Blue: return 0x5AB4FFFFu;
            case Red: return 0xFF6B5EFFu;
            case Yellow: return 0xFFD54AFFu;
            case Purple: return 0xC78BFFFFu;
            case Black: break;
        }
        return 0xB0B0B0FFu;  // black would not show
    }
}
