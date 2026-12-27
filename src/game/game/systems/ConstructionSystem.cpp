#include "game/game/systems/ConstructionSystem.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>

#include "core/data/BuildingStaticData.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"
#include "game/game/systems/WorkRoutePlanner.hpp"

namespace rts::core::manager {
    namespace {
        // From no health to full: this part of what the building cost, and this many times
        // as long as it took to build. Both for one worker; more of them are faster, not dearer.
        constexpr int kRepairCostPercent = 35;
        constexpr int kRepairTimeFactor = 2;

        // The price of the first `hp` points of health. What a repair costs is the difference
        // between two of these, so nothing has to be remembered from one tick to the next and
        // it adds up to the same in any number of steps.
        model::Cost repairPriceUpTo(const model::Building& building, const sim::Fixed hp) {
            const auto cost = data::buildingStaticDataFor(building.buildingType()).cost();
            const std::int64_t maxHp = std::max(1, sim::Fixed::fromFloat(building.getMaxHp()).raw());
            const auto upTo = [&](const std::int64_t whole) {
                const std::int64_t repair = (whole * kRepairCostPercent + 99) / 100;
                return static_cast<int>(repair * hp.raw() / maxHp);
            };
            return { .gold = upTo(cost.gold), .wood = upTo(cost.wood) };
        }

        model::Cost repairPrice(const model::Building& building, const sim::Fixed from, const sim::Fixed to) {
            const auto before = repairPriceUpTo(building, from);
            const auto after = repairPriceUpTo(building, to);
            return { .gold = after.gold - before.gold, .wood = after.wood - before.wood };
        }

        // Whether the owner can pay for the next step. With nothing left there is no going on,
        // even though the next piece of gold may only be due in some ticks. What is missing is
        // counted for the whole repair, because that is what the player wants done.
        world::OrderRefusal repairShortage(const world::GameWorld& world, const model::Building& building,
                                           const model::Cost& step, const world::RefusalReason reason) {
            const auto have = world.playerResources(building.getTeamId());
            const auto rest = repairPrice(building, sim::Fixed::fromFloat(building.getHp()),
                                          sim::Fixed::fromFloat(building.getMaxHp()));
            const auto isShort = [](const int owned, const int due, const int left) {
                return left > 0 && owned < std::max(due, 1);
            };
            if (!isShort(have.gold, step.gold, rest.gold) && !isShort(have.wood, step.wood, rest.wood)) {
                return {};
            }
            return { .reason = reason,
                     .missingGold = std::max(0, rest.gold - have.gold),
                     .missingWood = std::max(0, rest.wood - have.wood) };
        }
    }

    bool ConstructionSystem::canPlaceBuilding(
        const world::GameWorld& world, const int originX, const int originY, const int w, const int h) {
        for (int dy = 0; dy < h; ++dy) {
            for (int dx = 0; dx < w; ++dx) {
                const int gx = originX + dx;
                const int gy = originY + dy;
                if (world.isTileBlocked(gx, gy) || world.isCellOccupied(gx, gy)) {
                    return false;
                }
            }
        }
        return true;
    }

    model::Vector2D ConstructionSystem::footprintCenter(
        const world::GameWorld& world, const int originX, const int originY,
        const data::BuildingStaticData& data) {
        // Origin tile center minus half a tile is the footprint's top-left corner;
        // adding half the footprint size lands on its center.
        const auto& tf = world.gridTransform();
        const float halfW = data.footprintWidth * tf.tileSize * 0.5f;
        const float halfH = data.footprintHeight * tf.tileSize * 0.5f;
        const model::Vector2D originCenter = tf.gridToWorldCenter(path::GridPos{ originX, originY });
        return model::Vector2D {
            originCenter.x - tf.tileSize * 0.5f + halfW,
            originCenter.y - tf.tileSize * 0.5f + halfH
        };
    }

    bool ConstructionSystem::canReachSite(
        const world::GameWorld& world, const model::Unit& worker,
        const model::Vector2D& site, const data::BuildingStaticData& data) {
        const sim::Fixed halfTile =
            sim::Fixed::fromFloat(world.gridTransform().tileSize) / sim::Fixed::fromInt(2);
        const model::WorkArea area {
            walk::toFixed(site),
            { halfTile * sim::Fixed::fromInt(data.footprintWidth),
              halfTile * sim::Fixed::fromInt(data.footprintHeight) },
            sim::Fixed::fromFloat(model::kBuildReach)
        };
        return WorkRoutePlanner::canReach(world, worker.getPosition(), area);
    }

