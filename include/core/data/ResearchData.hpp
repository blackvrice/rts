#pragma once

#include <optional>
#include <vector>

#include "core/data/AbilityData.hpp"
#include "core/data/CombatTypes.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/type/TypeId.hpp"

// Research (docs/19 chapter 4.7, ADR-0031) is only data: lines of steps that a building works on one after the
// other. The queue of the building, saves and the player's progress name a step by its id.
namespace rts::core::data {
    // What one step adds to an ability. Below 0 it takes something away.
    struct AbilityChange {
        int mpCost { 0 };
        float reach { 0.0f };
        float radius { 0.0f };
        float seconds { 0.0f };
        float windupSeconds { 0.0f };
        float shield { 0.0f };
        float idleSeconds { 0.0f };
    };

    // Shares are whole percent of the usual value and add up within their line.
    struct ResearchLine {
        type::TypeId typeId {};
        std::vector<type::TypeId> steps {};  // from the first to the last

        AttackLine attackLine { AttackLine::None };
        int damagePercent { 0 };             // more, for the blows of those of the attack line
        std::optional<MovementDomain> defends {};
        int takenPercent { 0 };              // less, of the blows against those who move there
        std::vector<type::TypeId> units {};
        int speedPercent { 0 };              // faster, for those units
        int mp { 0 };                        // more room for MP, for everybody who has any
        type::TypeId ability {};
        AbilityChange change {};

        // The player has to be able to train one of these first; empty for what everybody can research.
        std::vector<type::TypeId> neededUnits {};
    };

    struct ResearchStep {
        type::TypeId typeId {};
        type::TypeId line {};
        int level { 0 };  // from 1
        model::Cost cost {};
        float seconds { 0.0f };
    };
}
