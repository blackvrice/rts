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
        for (const auto upgrade : req.requiredUpgrades) {
            if (!state.hasUpgrade(upgrade)) {
                return { false, LockReason::MissingUpgrade, {} };
            }
        }
        return TechResult::allow();
    }

    TechResult TechTreeValidator::canBuild(
        const TechState& state, const ::rts::core::type::TypeId building) {
        const auto* data = ::rts::core::data::DataRegistry::global().building(building);
        if (!data) return { false, LockReason::UnknownBuilding, {} };
        // BuildingStaticData stores building prereqs and upgrade prereqs separately;
        // fold them into a Requirement for the shared check.
        ::rts::core::data::Requirement req;
        req.requiredBuildings = data->requirements;
        req.requiredUpgrades = data->requiredUpgrades;
        return checkRequirement(state, req);
    }

    TechResult TechTreeValidator::canProduce(
        const TechState& state, const ::rts::core::type::TypeId unit) {
        const auto* data = ::rts::core::data::DataRegistry::global().unit(unit);
        if (!data) return { false, LockReason::CannotProduceHere, {} };
        return checkRequirement(state, data->requirement);
    }

    TechResult TechTreeValidator::canResearch(
        const TechState& state, const ::rts::core::data::UpgradeType type) {
        // No upgrades are defined yet; researching anything but a real upgrade fails.
        // When upgrade content is added, look up its Requirement here and delegate to
        // checkRequirement (and reject if already researched).
        (void)state;
        (void)type;
        return { false, LockReason::UnknownUpgrade, {} };
    }
}
