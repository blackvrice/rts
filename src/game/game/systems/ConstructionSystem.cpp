#include "game/game/systems/ConstructionSystem.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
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
            const auto cost = data::DataRegistry::global().buildingOrDefault(building.typeId()).cost();
            const std::int64_t maxHp = std::max(1, sim::Fixed::fromFloat(building.getMaxHp()).raw());
            const auto upTo = [&](const std::int64_t whole) {
                const std::int64_t repair = (whole * kRepairCostPercent + 99) / 100;
                return static_cast<int>(repair * hp.raw() / maxHp);
            };
            return { .gold = upTo(cost.gold), .mana = upTo(cost.mana) };
        }

        model::Cost repairPrice(const model::Building& building, const sim::Fixed from, const sim::Fixed to) {
            const auto before = repairPriceUpTo(building, from);
            const auto after = repairPriceUpTo(building, to);
            return { .gold = after.gold - before.gold, .mana = after.mana - before.mana };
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
            if (!isShort(have.gold, step.gold, rest.gold) && !isShort(have.mana, step.mana, rest.mana)) {
                return {};
            }
            return { .reason = reason,
                     .missingGold = std::max(0, rest.gold - have.gold),
                     .missingMana = std::max(0, rest.mana - have.mana) };
        }
    }

    bool ConstructionSystem::canPlaceBuilding(
        const world::GameWorld& world, const int originX, const int originY, const int w, const int h) {
        const auto& levels = world.levels();
        for (int dy = 0; dy < h; ++dy) {
            for (int dx = 0; dx < w; ++dx) {
                const int gx = originX + dx;
                const int gy = originY + dy;
                if (world.isTileBlocked(gx, gy) || world.isCellOccupied(gx, gy)) {
                    return false;
                }
                // A house on the ramp would close the only way up.
                if (!levels.empty() &&
                    levels[static_cast<std::size_t>(gy) * world.gridWidth() + gx] == map::Level::Ramp) {
                    return false;
                }
            }
        }
        return true;
    }

    ConstructionSystem::Placement ConstructionSystem::placementAt(
        const world::GameWorld& world, const data::BuildingStaticData& data, const model::Vector2D& position) {
        const auto centerCell = world.gridTransform().worldToGrid(position);
        const int originX = centerCell.x - data.footprintWidth / 2;
        const int originY = centerCell.y - data.footprintHeight / 2;
        if (data.extracts) {
            std::shared_ptr<model::ResourceNode> nearest;
            std::optional<queries::ClickHit> best;
            for (const auto& element : world.getElements()) {
                auto node = std::dynamic_pointer_cast<model::ResourceNode>(element);
                if (!node || node->type() != *data.extracts || node->isDepleted()) continue;
                const auto hit = queries::clickHit(*node, position);
                if (hit.isCommandTarget() && (!best || hit < *best)) {
                    best = hit;
                    nearest = std::move(node);
                }
            }
            if (!nearest) {
                return { footprintCenter(world, originX, originY, data), world::RefusalReason::NeedsResource };
            }
            return { nearest->getPosition(), queries::hasBuildingOn(world, *nearest)
                                                 ? world::RefusalReason::NeedsResource
                                                 : world::RefusalReason::None };
        }
        return { footprintCenter(world, originX, originY, data),
                 canPlaceBuilding(world, originX, originY, data.footprintWidth, data.footprintHeight)
                     ? world::RefusalReason::None : world::RefusalReason::BlockedSite };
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
        const world::GameWorld& world, const model::Vector2D& center, const model::Vector2D& front,
        const data::BuildingStaticData& data, const model::Unit& worker) {
        constexpr int kNearestRing = 5;
        constexpr int kFarthestRing = 14;
        struct Spot {
            int originX, originY;
            model::Vector2D site;
            int ring;
            std::array<std::int32_t, 3> rank;
        };
        const auto& tf = world.gridTransform();
        const sim::Fixed tile = sim::Fixed::fromFloat(tf.tileSize);
        const auto from = walk::toFixed(center);
        const auto goal = walk::toFixed(front);
        const auto centerCell = tf.worldToGrid(center);
        std::vector<Spot> spots;
        // One tile more than the farthest ring: the middle of an even footprint lies between tiles.
        for (int dy = -kFarthestRing - 1; dy <= kFarthestRing + 1; ++dy) {
            for (int dx = -kFarthestRing - 1; dx <= kFarthestRing + 1; ++dx) {
                const int originX = centerCell.x + dx - data.footprintWidth / 2;
                const int originY = centerCell.y + dy - data.footprintHeight / 2;
                const auto site = footprintCenter(world, originX, originY, data);
                const auto away = walk::toFixed(site) - from;
                const int ring = (std::max(away.x.abs(), away.y.abs()) / tile + sim::Fixed::fromFloat(0.5f)).toInt();
                if (ring >= kNearestRing && ring <= kFarthestRing) {
                    spots.push_back({ originX, originY, site, ring,
                                      walk::nearnessRank(walk::toFixed(site), goal, goal - from) });
                }
            }
        }
        std::ranges::stable_sort(spots, {}, [](const Spot& spot) { return std::pair { spot.ring, spot.rank }; });

        std::optional<model::Vector2D> behindTerrain;
        for (const auto& [originX, originY, site, ring, rank] : spots) {
            if (!canPlaceBuilding(world, originX, originY, data.footprintWidth, data.footprintHeight)) {
                continue;
            }
            const bool besideCenter = !walk::anyTileOnPath(
                from, walk::toFixed(site), sim::Fixed {}, tile, [&world](const path::GridPos cell) {
                    return world.isTileBlocked(cell.x, cell.y);
                });
            if ((besideCenter || !behindTerrain) && canReachSite(world, worker, site, data)) {
                if (besideCenter) {
                    return site;
                }
                behindTerrain = site;
            }
        }
        return behindTerrain;
    }

    void ConstructionSystem::orderWorkerToBuild(
        world::GameWorld& world,
        ProductionSystem& production,
        MovementSystem& movement,
        model::Unit& worker,
        const type::TypeId building,
        const model::Vector2D& position) {
        const int team = worker.getTeamId();
        const auto& race = queries::raceOf(world, team);
        if (std::ranges::find(race.buildings, building) == race.buildings.end()) {
            // The menu does not offer it, so there is no text for the player.
            std::cerr << "[ConstructionSystem] '" << building.str() << "' is not built by the race '"
                      << race.typeId.str() << "', order ignored\n";
            return;
        }
        const auto& data = data::DataRegistry::global().buildingOrDefault(building);
        if (const auto refusal = queries::buildRefusal(world, team, building); refusal.refused()) {
            world::emitRefusal(world, team, refusal);
            return;
        }

        const auto [buildingPos, problem] = placementAt(world, data, position);
        if (problem != world::RefusalReason::None) {
            world::emitRefusal(world, team, { .reason = problem });
            return;
        }
        if (!canReachSite(world, worker, buildingPos, data)) {
            world::emitRefusal(world, team, { .reason = world::RefusalReason::SiteOutOfReach });
            return;
        }

        auto site = std::make_shared<model::Building>(building, buildingPos, team);
        // Start as a fragile shell; workers raise HP/progress toward completion.
        site->beginConstruction(data.buildTimeSeconds, data.maxHp * 0.1f);
        production.registerBuildingSpawn(world, *site);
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
        // Whoever builds a mine goes on to work in it.
        if (const auto node = queries::resourceUnder(world, *site); node && worker.canGather()) {
            worker.enqueueOrder({ .type = model::OrderType::Gather, .targetEntityId = node->entityId() });
        }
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
                          data::DataRegistry::global().buildingOrDefault(building.typeId()))) {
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

            const auto buildTime = data::DataRegistry::global().buildingOrDefault(building->typeId()).buildTimeSeconds;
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
