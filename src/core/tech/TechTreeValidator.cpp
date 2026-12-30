#include "core/tech/TechTreeValidator.hpp"

#include <algorithm>

#include "core/data/BuildingStaticData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/data/UnitStaticData.hpp"

namespace rts::core::tech {
    TechResult TechTreeValidator::checkRequirement(
        const TechState& state, const ::rts::core::data::Requirement& req) {
        for (const auto& group : req.requiredBuildings) {
            const bool met = std::ranges::any_of(group, [&state](const auto building) {
                return state.hasBuilding(building);
            });
            if (!met && !group.empty()) {
                return { false, LockReason::MissingBuilding, group.front() };
            }
        }
        return TechResult::allow();
    }

    TechResult TechTreeValidator::canBuild(
        const TechState& state, const ::rts::core::type::TypeId building) {
        const auto* data = ::rts::core::data::DataRegistry::global().building(building);
        if (!data) return { false, LockReason::UnknownBuilding, {} };
        return checkRequirement(state, { data->requirements });
    }

    TechResult TechTreeValidator::canProduce(
        const TechState& state, const ::rts::core::type::TypeId unit) {
        const auto* data = ::rts::core::data::DataRegistry::global().unit(unit);
        if (!data) return { false, LockReason::CannotProduceHere, {} };
        return checkRequirement(state, data->requirement);
    }
}
