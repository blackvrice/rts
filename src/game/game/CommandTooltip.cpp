#include "game/game/CommandTooltip.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/data/CombatTypes.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/BuildingMendSystem.hpp"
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
            if (cost.mana > 0) {
                items.push_back({ std::to_string(cost.mana), have.mana < cost.mana, "resource.mana" });
            }
            if (cost.food > 0) {
                items.push_back({ std::to_string(cost.food), !have.hasSupplyFor(cost), "resource.meat" });
            }
            items.push_back({ filledText("tooltip.time", "{seconds}", std::to_string(std::lround(seconds))) });
            return items;
        }

        // Any one building of the group will do. Those that the player cannot build are left out.
        std::string namesOf(const data::AnyBuilding& group, const std::vector<type::TypeId>& ownBuildings) {
            const auto isOwn = [&](const type::TypeId id) { return std::ranges::contains(ownBuildings, id); };
            const bool hasOwn = std::ranges::any_of(group, isOwn);
            std::string names;
            for (const auto id : group) {
                if (hasOwn && !isOwn(id)) continue;
                if (!names.empty()) names += data::DataRegistry::global().text("tooltip.or");
                names += buildingName(id);
            }
            return names;
        }

        // The buildings it takes, and then what else is in the way.
        std::vector<HudTooltip::Item> conditions(
            const world::GameWorld& world, const int teamId, const std::vector<data::AnyBuilding>& groups,
            const world::OrderRefusal& refusal) {
            std::vector<HudTooltip::Item> lines;
            if (!groups.empty()) {
                const auto tech = queries::buildTechState(world, teamId);
                const auto& own = queries::raceOf(world, teamId).buildings;
                for (const auto& group : groups) {
                    lines.push_back({ filledText("tooltip.needs", "{building}", namesOf(group, own)),
                                      !std::ranges::any_of(group, [&](const auto id) { return tech.hasBuilding(id); }) });
                }
            }
            // A missing building is one of the lines above already.
            const bool isListed = refusal.reason == world::RefusalReason::MissingBuilding && !groups.empty();
            if (refusal.refused() && !isListed) {
                lines.push_back({ refusalText(refusal), true });
            }
            return lines;
        }

        // From the click until the unit is there. One that is finished in another building is
        // trained here first.
        float trainSeconds(const model::Building& building, const data::UnitStaticData& unit) {
            const auto& registry = data::DataRegistry::global();
            const auto& here = registry.buildingOrDefault(building.typeId());
            const float last = queries::conversionSeconds(unit.typeId);
            return std::ranges::contains(here.sendsOnTo, unit.typeId)
                ? last + registry.unitOrDefault(unit.convertsFrom).buildTimeSeconds : last;
        }

        // The kinds that the enemies of a team can have on the field.
        std::vector<type::TypeId> enemyKinds(const world::GameWorld& world, const int teamId) {
            const auto& registry = data::DataRegistry::global();
            std::set<std::string_view> names;  // two enemies can be of the same race
            for (const auto& slot : world.players()) {
                if (!world.areEnemies(teamId, slot.id)) continue;
                for (const auto id : queries::raceOf(world, slot.id).buildings) {
                    const auto& building = registry.buildingOrDefault(id);
                    for (const auto kind : building.produces) names.insert(kind.str());
                    for (const auto kind : building.attunes.kinds) names.insert(kind.str());
                }
            }
            for (const auto kind : registry.fusions()) {
                const auto* fused = registry.unit(kind);
                if (names.contains(fused->fusedFrom[0].str())) names.insert(kind.str());
            }
            std::vector<type::TypeId> kinds;
            for (const auto name : names) kinds.push_back(type::TypeId::intern(name));
            return kinds;
        }
    }

    std::string unitName(const type::TypeId id) {
        return nameOf("unit." + std::string(id.str()), data::DataRegistry::global().unitOrDefault(id).displayName);
    }

    std::string buildingName(const type::TypeId id) {
        return nameOf("building." + std::string(id.str()),
                      data::DataRegistry::global().buildingOrDefault(id).displayName);
    }

    std::string unitAbout(const type::TypeId id) {
        return nameOf("unit." + std::string(id.str()) + ".about", "");
    }

    std::string buildingAbout(const type::TypeId id) {
        return nameOf("building." + std::string(id.str()) + ".about", "");
    }

    Matchups unitMatchups(const world::GameWorld& world, const model::Unit& unit) {
        const auto& registry = data::DataRegistry::global();
        const auto& own = registry.unitOrDefault(unit.typeId());
        Matchups result;
        // Those who do not fight lose to all who do, whatever the table says.
        if (!own.countsAsArmy || own.isUnarmed()) {
            return result;
        }
        for (const auto id : enemyKinds(world, unit.getTeamId())) {
            const auto& other = registry.unitOrDefault(id);
            if (!other.countsAsArmy || other.isUnarmed()) {
                continue;
            }
            // Each blow against the blow that comes back. Equal for a unit and its own kind.
            const auto blow = [](const data::UnitStaticData& from, const data::UnitStaticData& to) {
                const bool reaches = to.domain == data::MovementDomain::Air ? from.attacksAir : from.attacksGround;
                return reaches ? data::damageMultiplier(from.weaponType, to.armorType) : 0.0f;
            };
            const float dealt = blow(own, other);
            const float taken = blow(other, own);
            if (dealt != taken) {
                auto& names = dealt > taken ? result.strongAgainst : result.weakAgainst;
                names += (names.empty() ? "" : ", ") + unitName(id);
            }
        }
        return result;
    }

    render::HudTooltip trainTooltip(const world::GameWorld& world, const model::Building& building,
                                    const type::TypeId id, const world::OrderRefusal& refusal) {
        const auto& data = data::DataRegistry::global().unitOrDefault(id);
        const int team = building.getTeamId();
        return {
            .title = unitName(id),
            .costs = costItems(queries::trainCost(building, data), trainSeconds(building, data), world.playerResources(team)),
            .lines = conditions(world, team, data.requirement.requiredBuildings, refusal)
        };
    }

    render::HudTooltip buildTooltip(const world::GameWorld& world, const int teamId,
                                    const type::TypeId id, const world::OrderRefusal& refusal) {
        const auto& data = data::DataRegistry::global().buildingOrDefault(id);
        return {
            .title = buildingName(id),
            .costs = costItems(data.cost(), data.buildTimeSeconds, world.playerResources(teamId)),
            .lines = conditions(world, teamId, data.requirements, refusal)
        };
    }

    render::HudTooltip fuseTooltip(const world::GameWorld& world, const int teamId,
                                   const type::TypeId id, const world::OrderRefusal& refusal) {
        const auto& data = data::DataRegistry::global().unitOrDefault(id);
        return {
            .title = unitName(id),
            .costs = costItems({ data.goldCost, data.manaCost, 0 }, data.buildTimeSeconds, world.playerResources(teamId)),
            .lines = conditions(world, teamId, data.requirement.requiredBuildings, refusal)
        };
    }

    std::string abilityName(const type::TypeId id) {
        return data::DataRegistry::global().text("ability." + std::string { id.str() });
    }

    render::HudTooltip abilityTooltip(const data::AbilityData& ability, const int mp, const bool runsItself,
                                      const world::OrderRefusal& refusal) {
        const auto& registry = data::DataRegistry::global();
        const auto number = [](const float value) { return std::to_string(std::lround(value)); };
        HudTooltip tooltip { .title = abilityName(ability.typeId), .hotkey = ability.hotkey };
        tooltip.costs.push_back({ filledText("ability.cost", "{mp}", std::to_string(ability.mpCost)), mp < ability.mpCost });
        tooltip.costs.push_back({ filledText("ability.reuse", "{seconds}", number(ability.reuseSeconds)) });
        if (ability.reach > 0.0f) tooltip.costs.push_back({ filledText("ability.reach", "{reach}", number(ability.reach)) });
        // What research can change is filled in, so that the text stays true.
        std::string about = registry.text("ability." + std::string { ability.typeId.str() } + ".about");
        data::fillIn(about, "{radius}", number(ability.radius));
        data::fillIn(about, "{seconds}", number(ability.seconds));
        data::fillIn(about, "{after}", number(ability.afterSeconds - ability.idleSeconds));
        data::fillIn(about, "{heal}", number(ability.heal > 0.0f ? ability.heal : ability.effect.healPerSecond));
        data::fillIn(about, "{shield}", number(ability.effect.shield));
        tooltip.lines.push_back({ std::move(about) });
        if (ability.target != data::AbilityTarget::Self) {
            tooltip.lines.push_back({ registry.text(ability.target == data::AbilityTarget::Unit
                                                        ? "ability.click_unit" : "ability.click_ground") });
        }
        if (ability.canRunItself) {
            tooltip.lines.push_back({ registry.text(runsItself ? "ability.runs_itself" : "ability.can_run_itself") });
        }
        if (refusal.refused()) tooltip.lines.push_back({ refusalText(refusal), true });
        return tooltip;
    }

    std::string repairWay(const data::BuildingStaticData& building) {
        const auto& registry = data::DataRegistry::global();
        const auto& rule = building.repair;
        const auto number = [](const float value) { return std::format("{:g}", value); };
        const char* key = "building_repair.workers";
        switch (rule.kind) {
            case data::BuildingRepairKind::Workers: break;
            case data::BuildingRepairKind::Regrow:  key = "building_repair.regrow"; break;
            case data::BuildingRepairKind::Calm:    key = "building_repair.calm"; break;
            case data::BuildingRepairKind::Remains: key = "building_repair.remains"; break;
            case data::BuildingRepairKind::Mana:    key = "building_repair.mana"; break;
        }
        std::string text = registry.text(key);
        data::fillIn(text, "{worker}", rule.repairer.valid() ? unitName(rule.repairer) : registry.text("building_repair.any_worker"));
        data::fillIn(text, "{hp}", std::to_string(rule.hpPerSecond));
        data::fillIn(text, "{perGold}", std::to_string(rule.hpPerGold));
        data::fillIn(text, "{percent}", number(std::round((rule.isByItself() ? rule.percentPerSecond : rule.percent).toFloat() * 100.0f) / 100.0f));
        data::fillIn(text, "{seconds}", number(rule.calmSeconds));
        data::fillIn(text, "{cost}", std::to_string(rule.cost));
        return text;
    }

    render::HudTooltip mendTooltip(const world::GameWorld& world, const model::Building& building,
                                   const world::OrderRefusal& refusal) {
        const auto& registry = data::DataRegistry::global();
        const auto& rule = registry.buildingOrDefault(building.typeId()).repair;
        const auto& have = world.playerResources(building.getTeamId());
        const bool remains = rule.kind == data::BuildingRepairKind::Remains;
        const std::string key = remains ? "command.mend.remains" : "command.mend.mana";
        HudTooltip tooltip { .title = registry.text(key) };
        if (remains) {
            tooltip.costs.push_back({ filledText("cost.remains", "{count}", std::to_string(rule.cost)), have.remains < rule.cost });
        } else {
            tooltip.costs.push_back({ std::to_string(rule.cost), have.mana < rule.cost, "resource.mana" });
        }
        tooltip.costs.push_back({ filledText("command.mend.reuse", "{seconds}", std::format("{:g}", rule.reuseSeconds)) });
        tooltip.lines.push_back({ registry.text(key + ".about") });
        if (const float gain = BuildingMendSystem::mendGain(building).toFloat(); gain > 0.0f) {
            tooltip.lines.push_back({ filledText("command.mend.gain", "{hp}", std::to_string(std::lround(gain))) });
        }
        if (refusal.refused()) tooltip.lines.push_back({ refusalText(refusal), true });
        return tooltip;
    }

    render::HudTooltip laborerTooltip(const world::GameWorld& world, const model::Unit& caller,
                                      const world::OrderRefusal& refusal) {
        const auto& registry = data::DataRegistry::global();
        const auto& how = registry.unitOrDefault(caller.typeId()).gathering;
        HudTooltip tooltip { .title = registry.text("command.laborer") };
        tooltip.costs.push_back({ filledText("cost.remains", "{count}", std::to_string(how.laborerRemains)),
                                  world.playerResources(caller.getTeamId()).remains < how.laborerRemains });
        tooltip.lines.push_back({ filledText("command.laborer.about", "{seconds}",
                                             std::format("{:g}", registry.unitOrDefault(how.laborer).lifeSeconds)) });
        tooltip.lines.push_back({ filledText("command.laborer.most", "{count}", std::to_string(how.mostLaborers)) });
        if (refusal.refused()) tooltip.lines.push_back({ refusalText(refusal), true });
        return tooltip;
    }

    std::string researchName(const data::ResearchStep& step) {
        const auto& registry = data::DataRegistry::global();
        const auto* line = registry.researchLine(step.line);
        auto name = registry.text("research." + std::string { step.line.str() });
        if (!line || line->steps.size() < 2) return name;
        auto text = registry.text("research.step");
        data::fillIn(text, "{name}", name);
        data::fillIn(text, "{level}", std::to_string(step.level));
        return text;
    }

    render::HudTooltip researchTooltip(const world::GameWorld& world, const int teamId, const data::ResearchStep& step,
                                       const world::OrderRefusal& refusal) {
        const auto& registry = data::DataRegistry::global();
        const auto& line = *registry.researchLine(step.line);
        HudTooltip tooltip { .title = researchName(step) };
        if (refusal.reason != world::RefusalReason::ResearchDone) {
            tooltip.costs = costItems(step.cost, step.seconds, world.playerResources(teamId));
        }
        std::string about = registry.text("research." + std::string { step.line.str() } + ".about");
        // "less" and "shorter" are in the words.
        const auto number = [](const float value) { return std::format("{:g}", std::abs(value)); };
        data::fillIn(about, "{percent}", std::to_string(std::max({ line.damagePercent, line.takenPercent, line.speedPercent })));
        data::fillIn(about, "{mp}", std::to_string(line.mp));
        data::fillIn(about, "{mpCost}", std::to_string(std::abs(line.change.mpCost)));
        data::fillIn(about, "{reach}", number(line.change.reach));
        data::fillIn(about, "{radius}", number(line.change.radius));
        data::fillIn(about, "{seconds}", number(line.change.seconds));
        data::fillIn(about, "{windupSeconds}", number(line.change.windupSeconds));
        data::fillIn(about, "{shield}", number(line.change.shield));
        data::fillIn(about, "{idleSeconds}", number(line.change.idleSeconds));
        tooltip.lines.push_back({ std::move(about) });
        if (line.steps.size() > 1) {
            auto steps = registry.text("research.steps");
            data::fillIn(steps, "{level}", std::to_string(step.level));
            data::fillIn(steps, "{steps}", std::to_string(line.steps.size()));
            tooltip.lines.push_back({ std::move(steps) });
        }
        if (refusal.refused()) tooltip.lines.push_back({ refusalText(refusal), true });
        return tooltip;
    }
}
