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
#include "game/game/systems/BuildingMendSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"
#include "game/game/systems/WorkRoutePlanner.hpp"

namespace rts::core::manager {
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
        constexpr int kFarthestRing = 28;
        // Tiles between two buildings of a computer: the clearance both keep, and a lane in the middle.
        constexpr int kLane = 3;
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

        const auto hasLaneAround = [&](const int originX, const int originY) {
            for (int y = originY - kLane; y < originY + data.footprintHeight + kLane; ++y) {
                for (int x = originX - kLane; x < originX + data.footprintWidth + kLane; ++x) {
                    if (x >= 0 && y >= 0 && x < world.gridWidth() && y < world.gridHeight() && world.isStructureCellOccupied(x, y)) {
                        return false;
                    }
                }
            }
            return true;
        };
        std::optional<model::Vector2D> behindTerrain;
        for (const auto& [originX, originY, site, ring, rank] : spots) {
            if (!canPlaceBuilding(world, originX, originY, data.footprintWidth, data.footprintHeight) ||
                !hasLaneAround(originX, originY)) {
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

    bool ConstructionSystem::hasWorkFor(const model::Unit& worker, const model::Building& building) {
        return worker.canBuild() && building.getTeamId() == worker.getTeamId() && building.needsWork() &&
               (!building.isComplete() || BuildingMendSystem::isRepairer(worker, building));
    }

    world::OrderRefusal ConstructionSystem::orderWorkerTo(
        world::GameWorld& world, MovementSystem& movement, model::Unit& worker, model::Building& building) {
        if (!worker.canBuild() || building.getTeamId() != worker.getTeamId() || !building.needsWork()) {
            return { .reason = world::RefusalReason::NothingToRepair };
        }
        if (building.isComplete()) {  // a site was paid for when it was laid out
            if (const auto refusal = BuildingMendSystem::repairRefusal(world, worker, building); refusal.refused()) {
                return refusal;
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
}
