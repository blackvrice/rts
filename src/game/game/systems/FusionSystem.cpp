#include "game/game/systems/FusionSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Flight.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "core/tech/TechTreeValidator.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        // Once they have begun, somebody who squeezes past may push them this much farther apart.
        constexpr sim::Fixed kPushedApart = sim::Fixed::fromInt(32);

        int ticksOf(const float seconds) {
            return static_cast<int>(std::lround(seconds * static_cast<float>(sim::kLogicTickHz)));
        }

        sim::Fixed between(const model::Unit& a, const model::Unit& b) {
            return (walk::toFixed(a.getPosition()) - walk::toFixed(b.getPosition())).length();
        }

        sim::Fixed reach() {
            return sim::Fixed::fromFloat(data::DataRegistry::global().fusionRule().reach);
        }

        // Neither terrain nor a building between the two. The places themselves do not count: on a
        // coarse grid somebody may stand on the edge of a cell that is closed.
        bool isOpenWay(const world::GameWorld& world, const model::Vector2D& from, const model::Vector2D& to) {
            const auto& tf = world.gridTransform();
            const auto start = tf.worldToGrid(from);
            const auto end = tf.worldToGrid(to);
            return !walk::anyTileOnPath(
                walk::toFixed(from), walk::toFixed(to), sim::Fixed {}, sim::Fixed::fromFloat(tf.tileSize),
                [&](const path::GridPos at) {
                    const bool own = (at.x == start.x && at.y == start.y) || (at.x == end.x && at.y == end.y);
                    return !own && world.gridQuery().isBlockedStatic(at);
                });
        }

        bool isDead(const model::Unit& unit) { return unit.getAction() == model::ActionType::Dead; }

        // Living units of the list in the order of their ids, which is the same after loading a game.
        std::vector<FusionSystem::UnitPtr> unitsOf(const FusionSystem::SelectedList& list) {
            std::vector<FusionSystem::UnitPtr> units;
            for (const auto& weak : list) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                if (unit && !isDead(*unit)) units.push_back(std::move(unit));
            }
            std::ranges::sort(units, {}, [](const auto& unit) { return unit->entityId().index; });
            return units;
        }

        bool isPartOf(const model::Unit& unit, const data::UnitStaticData& kind) {
            return std::ranges::contains(kind.fusedFrom, unit.typeId());
        }

        // The closest pair among them that can become `kind`.
        std::optional<FusionSystem::UnitPair> closestPair(
            const world::GameWorld& world, const std::vector<FusionSystem::UnitPtr>& units, const type::TypeId kind) {
            std::optional<FusionSystem::UnitPair> best;
            sim::Fixed bestDistance {};
            for (std::size_t i = 0; i < units.size(); ++i) {
                for (std::size_t j = i + 1; j < units.size(); ++j) {
                    const auto* made = data::DataRegistry::global().fusionOf(units[i]->typeId(), units[j]->typeId());
                    if (!made || made->typeId != kind || !FusionSystem::canFuse(world, *units[i], *units[j])) continue;
                    const auto distance = between(*units[i], *units[j]);
                    if (!best || distance < bestDistance) {
                        bestDistance = distance;
                        best = { units[i], units[j] };
                    }
                }
            }
            return best;
        }

        // HP of the first part. The two shares are whole numbers as long as the sum is one, and
        // neither part gets more than it can hold.
        float firstShare(const model::Unit& unit) {
            const auto& registry = data::DataRegistry::global();
            const auto& parts = registry.unitOrDefault(unit.typeId()).fusedFrom;
            const float first = registry.unitOrDefault(parts[0]).maxHp;
            const float second = registry.unitOrDefault(parts[1]).maxHp;
            const float share = std::floor(unit.getHp() * first / (first + second) + 0.5f);
            return std::clamp(share, std::max(0.0f, unit.getHp() - second), first);
        }

        bool isStrongEnough(const model::Unit& unit) {
            const float first = firstShare(unit);
            return first >= 1.0f && unit.getHp() - first >= 1.0f;
        }

        // Where the two parts will stand. A flyer may be above water, so both need a place on the
        // ground, on this side of whatever stops a unit on foot.
        std::optional<std::array<model::Vector2D, 2>> placesFor(const world::GameWorld& world, const model::Unit& unit) {
            const auto& tf = world.gridTransform();
            const auto& registry = data::DataRegistry::global();
            const auto& parts = registry.unitOrDefault(unit.typeId()).fusedFrom;
            const auto apart = sim::Fixed::fromFloat(registry.unitOrDefault(parts[0]).collisionRadius +
                                                     registry.unitOrDefault(parts[1]).collisionRadius);
            const auto middle = walk::toFixed(queries::middleOfMap(world));
            const auto nearest = [&](const model::Vector2D& from, const sim::Fixed atLeast, const bool onFoot) {
                constexpr float kSearch = 112.0f;
                const auto start = walk::toFixed(from);
                const auto cell = tf.worldToGrid(from);
                const int steps = static_cast<int>(kSearch / tf.tileSize);
                std::optional<model::Vector2D> best;
                std::array<std::int32_t, 3> bestRank {};
                for (int dy = -steps; dy <= steps; ++dy) {
                    for (int dx = -steps; dx <= steps; ++dx) {
                        const path::GridPos to { cell.x + dx, cell.y + dy };
                        if (world.gridQuery().isBlockedStatic(to)) continue;
                        const auto place = tf.gridToWorldCenter(to);
                        const auto spot = walk::toFixed(place);
                        if ((spot - start).length() < atLeast || (onFoot && !isOpenWay(world, from, place))) continue;
                        const auto rank = walk::nearnessRank(spot, start, middle - start);
                        if (!best || rank < bestRank) {
                            bestRank = rank;
                            best = place;
                        }
                    }
                }
                return best;
            };
            // Above water or a building the nearest ground will do for the first.
            const bool stands = !world.gridQuery().isBlockedStatic(tf.worldToGrid(unit.getPosition()));
            const auto first = stands ? std::optional { unit.getPosition() }
                                      : nearest(unit.getPosition(), sim::Fixed {}, false);
            const auto second = first ? nearest(*first, apart, true) : std::nullopt;
            if (!second) return std::nullopt;
            return std::array { *first, *second };
        }

        world::RefusalReason splitProblem(const world::GameWorld& world, const model::Unit& unit) {
            using enum world::RefusalReason;
            if (!data::DataRegistry::global().unitOrDefault(unit.typeId()).isFusion()) return NothingToSplit;
            if (!unit.canReshape()) return NotReadyToReshape;
            if (!isStrongEnough(unit)) return TooWeakToSplit;
            return placesFor(world, unit) ? None : NoRoomToSplit;
        }

        int splitTicks(const world::GameWorld& world, const model::Unit& unit) {
            const int ticks = ticksOf(data::DataRegistry::global().fusionRule().splitSeconds);
            const bool quick = std::ranges::any_of(world.getElements(), [&](const auto& element) {
                const auto* building = dynamic_cast<const model::Building*>(element.get());
                if (!building || building->getTeamId() != unit.getTeamId() || !building->isComplete() ||
                    building->getAction() == model::ActionType::Dead) {
                    return false;
                }
                const float radius = data::DataRegistry::global().buildingOrDefault(building->typeId()).quickSplitRadius;
                return radius > 0.0f && (walk::toFixed(building->getPosition()) - walk::toFixed(unit.getPosition())).length() <=
                                            sim::Fixed::fromFloat(radius);
            });
            return quick ? ticks / 2 : ticks;
        }

        // A glow around those it happens to, so that the enemy sees it coming.
        void showGlow(world::GameWorld& world, const model::Unit& unit, const float radius) {
            world::emitEffect(world, world::EffectType::Heal, model::shownPosition(unit), radius, 0.6f, 0xFF7FE8FFu);
        }

        void showChange(world::GameWorld& world, const model::Unit& unit) {
            world::emitSound(world, world::SoundCue::ProductionComplete, unit.getPosition(),
                             unit.getTeamId() == world.localPlayerId() ? 62.0f : 34.0f);
            showGlow(world, unit, 96.0f);
        }

        void refund(world::GameWorld& world, const int team, const type::TypeId kind) {
            const auto& made = data::DataRegistry::global().unitOrDefault(kind);
            auto resources = world.playerResources(team);
            resources.refund({ made.goldCost, made.manaCost, 0 });
            world.setPlayerResources(team, resources);
        }

        void breakOff(world::GameWorld& world, model::Unit& unit, model::Unit* partner) {
            if (unit.reshaping()->target.valid()) refund(world, unit.getTeamId(), unit.reshaping()->target);
            unit.endReshaping();
            if (partner && partner->isReshaping()) partner->endReshaping();
        }

        std::shared_ptr<model::Unit> partnerOf(const world::GameWorld& world, const model::Unit& unit) {
            auto partner = std::dynamic_pointer_cast<model::Unit>(world.resolve(unit.reshaping()->partner));
            const bool mutual = partner && partner->isReshaping() && partner->reshaping()->partner == unit.entityId();
            return mutual ? partner : nullptr;
        }
    }

    bool FusionSystem::canFuse(const world::GameWorld& world, const model::Unit& a, const model::Unit& b) {
        return &a != &b && a.getTeamId() == b.getTeamId() && a.canReshape() && b.canReshape() &&
               data::DataRegistry::global().fusionOf(a.typeId(), b.typeId()) && between(a, b) <= reach() &&
               isOpenWay(world, a.getPosition(), b.getPosition());
    }

    world::OrderRefusal FusionSystem::fuseRefusal(
        const world::GameWorld& world, const SelectedList& list, const type::TypeId kind) {
        const auto units = unitsOf(list);
        const auto* made = data::DataRegistry::global().unit(kind);
        const auto has = [&](const type::TypeId part, const bool ready) {
            return std::ranges::any_of(units, [&](const auto& unit) {
                return unit->typeId() == part && (!ready || unit->canReshape());
            });
        };
        if (!made || !made->isFusion() || !has(made->fusedFrom[0], false) || !has(made->fusedFrom[1], false)) {
            return { .reason = world::RefusalReason::NothingToFuse };
        }
        const int team = units.front()->getTeamId();
        if (const auto tech = tech::TechTreeValidator::canProduce(queries::buildTechState(world, team), kind); !tech.ok) {
            return { .reason = world::RefusalReason::MissingBuilding, .missingBuilding = tech.missingBuilding };
        }
        if (!has(made->fusedFrom[0], true) || !has(made->fusedFrom[1], true)) {
            return { .reason = world::RefusalReason::NotReadyToReshape };
        }
        if (!closestPair(world, units, kind)) {
            return { .reason = world::RefusalReason::TooFarToFuse };
        }
        const auto have = world.playerResources(team);
        if (have.gold < made->goldCost || have.mana < made->manaCost) {
            return { .reason = world::RefusalReason::NotEnoughResources,
                     .missingGold = std::max(0, made->goldCost - have.gold),
                     .missingMana = std::max(0, made->manaCost - have.mana) };
        }
        return {};
    }

    world::OrderRefusal FusionSystem::splitRefusal(const world::GameWorld& world, const SelectedList& list) {
        // One that can is enough. Otherwise the reason of the last fused one is told.
        world::OrderRefusal refusal { .reason = world::RefusalReason::NothingToSplit };
        for (const auto& unit : unitsOf(list)) {
            const auto problem = splitProblem(world, *unit);
            if (problem == world::RefusalReason::None) return {};
            if (problem != world::RefusalReason::NothingToSplit) refusal.reason = problem;
        }
        return refusal;
    }

    void FusionSystem::begin(world::GameWorld& world, model::Unit& a, model::Unit& b, const type::TypeId kind) {
        const auto& made = data::DataRegistry::global().unitOrDefault(kind);
        auto resources = world.playerResources(a.getTeamId());
        resources.pay({ made.goldCost, made.manaCost, 0 });
        world.setPlayerResources(a.getTeamId(), resources);
        const int ticks = ticksOf(made.buildTimeSeconds);
        a.beginReshaping({ .target = kind, .partner = b.entityId(), .ticksLeft = ticks });
        b.beginReshaping({ .target = kind, .partner = a.entityId(), .ticksLeft = ticks });
    }

    void FusionSystem::fuse(world::GameWorld& world, const SelectedList& list, const type::TypeId kind) {
        if (const auto refusal = fuseRefusal(world, list, kind); refusal.refused()) {
            world::emitRefusal(world, world.localPlayerId(), refusal);
            return;
        }
        const auto units = unitsOf(list);
        while (!fuseRefusal(world, list, kind).refused()) {
            const auto pair = closestPair(world, units, kind);
            begin(world, *pair->first, *pair->second, kind);
        }
    }

    void FusionSystem::split(world::GameWorld& world, const SelectedList& list) {
        if (const auto refusal = splitRefusal(world, list); refusal.refused()) {
            world::emitRefusal(world, world.localPlayerId(), refusal);
            return;
        }
        for (const auto& unit : unitsOf(list)) {
            if (splitProblem(world, *unit) == world::RefusalReason::None) {
                unit->beginReshaping({ .ticksLeft = splitTicks(world, *unit) });
            }
        }
    }

    void FusionSystem::cancel(world::GameWorld& world, model::Unit& unit) {
        if (unit.isReshaping()) breakOff(world, unit, partnerOf(world, unit).get());
    }

    std::vector<FusionSystem::UnitPair> FusionSystem::update(world::GameWorld& world) {
        // Those that died in this tick are among them: their owner still gets the mana back.
        std::vector<UnitPtr> units;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->isReshaping()) units.push_back(std::move(unit));
        }
        std::ranges::sort(units, {}, [](const auto& unit) { return unit->entityId().index; });

        const auto& registry = data::DataRegistry::global();
        const int rest = ticksOf(registry.fusionRule().restSeconds);
        constexpr int kGlowTicks = sim::kLogicTickHz / 2;
        std::vector<UnitPair> parted;
        for (const auto& unit : units) {
            if (!unit->isReshaping()) continue;  // the partner came first
            const auto kind = unit->reshaping()->target;
            if (kind.valid()) {
                const auto partner = partnerOf(world, *unit);
                const auto fine = [](const model::Unit& one) { return !isDead(one) && !one.isStunned(); };
                if (!partner || !fine(*unit) || !fine(*partner) || between(*unit, *partner) > reach() + kPushedApart) {
                    breakOff(world, *unit, partner.get());
                    continue;
                }
                if (partner->entityId().index < unit->entityId().index) continue;  // it counted for both
                partner->advanceReshaping();
                const int left = unit->advanceReshaping();
                if (left > 0) {
                    if (left % kGlowTicks == 0) {
                        showGlow(world, *unit, 60.0f);
                        showGlow(world, *partner, 60.0f);
                    }
                    continue;
                }
                const auto a = unit->getPosition();
                const auto b = partner->getPosition();
                const model::Vector2D halfway { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f };
                unit->fuseWith(*partner, registry.unitOrDefault(kind), rest);
                if (!world.gridQuery().isBlockedStatic(world.gridTransform().worldToGrid(halfway))) {
                    unit->setPosition(halfway);
                    unit->settleHere();
                }
                showChange(world, *unit);
                continue;
            }

            if (isDead(*unit) || unit->isStunned()) {
                breakOff(world, *unit, nullptr);
                continue;
            }
            if (const int left = unit->advanceReshaping(); left > 0) {
                if (left % kGlowTicks == 0) showGlow(world, *unit, 60.0f);
                continue;
            }
            // Asked again: it lost HP or somebody built next to it.
            const auto places = isStrongEnough(*unit) ? placesFor(world, *unit) : std::nullopt;
            if (!places) {
                breakOff(world, *unit, nullptr);
                world::emitRefusal(world, unit->getTeamId(),
                                   { .reason = isStrongEnough(*unit) ? world::RefusalReason::NoRoomToSplit
                                                                     : world::RefusalReason::TooWeakToSplit });
                continue;
            }
            auto second = unit->split(firstShare(*unit), rest);
            unit->setPosition((*places)[0]);
            second->setPosition((*places)[1]);
            unit->settleHere();
            second->settleHere();
            world.addElement(second);
            showChange(world, *unit);
            showChange(world, *second);
            parted.emplace_back(unit, second);
        }
        return parted;
    }
}
