#include "game/game/CommandTooltip.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "core/data/CombatTypes.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/GameplayQueries.hpp"

namespace rts::core::manager {
    namespace {
        using render::HudTooltip;

        // A type without a name in data/strings goes by the one in its own data.
        std::string nameOf(const std::string& key, const std::string& fallback) {
            const auto name = data::DataRegistry::global().text(key);
            return name == key ? fallback : name;
        }

        std::string filledText(const char* key, const std::string_view placeholder, const std::string& value) {
            std::string text = data::DataRegistry::global().text(key);
            data::fillIn(text, placeholder, value);
            return text;
        }

        std::vector<HudTooltip::Item> costItems(const model::Cost& cost, const float seconds,
                                                const model::PlayerResourceState& have) {
            std::vector<HudTooltip::Item> items;
            if (cost.gold > 0) {
                items.push_back({ std::to_string(cost.gold), have.gold < cost.gold, "resource.gold.6" });
            }
            if (cost.wood > 0) {
                items.push_back({ std::to_string(cost.wood), have.wood < cost.wood, "resource.wood" });
            }
            if (cost.food > 0) {
                items.push_back({ std::to_string(cost.food), !have.hasSupplyFor(cost), "resource.meat" });
            }
            items.push_back({ filledText("tooltip.time", "{seconds}", std::to_string(std::lround(seconds))) });
            return items;
        }

        // The buildings it takes, and then what else is in the way.
        std::vector<HudTooltip::Item> conditions(
            const world::GameWorld& world, const int teamId, const std::vector<model::BuildingType>& buildings,
            const world::OrderRefusal& refusal) {
            std::vector<HudTooltip::Item> lines;
            if (!buildings.empty()) {
                const auto tech = queries::buildTechState(world, teamId);
                for (const auto building : buildings) {
                    lines.push_back({ filledText("tooltip.needs", "{building}", buildingName(building)),
                                      !tech.hasBuilding(building) });
                }
            }
            // A missing building is one of the lines above already.
            if (refusal.refused() && refusal.reason != world::RefusalReason::MissingBuilding) {
                lines.push_back({ refusalText(refusal), true });
            }
            return lines;
        }
    }

    std::string unitName(const ::rts::UnitType type) {
        const auto& data = data::DataRegistry::global().unit(type);
        return nameOf("unit." + std::string(data.typeId.str()), data.displayName);
    }

    std::string buildingName(const model::BuildingType type) {
        const auto& data = data::DataRegistry::global().building(type);
        return nameOf("building." + std::string(data.typeId.str()), data.displayName);
    }

    std::string unitAbout(const ::rts::UnitType type) {
        const auto& data = data::DataRegistry::global().unit(type);
        return nameOf("unit." + std::string(data.typeId.str()) + ".about", "");
    }

    std::string buildingAbout(const model::BuildingType type) {
        const auto& data = data::DataRegistry::global().building(type);
        return nameOf("building." + std::string(data.typeId.str()) + ".about", "");
    }

    Matchups unitMatchups(const ::rts::UnitType type) {
        const auto& registry = data::DataRegistry::global();
        const auto& own = registry.unit(type);
        Matchups result;
        // Those who do not fight lose to all who do, whatever the table says.
        if (!own.countsAsArmy) {
            return result;
        }
        for (const auto id : registry.unitTypeIds()) {
            const auto other = registry.unitEnumFor(id);
            const auto* data = registry.unit(id);
            if (!other || !data->countsAsArmy) {
                continue;
            }
            // Each blow against the blow that comes back. Equal for a unit and its own kind.
            const float dealt = data::damageMultiplier(own.weaponType, data->armorType);
            const float taken = data::damageMultiplier(data->weaponType, own.armorType);
            if (dealt != taken) {
                auto& names = dealt > taken ? result.strongAgainst : result.weakAgainst;
                names += (names.empty() ? "" : ", ") + unitName(*other);
            }
        }
        return result;
    }

    render::HudTooltip trainTooltip(const world::GameWorld& world, const model::Building& building,
                                    const ::rts::UnitType type, const world::OrderRefusal& refusal) {
        const auto& data = data::DataRegistry::global().unit(type);
        const int team = building.getTeamId();
        return {
            .title = unitName(type),
            .costs = costItems(data.cost(), data.buildTimeSeconds, world.playerResources(team)),
            .lines = conditions(world, team, data.requirement.requiredBuildings, refusal)
        };
    }

    render::HudTooltip buildTooltip(const world::GameWorld& world, const int teamId,
                                    const model::BuildingType type, const world::OrderRefusal& refusal) {
        const auto& data = data::DataRegistry::global().building(type);
        return {
            .title = buildingName(type),
            .costs = costItems(data.cost(), data.buildTimeSeconds, world.playerResources(teamId)),
            .lines = conditions(world, teamId, data.requirements, refusal)
        };
    }
}
