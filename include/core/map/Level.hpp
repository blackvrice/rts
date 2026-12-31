#pragma once

#include <cstdint>

namespace rts::core::map {
    // How high a cell of a map lies. Where high meets low without a ramp between them, MapLoader puts a
    // cliff that nobody walks over. From low ground nobody but a flyer sees what is on high ground; from a
    // ramp one does. A ramp itself is seen from everywhere, and nothing can be built on it.
    enum class Level : std::uint8_t { Low = 0, High = 1, Ramp = 2 };
}
