#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/data/BuildingRepairData.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::data {
    // One people of data/races.json. What it trains is up to its buildings (`produces`), so the
    // buildings are all it lists.
    struct RaceStaticData {
        ::rts::core::type::TypeId typeId {};
        std::string displayName {};
        // What its workers can put up, in the order of the build menu. Never empty.
        std::vector<::rts::core::type::TypeId> buildings {};
        // The one way its finished buildings get HP back.
        BuildingRepairData buildingRepair {};
        // Maps name the units and buildings of the first race. For a player of this race these
        // take their places: TypeId::index() of the one on the map -> the race's own.
        std::unordered_map<std::uint32_t, ::rts::core::type::TypeId> standIns {};

        // What stands on the map for a player of this race. Anything else stays what it is.
        ::rts::core::type::TypeId standInFor(const ::rts::core::type::TypeId onMap) const {
            const auto it = standIns.find(onMap.index());
            return it == standIns.end() ? onMap : it->second;
        }
    };
}
