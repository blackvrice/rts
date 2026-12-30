#pragma once

#include <vector>

#include "core/type/TypeId.hpp"

namespace rts::core::data {
    // Buildings of which one is enough: "A or B". A plain requirement has a single entry.
    using AnyBuilding = std::vector<::rts::core::type::TypeId>;

    // A gate that must be satisfied before a unit/building is available: one building of every group
    // must be completed. Research opens nothing (docs/19 chapter 4.6).
    struct Requirement {
        std::vector<AnyBuilding> requiredBuildings {};

        bool empty() const noexcept {
            return requiredBuildings.empty();
        }
    };
}
