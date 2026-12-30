#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "core/data/AbilityData.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::world {
    // What a player has researched. What is under way is in the queues of the buildings. It stays when
    // they fall.
    struct Research {
        std::vector<type::TypeId> done;  // steps, by name: the order they came in changes nothing
        // The abilities as the player has them now, only those that differ from the data. ResearchSystem
        // makes them anew from `done`. To look up only.
        std::map<std::uint32_t, std::shared_ptr<const data::AbilityData>> abilities;

        bool has(const type::TypeId step) const { return std::ranges::contains(done, step); }
        void add(const type::TypeId step) {
            const auto at = std::ranges::lower_bound(done, step.str(), {}, &type::TypeId::str);
            if (at == done.end() || *at != step) done.insert(at, step);
        }
    };
}
