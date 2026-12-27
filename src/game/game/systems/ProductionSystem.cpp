#include "game/game/systems/ProductionSystem.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <memory>

#include "core/data/DataRegistry.hpp"
#include "core/data/TypeIdJson.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"

namespace rts::core::manager {
    type::TypeId ProductionSystem::defaultUnitFor(const type::TypeId building) {
        const auto& produces = data::DataRegistry::global().buildingOrDefault(building).produces;
        return produces.empty() ? type::TypeId {} : produces.front();
    }

    void ProductionSystem::registerBuildingSpawn(model::Building& building) {
        // Buffer the spawn request; the actual element insertion happens in
        // flushPendingSpawns() after the per-tick element sweep completes.
        building.setUnitSpawnFn(
            [this](const type::TypeId unit, const model::Vector2D& anchor,
                   const std::optional<model::Building::Rally>& rally, int team) {
                m_pendingSpawns.push_back(PendingSpawn{ unit, anchor, rally, team });
            });
    }

    std::optional<model::Vector2D> ProductionSystem::findFreeSpawnPosition(
        const world::GameWorld& world,
        const model::Vector2D& anchor,
        const std::optional<model::Vector2D>& prefer,
        const bool flying) {
        const auto& tf = world.gridTransform();
        const auto origin = tf.worldToGrid(anchor);

        // Expand ring by ring around the anchor. Within a ring, pick the free tile
        // nearest the preferred point (rally) so units fan out toward their rally;
        // without a preference, the first free tile wins. nullopt = fully boxed in.
        constexpr int kMaxRadius = 6;
        for (int radius = 0; radius <= kMaxRadius; ++radius) {
            std::optional<model::Vector2D> best;
            float bestDistSq = std::numeric_limits<float>::max();
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    // Only inspect the perimeter of the current ring.
                    if (std::max(std::abs(dx), std::abs(dy)) != radius) {
                        continue;
                    }
                    const int gx = origin.x + dx;
                    const int gy = origin.y + dy;
                    // isBlockedStatic includes the clearance units must keep from
                    // structures. A tile inside it would trap the unit: collision
                    // rejects every step it takes from there.
                    // A flyer needs no ground: it comes out above the building.
                    const bool free = flying
                        ? world.gridQuery().inBounds(path::GridPos{ gx, gy })
                        : !world.gridQuery().isBlockedStatic(path::GridPos{ gx, gy }) &&
                              !world.isCellOccupied(gx, gy);
                    if (!free) {
                        continue;
                    }
                    const auto candidate = tf.gridToWorldCenter(path::GridPos{ gx, gy });
                    if (!prefer) {
                        return candidate;  // no preference: first free tile is fine
                    }
                    const float dSq = queries::distanceSq(candidate, *prefer);
                    if (dSq < bestDistSq) {
                        bestDistSq = dSq;
                        best = candidate;
                    }
                }
            }
            if (best) {
                return best;  // closest-to-rally free tile in the nearest occupied ring
            }
        }
        return std::nullopt;
    }

    bool ProductionSystem::isEnemyNear(
        const world::GameWorld& world, const model::Vector2D& point, const int team) {
        for (auto candidate : world::queryRadius(world, point, queries::kCommandPickRadius)) {
            if (!candidate ||
                candidate->getAction() == model::ActionType::Dead ||
                !world.areEnemies(team, candidate->getTeamId())) {
                continue;
            }
            if (queries::distanceSq(candidate->getPosition(), point) <= queries::kCommandPickRadiusSq) {
                return true;
            }
        }
        return false;
    }

    void ProductionSystem::flushPendingSpawns(
        world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy) {
        if (m_pendingSpawns.empty()) {
            return;
        }

        // Move out first so spawned-unit side effects can't grow the buffer we iterate.
        std::vector<PendingSpawn> spawns;
        spawns.swap(m_pendingSpawns);

        for (const auto& spawn : spawns) {
            const std::optional<model::Vector2D> prefer =
                spawn.rally ? std::optional{ spawn.rally->point } : std::nullopt;
            const bool flying = data::DataRegistry::global().unitOrDefault(spawn.unit).domain ==
                                data::MovementDomain::Air;
            const auto position = findFreeSpawnPosition(world, spawn.anchor, prefer, flying);
            if (!position) {
                // No room around the building yet — hold the unit and retry next tick.
                m_pendingSpawns.push_back(spawn);
                continue;
            }

            auto unit = std::make_shared<model::Unit>(spawn.unit);
            unit->setPosition(*position);
            unit->setTeamId(spawn.team);
            world.addElement(unit);
            world::emitSound(world, world::SoundCue::ProductionComplete,
                             *position, spawn.team == world.localPlayerId() ? 62.0f : 34.0f);
            world::emitEffect(world, world::EffectType::ConstructionDust,
                              *position, 42.0f, 0.45f);

            if (!spawn.rally) {
                continue;
            }
            const auto& [point, gather] = *spawn.rally;
            if (!gather || !unit->canGather() || !economy.gatherNear(world, *unit, *gather, point)) {
                // A rally point on/near an enemy means attack-move there instead of
                // a passive move, so rallied units engage on arrival.
                movement.issueRally(world, *unit, point, isEnemyNear(world, point, spawn.team));
            }
        }
    }

    nlohmann::json ProductionSystem::saveState() const {
        nlohmann::json spawns = nlohmann::json::array();
        for (const auto& spawn : m_pendingSpawns) {
            nlohmann::json entry {
                { "type", data::typeIdJson(spawn.unit) },
                { "anchor", { { "x", spawn.anchor.x }, { "y", spawn.anchor.y } } },
                { "hasRally", spawn.rally.has_value() },
                { "team", spawn.team }
            };
            if (spawn.rally) {
                entry["rally"] = { { "x", spawn.rally->point.x }, { "y", spawn.rally->point.y } };
                if (spawn.rally->gather) {
                    entry["rallyGather"] = data::typeIdJson(*spawn.rally->gather);
                }
            }
            spawns.push_back(std::move(entry));
        }
        return spawns;
    }

    void ProductionSystem::restoreState(const nlohmann::json& state) {
        m_pendingSpawns.clear();
        if (!state.is_array()) return;
        const auto vecFrom = [](const nlohmann::json& j) {
            return model::Vector2D { j.value("x", 0.0f), j.value("y", 0.0f) };
        };
        for (const auto& s : state) {
            const auto unit = data::unitIdFromJson(s.value("type", nlohmann::json(0)));
            if (!unit.valid()) continue;
            std::optional<model::Building::Rally> rally;
            if (s.value("hasRally", false)) {
                rally.emplace().point = vecFrom(s.value("rally", nlohmann::json::object()));
                if (s.contains("rallyGather")) {
                    rally->gather = data::resourceTypeFromJson(s["rallyGather"]);
                }
            }
            m_pendingSpawns.push_back(PendingSpawn {
                unit,
                vecFrom(s.value("anchor", nlohmann::json::object())),
                rally,
                s.value("team", 0)
            });
        }
    }

    void ProductionSystem::train(
        world::GameWorld& world, model::Building& building, const type::TypeId ordered) const {
        const auto unit = ordered.valid() ? ordered : defaultUnitFor(building.typeId());

        if (const auto refusal = queries::trainRefusal(world, building, unit); refusal.refused()) {
            world::emitRefusal(world, building.getTeamId(), refusal);
            return;
        }

        building.trainUnit(unit);
        auto resources = world.playerResources(building.getTeamId());
        resources.pay(data::DataRegistry::global().unitOrDefault(unit).cost());
        world.setPlayerResources(building.getTeamId(), resources);
    }

    void ProductionSystem::cancelLast(world::GameWorld& world, model::Building& building) const {
        const auto cancelled = building.cancelLastTrain();
        if (!cancelled) {
            return;
        }

        // Refund the cancelled unit's cost to the owning player.
        auto resources = world.playerResources(building.getTeamId());
        resources.refund(data::DataRegistry::global().unitOrDefault(*cancelled).cost());
        world.setPlayerResources(building.getTeamId(), resources);
    }
}
