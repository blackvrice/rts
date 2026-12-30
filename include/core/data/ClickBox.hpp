#pragma once

namespace rts::core::data {
    // Where a click means a building or a resource, around its position. The simulation answers clicks, so this is
    // a rule of the data and never read from the artwork. A test keeps it as large as the picture.
    struct ClickBox {
        float halfWidth { 62.0f };
        float above { 84.0f };
        float below { 40.0f };

        // No box may reach farther, or the search around a click would miss it.
        static constexpr float kMost = 240.0f;
        bool valid() const noexcept {
            return halfWidth > 0.0f && above > 0.0f && below >= 0.0f &&
                   halfWidth <= kMost && above <= kMost && below <= kMost;
        }
    };
}
