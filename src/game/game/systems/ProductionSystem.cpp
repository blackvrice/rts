#include "game/game/systems/ProductionSystem.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

#include "core/data/DataRegistry.hpp"
#include "core/data/TypeIdJson.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/ConversionSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ResearchSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        // From a wall to where units come out: a little more than the clearance they keep from it.
        constexpr int kExitDistance = 52;

        bool isBehindTerrain(const world::GameWorld& world, const sim::FixedVec2& from, const sim::FixedVec2& to) {
            return walk::anyTileOnPath(from, to, sim::Fixed {}, sim::Fixed::fromFloat(world.gridTransform().tileSize),
                                       [&world](const path::GridPos cell) {
                                           return world.isTileBlocked(cell.x, cell.y);
                                       });
        }
    }

    type::TypeId ProductionSystem::defaultUnitFor(const type::TypeId building) {
        const auto& produces = data::DataRegistry::global().buildingOrDefault(building).produces;
        return produces.empty() ? type::TypeId {} : produces.front();
    }

    void ProductionSystem::registerBuildingSpawn(const world::GameWorld& world, model::Building& building) {
        // Buffer the spawn request; the actual element insertion happens in
        // flushPendingSpawns() after the per-tick element sweep completes.
        building.setUnitSpawnFn([this, &world](const type::TypeId unit, const model::Building& from) {
            const auto& registry = data::DataRegistry::global();
            const int units = registry.researchStep(unit) ? 1 : registry.unitOrDefault(unit).unitsPerOrder;
            for (int i = 0; i < units; ++i) {
                m_pendingSpawns.push_back(PendingSpawn{ unit, exitPoint(world, from), from.rally(), from.getTeamId() });
            }
        });
    }

    model::Vector2D ProductionSystem::exitPoint(const world::GameWorld& world, const model::Building& building) {
        const auto center = walk::toFixed(building.getPosition());
        const auto way = walk::toFixed(building.rally() ? building.rally()->point : queries::middleOfMap(world)) - center;

        // A straight line from the center leaves the walls, widened by the exit distance, on the
        // side where it uses up the smaller part of the way.
        const auto limit = building.bodyHalfExtents() +
                           sim::FixedVec2 { sim::Fixed::fromInt(kExitDistance), sim::Fixed::fromInt(kExitDistance) };
        const std::int64_t wayX = way.x.abs().raw();
        const std::int64_t wayY = way.y.abs().raw();
        if (wayX == 0 && wayY == 0) {
            return walk::toWorld({ center.x, center.y + limit.y });
        }
        const bool sideways = wayX * limit.y.raw() > wayY * limit.x.raw();
        const std::int64_t part = sideways ? limit.x.raw() : limit.y.raw();
        const std::int64_t whole = sideways ? wayX : wayY;
        const auto shortened = [part, whole](const sim::Fixed along) {
            return sim::Fixed::fromRaw(static_cast<std::int32_t>(std::int64_t { along.raw() } * part / whole));
        };
        const sim::FixedVec2 exit { center.x + shortened(way.x), center.y + shortened(way.y) };
        // Nobody may come out on the far side of a river because it is narrow.
        constexpr int kSteps = 8;
        for (int step = kSteps; step > 0; --step) {
            const auto share = sim::Fixed::fromInt(step) / sim::Fixed::fromInt(kSteps);
            const auto reached = center + (exit - center) * share;
            if (!isBehindTerrain(world, center, reached)) {
                return walk::toWorld(reached);
            }
        }
        return walk::toWorld(center);
    }

    std::optional<model::Vector2D> ProductionSystem::findFreeSpawnPosition(
        const world::GameWorld& world, const model::Vector2D& anchor, const bool flying) {
        const auto& tf = world.gridTransform();
        const auto exit = walk::toFixed(anchor);
        const auto look = walk::toFixed(queries::middleOfMap(world)) - exit;
        const auto origin = tf.worldToGrid(anchor);

        constexpr int kMaxRadius = 6;
        std::optional<model::Vector2D> best;
        std::pair<bool, std::array<std::int32_t, 3>> bestRank;
        for (int dy = -kMaxRadius; dy <= kMaxRadius; ++dy) {
            for (int dx = -kMaxRadius; dx <= kMaxRadius; ++dx) {
                const path::GridPos cell { origin.x + dx, origin.y + dy };
                // isBlockedStatic includes the clearance units must keep from
                // structures. A tile inside it would trap the unit: collision
                // rejects every step it takes from there.
                // A flyer needs no ground: it comes out above whatever is there.
                const bool free = flying ? world.gridQuery().inBounds(cell)
                                         : !world.gridQuery().isBlockedStatic(cell) &&
                                               !world.isCellOccupied(cell.x, cell.y);
                if (!free) {
                    continue;
                }
                const auto candidate = tf.gridToWorldCenter(cell);
                const auto spot = walk::toFixed(candidate);
                const std::pair rank { !flying && isBehindTerrain(world, exit, spot),
                                       walk::nearnessRank(spot, exit, look) };
                if (!best || rank < bestRank) {
                    bestRank = rank;
                    best = candidate;
                }
            }
        }
        return best;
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
            if (data::DataRegistry::global().researchStep(spawn.unit)) {
                ResearchSystem::finish(world, spawn.anchor, spawn.team, spawn.unit);
            } else if (data::DataRegistry::global().unitOrDefault(spawn.unit).isPact) {
                auto& pacts = world.pacts(spawn.team);
                pacts.waiting.push_back(spawn.unit);
                // Otherwise the throne calls it in, and that is what its player hears.
                if (pacts.held) {
                    world::emitSound(world, world::SoundCue::ProductionComplete, spawn.anchor,
                                     spawn.team == world.localPlayerId() ? 62.0f : 34.0f);
                }
            } else if (!comeOut(world, movement, economy, spawn)) {
                // No room around the building yet — hold the unit and retry next tick.
                m_pendingSpawns.push_back(spawn);
            }
        }
    }

    bool ProductionSystem::comeOut(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy,
                                   const model::Building& building, const type::TypeId unit) {
        return comeOut(world, movement, economy,
                       PendingSpawn { unit, exitPoint(world, building), building.rally(), building.getTeamId() });
    }

    bool ProductionSystem::comeOut(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy,
                                   const PendingSpawn& spawn) {
        // What is made of another kind comes out as that one and goes on to be converted.
        const auto& registry = data::DataRegistry::global();
        const auto base = registry.unitOrDefault(spawn.unit).convertsFrom;
        const auto kind = base.valid() ? base : spawn.unit;
        const bool flying = registry.unitOrDefault(kind).domain == data::MovementDomain::Air;
        const auto position = findFreeSpawnPosition(world, spawn.anchor, flying);
        if (!position) {
            return false;
        }

        auto unit = std::make_shared<model::Unit>(kind);
        unit->setPosition(*position);
        unit->setTeamId(spawn.team);
        world.addElement(unit);
        world.recordTrained(spawn.team);
        world::emitSound(world, world::SoundCue::ProductionComplete,
                         *position, spawn.team == world.localPlayerId() ? 62.0f : 34.0f);
        world::emitEffect(world, world::EffectType::ConstructionDust,
                          *position, 42.0f, 0.45f);

        if ((base.valid() && ConversionSystem::sendOn(world, *unit, spawn.unit)) || !spawn.rally) {
            return true;
        }
        const auto& [point, gather] = *spawn.rally;
        if (!gather || !unit->canGather() || !economy.gatherNear(world, *unit, *gather, point)) {
            // A rally point on/near an enemy means attack-move there instead of
            // a passive move, so rallied units engage on arrival.
            movement.issueRally(world, *unit, point, isEnemyNear(world, point, spawn.team));
        }
        return true;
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
        start(world, building, unit);
    }

    void ProductionSystem::start(world::GameWorld& world, model::Building& building, const type::TypeId unit) {
        const auto& registry = data::DataRegistry::global();
        if (registry.researchLine(unit)) {
            ResearchSystem::start(world, building, unit);
            return;
        }
        const auto& data = registry.unitOrDefault(unit);
        const auto& produces = registry.buildingOrDefault(building.typeId()).produces;
        if (data.convertsFrom.valid() && std::ranges::contains(produces, unit)) {
            queries::findConvertible(world, building, data)->beginConversion(unit, building);
        } else if (std::ranges::contains(registry.buildingOrDefault(building.typeId()).attunes.kinds, unit)) {
            queries::findAttunable(world, building, unit)->beginConversion(unit, building);
        } else {
            building.trainUnit(unit);
        }
        auto resources = world.playerResources(building.getTeamId());
        resources.pay(queries::trainCost(building, data));
        world.setPlayerResources(building.getTeamId(), resources);
    }

    void ProductionSystem::cancelLast(world::GameWorld& world, model::Building& building) const {
        const auto cancelled = building.cancelLastTrain();
        if (!cancelled) {
            ConversionSystem::cancelLast(world, building);
            return;
        }

        // A unit gives back all it cost, research only a part.
        auto resources = world.playerResources(building.getTeamId());
        const auto& registry = data::DataRegistry::global();
        const auto* step = registry.researchStep(*cancelled);
        resources.refund(step ? ResearchSystem::refund(*step) : registry.fullCost(registry.unitOrDefault(*cancelled)));
        // The one in work was called off when none is left, and with it what made it faster.
        if (building.trainQueueSize() == 0 && building.takeHurry()) {
            resources.remains = std::min(registry.remainsRule().mostStored,
                                         resources.remains + registry.buildingOrDefault(building.typeId()).remainsHurry.remains);
        }
        world.setPlayerResources(building.getTeamId(), resources);
    }
}
