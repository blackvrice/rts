#include "game/game/systems/BuildingMendSystem.hpp"

#include <algorithm>
#include <memory>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"

namespace rts::core::manager {
    namespace {
        using Reason = world::RefusalReason;

        const data::BuildingRepairData& ruleOf(const model::Building& building) {
            return data::DataRegistry::global().buildingOrDefault(building.typeId()).repair;
        }

        // Everything here counts in Fixed (docs/03 chapter 4.6); only the HP itself is still kept as a float.
        sim::Fixed hpOf(const model::Building& building) { return sim::Fixed::fromFloat(building.getHp()); }
        sim::Fixed maxHpOf(const model::Building& building) { return sim::Fixed::fromFloat(building.getMaxHp()); }

        void give(model::Building& building, const sim::Fixed hp) {
            const auto now = hpOf(building) + hp;
            building.setHp(now >= maxHpOf(building) ? building.getMaxHp() : now.toFloat());
        }

        bool isStanding(const model::Building& building) {
            return building.isComplete() && building.getAction() != model::ActionType::Dead;
        }

        // Without any gold there is no going on. What is missing is counted for the whole repair,
        // because that is what the player wants done.
        world::OrderRefusal shortage(const world::GameWorld& world, const model::Building& building, const Reason reason) {
            const int gold = world.playerResources(building.getTeamId()).gold;
            if (building.mend().paidHp > 0 || gold > 0) return {};
            const int missing = (maxHpOf(building) - hpOf(building) + sim::Fixed::fromRaw(sim::Fixed::kOne - 1)).toInt();
            const int perGold = ruleOf(building).hpPerGold;
            return { .reason = reason, .missingGold = std::max(1, (missing + perGold - 1) / perGold) };
        }

        // One tick of work of one worker. False when there is no gold for it.
        bool work(world::GameWorld& world, model::Building& building) {
            const auto& rule = ruleOf(building);
            auto& mend = building.mend();
            mend.work += rule.hpPerSecond;
            while (mend.work >= sim::kLogicTickHz && building.getHp() < building.getMaxHp()) {
                if (mend.paidHp == 0) {
                    auto resources = world.playerResources(building.getTeamId());
                    if (resources.gold < 1) return false;
                    resources.pay({ .gold = 1 });
                    world.setPlayerResources(building.getTeamId(), resources);
                    mend.paidHp = rule.hpPerGold;
                }
                // What is left of a coin is kept in mind, whoever stops and whenever they go on.
                --mend.paidHp;
                mend.work -= sim::kLogicTickHz;
                give(building, sim::Fixed::fromInt(1));
            }
            return true;
        }

        void repairByWorkers(world::GameWorld& world) {
            std::vector<std::shared_ptr<model::Unit>> workers;
            for (const auto& element : world.getElements()) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (unit && unit->getAction() == model::ActionType::Build) workers.push_back(std::move(unit));
            }
            // In the order of their ids, which is the same after loading a game.
            std::ranges::sort(workers, {}, [](const auto& unit) { return unit->entityId().index; });
            for (const auto& worker : workers) {
                const auto building = std::dynamic_pointer_cast<model::Building>(world.resolve(worker->buildTargetId()));
                if (!building || !building->isComplete()) continue;
                const auto ahead = std::ranges::count_if(workers, [&](const auto& other) {
                    return other->entityId().index < worker->entityId().index &&
                           other->getAction() == model::ActionType::Build && other->buildTargetId() == building->entityId();
                });
                // Those who built it may find it hurt again the moment it is done.
                if (!building->needsWork() || building->getTeamId() != worker->getTeamId() ||
                    !BuildingMendSystem::isRepairer(*worker, *building) || ahead >= ruleOf(*building).maxHelpers) {
                    worker->stop();
                    continue;
                }
                if (!worker->isAtBuildTarget()) continue;
                if (!work(world, *building)) {
                    worker->stop();
                    world::emitRefusal(world, building->getTeamId(), shortage(world, *building, Reason::RepairStopped));
                } else if (!building->needsWork()) {
                    worker->stop();
                }
            }
        }