    std::optional<model::Vector2D> ConstructionSystem::findBuildSiteNear(
        const world::GameWorld& world, const model::Vector2D& center,
        const data::BuildingStaticData& data, const model::Unit& worker) {
        const auto& tf = world.gridTransform();
        std::optional<model::Vector2D> behindTerrain;
        const auto centerCell = tf.worldToGrid(center);
        for (int radius = 5; radius <= 14; ++radius) {
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != radius) {
                        continue;
                    }
                    const int originX = centerCell.x + dx - data.footprintWidth / 2;
                    const int originY = centerCell.y + dy - data.footprintHeight / 2;
                    if (!canPlaceBuilding(world, originX, originY, data.footprintWidth, data.footprintHeight)) {
                        continue;
                    }
                    const auto site = footprintCenter(world, originX, originY, data);
                    const bool besideCenter = !walk::anyTileOnPath(
                        walk::toFixed(center), walk::toFixed(site), sim::Fixed {},
                        sim::Fixed::fromFloat(tf.tileSize), [&world](const path::GridPos cell) {
                            return world.isTileBlocked(cell.x, cell.y);
                        });
                    if ((besideCenter || !behindTerrain) && canReachSite(world, worker, site, data)) {
                        if (besideCenter) {
                            return site;
                        }
                        behindTerrain = site;
                    }
                }
            }
        }
        return behindTerrain;
    }

    void ConstructionSystem::orderWorkerToBuild(
        world::GameWorld& world,
        ProductionSystem& production,
        MovementSystem& movement,
        model::Unit& worker,
        const int buildingTypeId,
        const model::Vector2D& position) {
        // Resolve the requested building type; reject ids outside the known range.
        if (buildingTypeId < 0) {
            return;
        }
        const auto buildingType = static_cast<model::BuildingType>(buildingTypeId);
        const auto data = core::data::buildingStaticDataFor(buildingType);

        const int team = worker.getTeamId();
        if (const auto refusal = queries::buildRefusal(world, team, buildingType); refusal.refused()) {
            world::emitRefusal(world, team, refusal);
            return;
        }

        // Center the footprint on the cursor tile.
        const auto centerCell = world.gridTransform().worldToGrid(position);
        const int originX = centerCell.x - data.footprintWidth / 2;
        const int originY = centerCell.y - data.footprintHeight / 2;

        if (!canPlaceBuilding(world, originX, originY, data.footprintWidth, data.footprintHeight)) {
            world::emitRefusal(world, team, { .reason = world::RefusalReason::BlockedSite });
            return;
        }

        const model::Vector2D buildingPos = footprintCenter(world, originX, originY, data);
        if (!canReachSite(world, worker, buildingPos, data)) {
            world::emitRefusal(world, team, { .reason = world::RefusalReason::SiteOutOfReach });
            return;
        }

        auto site = std::make_shared<model::Building>(buildingType, buildingPos, team);
        // Start as a fragile shell; workers raise HP/progress toward completion.
        site->beginConstruction(data.buildTimeSeconds, data.maxHp * 0.1f);
        production.registerBuildingSpawn(*site);
        world.addElement(site);
        world::emitSound(world, world::SoundCue::ConstructionComplete,
                         buildingPos, 38.0f);
        world::emitEffect(world, world::EffectType::ConstructionDust,
                          buildingPos, 72.0f, 0.65f);

        auto resources = world.playerResources(team);
        resources.pay(data.cost());
        world.setPlayerResources(team, resources);

        // Only now: a refused order must leave what the worker was doing alone.
        worker.clearOrderQueue();
        movement.cancelQueuedPath(worker);
        worker.buildAt(site.get());
    }

    world::OrderRefusal ConstructionSystem::orderWorkerTo(
        world::GameWorld& world, MovementSystem& movement, model::Unit& worker, model::Building& building) {
        if (!worker.canBuild() || building.getTeamId() != worker.getTeamId() || !building.needsWork()) {
            return { .reason = world::RefusalReason::NothingToRepair };
        }
        if (building.isComplete()) {  // a site was paid for when it was laid out
            if (const auto shortage = repairShortage(
                    world, building, {}, world::RefusalReason::NotEnoughResources); shortage.refused()) {
                return shortage;
            }
        }
        if (!canReachSite(world, worker, building.getPosition(),
                          data::buildingStaticDataFor(building.buildingType()))) {
            return { .reason = world::RefusalReason::SiteOutOfReach };
        }
        movement.cancelQueuedPath(worker);
        worker.buildAt(&building);
        return {};
    }

    void ConstructionSystem::repairBuildings(world::GameWorld& world, const float dt) {
        for (const auto& element : world.getElements()) {
            const auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (!worker || worker->getAction() != model::ActionType::Build) {
                continue;
            }
            const auto building = std::dynamic_pointer_cast<model::Building>(
                world.resolve(worker->buildTargetId()));
            if (!building || !building->isComplete()) {
                continue;
            }
            if (!building->needsWork()) {
                worker->stop();
                continue;
            }
            if (!worker->isAtBuildTarget()) {
                continue;
            }

            const auto buildTime = data::buildingStaticDataFor(building->buildingType()).buildTimeSeconds;
            const auto fullRepair = sim::Fixed::fromFloat(std::max(buildTime, 1.0f)) *
                                    sim::Fixed::fromInt(kRepairTimeFactor);
            const auto from = sim::Fixed::fromFloat(building->getHp());
            const auto full = sim::Fixed::fromFloat(building->getMaxHp());
            const auto to = std::min(from + full * sim::Fixed::fromFloat(dt) / fullRepair, full);
            const auto price = repairPrice(*building, from, to);
            const int team = building->getTeamId();
            if (const auto shortage = repairShortage(
                    world, *building, price, world::RefusalReason::RepairStopped); shortage.refused()) {
                worker->stop();
                world::emitRefusal(world, team, shortage);
                continue;
            }
            auto resources = world.playerResources(team);
            resources.pay(price);
            world.setPlayerResources(team, resources);
            building->setHp(to == full ? building->getMaxHp() : to.toFloat());
            if (!building->needsWork()) {
                worker->stop();
            }
        }
    }
}
