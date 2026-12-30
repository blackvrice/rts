#pragma once

#include "core/sim/Fixed.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::data {
    // The one way in which the finished buildings of a race get HP back (ADR-0033). A building has
    // exactly one of them, so nothing else in the game may give HP to a building.
    enum class BuildingRepairKind : unsigned char {
        Workers,  // the workers of the race, for gold, when they are told to
        Regrow,   // by itself, all the time
        Calm,     // by itself, once nothing has hurt it for a while
        Remains,  // a button that uses up remains the player keeps
        Mana      // a button that uses up mana of the player
    };

    struct BuildingRepairData {
        BuildingRepairKind kind { BuildingRepairKind::Workers };
        // Workers. The race's own kind of worker is `repairer`; invalid for a building of no race,
        // where any builder that belongs to no race will do.
        int hpPerSecond { 5 };
        int hpPerGold { 5 };
        int maxHelpers { 2 };  // at the same building
        ::rts::core::type::TypeId repairer {};
        // Regrow and Calm: percent of the highest HP, each second.
        sim::Fixed percentPerSecond {};
        float calmSeconds { 0.0f };
        // Remains and Mana: percent of the highest HP, at once.
        int cost { 0 };
        sim::Fixed percent {};
        float reuseSeconds { 0.0f };  // for each building on its own; the first use is free of it

        constexpr bool isByWorkers() const noexcept { return kind == BuildingRepairKind::Workers; }
        constexpr bool isByItself() const noexcept {
            return kind == BuildingRepairKind::Regrow || kind == BuildingRepairKind::Calm;
        }
        constexpr bool isByButton() const noexcept {
            return kind == BuildingRepairKind::Remains || kind == BuildingRepairKind::Mana;
        }
    };
}