        void mendByThemselves(const world::GameWorld& world) {
            for (const auto& element : world.getElements()) {
                auto* building = dynamic_cast<model::Building*>(element.get());
                if (!building || !isStanding(*building)) continue;
                auto& mend = building->mend();
                if (mend.restTicks > 0) --mend.restTicks;
                const auto& rule = ruleOf(*building);
                if (building->getHp() >= building->getMaxHp()) {
                    // The next damage begins anew.
                    mend.beat = mend.calmTicks = mend.work = 0;
                    continue;
                }
                if (!rule.isByItself()) continue;
                if (rule.kind == data::BuildingRepairKind::Calm &&
                    mend.calmTicks < sim::ticksIn(rule.calmSeconds)) {
                    ++mend.calmTicks;
                    mend.beat = 0;
                    continue;
                }
                if (++mend.beat < sim::kLogicTickHz) continue;
                mend.beat = 0;
                give(*building, sim::percentOf(maxHpOf(*building), rule.percentPerSecond));
            }
        }
    }

    bool BuildingMendSystem::isRepairer(const model::Unit& worker, const model::Building& building) {
        const auto& rule = ruleOf(building);
        if (!rule.isByWorkers() || !worker.canBuild()) return false;
        return rule.repairer.valid() ? worker.typeId() == rule.repairer
                                     : !data::DataRegistry::global().isWorkerOfRace(worker.typeId());
    }

    bool BuildingMendSystem::repairsBuildings(const type::TypeId worker) {
        const auto& registry = data::DataRegistry::global();
        return !registry.isWorkerOfRace(worker) || std::ranges::any_of(registry.races(), [&](const auto& race) {
            return race.buildingRepair.isByWorkers() && race.buildingRepair.repairer == worker;
        });
    }

    world::OrderRefusal BuildingMendSystem::repairRefusal(
        const world::GameWorld& world, const model::Unit& worker, const model::Building& building) {
        if (!isStanding(building) || !building.needsWork() || building.getTeamId() != worker.getTeamId() ||
            !isRepairer(worker, building)) {
            return { .reason = Reason::NothingToRepair };
        }
        const auto others = std::ranges::count_if(world.getElements(), [&](const auto& element) {
            const auto* other = dynamic_cast<const model::Unit*>(element.get());
            return other && other != &worker && other->getAction() == model::ActionType::Build &&
                   other->buildTargetId() == building.entityId();
        });
        if (others >= ruleOf(building).maxHelpers) return { .reason = Reason::EnoughRepairers };
        return shortage(world, building, Reason::NotEnoughResources);
    }

    sim::Fixed BuildingMendSystem::mendGain(const model::Building& building) {
        return std::min(sim::percentOf(maxHpOf(building), ruleOf(building).percent), maxHpOf(building) - hpOf(building));
    }

    world::OrderRefusal BuildingMendSystem::mendRefusal(const world::GameWorld& world, const model::Building& building) {
        const auto& rule = ruleOf(building);
        if (!rule.isByButton() || building.getAction() == model::ActionType::Dead) return { .reason = Reason::NothingToRepair };
        if (!building.isComplete()) return { .reason = Reason::UnderConstruction };
        if (building.getHp() >= building.getMaxHp()) return { .reason = Reason::NothingToRepair };
        if (const int ticks = building.mend().restTicks; ticks > 0) {
            return { .reason = Reason::MendRests, .waitSeconds = (ticks + sim::kLogicTickHz - 1) / sim::kLogicTickHz };
        }
        const auto& has = world.playerResources(building.getTeamId());
        if (rule.kind == data::BuildingRepairKind::Remains) {
            return { .reason = has.remains < rule.cost ? Reason::NoRemains : Reason::None };
        }
        if (has.mana >= rule.cost) return {};
        return { .reason = Reason::NotEnoughResources, .missingMana = rule.cost - has.mana };
    }

    world::OrderRefusal BuildingMendSystem::mend(world::GameWorld& world, model::Building& building) {
        if (const auto refusal = mendRefusal(world, building); refusal.refused()) return refusal;
        const auto& rule = ruleOf(building);
        auto resources = world.playerResources(building.getTeamId());
        (rule.kind == data::BuildingRepairKind::Remains ? resources.remains : resources.mana) -= rule.cost;
        world.setPlayerResources(building.getTeamId(), resources);
        give(building, mendGain(building));
        building.mend().restTicks = sim::ticksIn(rule.reuseSeconds);
        const auto at = building.getPosition();
        world::emitSound(world, world::SoundCue::ConstructionComplete, at, 38.0f);
        world::emitEffect(world, world::EffectType::ConstructionDust, at, 72.0f, 0.65f);
        return {};
    }

    std::shared_ptr<model::Building> BuildingMendSystem::nextToMend(const world::GameWorld& world,
                                                                    const SelectionSystem::SelectedList& own) {
        std::shared_ptr<model::Building> best;
        std::pair<int, sim::Fixed> bestRank;
        for (const auto& weak : own) {
            auto building = std::dynamic_pointer_cast<model::Building>(weak.lock());
            if (!building || !ruleOf(*building).isByButton()) continue;
            const auto why = mendRefusal(world, *building);
            // A hurt one that has to wait says more than a whole one.
            const int problem = !why.refused() ? 0 : why.reason != Reason::NothingToRepair ? 1 : 2;
            const std::pair rank { problem, hpOf(*building) / maxHpOf(*building) };
            if (!best || rank < bestRank) {
                best = std::move(building);
                bestRank = rank;
            }
        }
        return best;
    }

    void BuildingMendSystem::order(world::GameWorld& world, const SelectionSystem::SelectedList& own) {
        const auto building = nextToMend(world, own);
        if (!building) return;
        if (const auto refusal = mend(world, *building); refusal.refused()) {
            world::emitRefusal(world, world.localPlayerId(), refusal);
        }
    }

    void BuildingMendSystem::update(world::GameWorld& world) {
        repairByWorkers(world);
        mendByThemselves(world);
    }
}
