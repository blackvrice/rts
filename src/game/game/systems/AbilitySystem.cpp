#include "game/game/systems/AbilitySystem.hpp"

#include <algorithm>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

#include "core/data/AbilityData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using Reason = world::RefusalReason;
        using data::AbilityData;
        using data::AbilitySide;
        using data::AbilityTarget;
        using UnitPtr = std::shared_ptr<model::Unit>;

        // A unit that casts by itself looks around this often, each in a tick of its own.
        constexpr std::uint32_t kLookEvery = 10;
        // The player's units keep it for so many, or they would waste it on the first scratch.
        constexpr int kWorthForPlayer = 3;

        int ticksOf(const float seconds) { return static_cast<int>(seconds * sim::kLogicTickHz + 0.5f); }

        // 0xAARRGGBB as the effects want it, 0xRRGGBBAA.
        std::uint32_t effectColor(const std::uint32_t argb) { return (argb << 8) | (argb >> 24); }

        sim::Fixed apart(const model::Vector2D& a, const model::Vector2D& b) {
            return (walk::toFixed(a) - walk::toFixed(b)).length();
        }

        bool isAlive(const model::Unit& unit) { return unit.getAction() != model::ActionType::Dead; }

        bool isWithin(const model::Vector2D& a, const model::Vector2D& b, const float distance) {
            return apart(a, b) <= sim::Fixed::fromFloat(distance);
        }

        bool canSee(const world::GameWorld& world, const int team, const model::Vector2D& at) {
            const auto cell = world.gridTransform().worldToGrid(at);
            return world.fog(team).get(cell.x, cell.y) == map::FogOfWar::State::Visible;
        }

        // In the order of their ids, which is the same after loading a game.
        std::vector<UnitPtr> livingUnits(const world::GameWorld& world) {
            std::vector<UnitPtr> units;
            for (const auto& element : world.getElements()) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (unit && isAlive(*unit)) units.push_back(std::move(unit));
            }
            std::ranges::sort(units, {}, [](const auto& unit) { return unit->entityId().index; });
            return units;
        }

        // Where it is cast, and on whom when it is for one unit only.
        struct Aim {
            model::Vector2D spot {};
            ecs::EntityId target { ecs::InvalidEntityId };
        };

        UnitPtr targetOf(const world::GameWorld& world, const Aim& aim) {
            return std::dynamic_pointer_cast<model::Unit>(world.resolve(aim.target));
        }

        world::OrderRefusal aimRefusal(const world::GameWorld& world, const AbilityData& ability,
                                       const model::Unit& caster, const Aim& aim) {
            if (ability.target == AbilityTarget::Self) return {};
            auto spot = aim.spot;
            if (ability.target == AbilityTarget::Unit) {
                const auto target = targetOf(world, aim);
                if (!target || !AbilitySystem::affects(world, ability, caster.getTeamId(), caster, *target)) {
                    return { .reason = Reason::NoTargetForAbility };
                }
                spot = target->getPosition();
            }
            if (!canSee(world, caster.getTeamId(), spot)) return { .reason = Reason::UnseenTarget };
            if (!isWithin(caster.getPosition(), spot, ability.reach)) return { .reason = Reason::TooFarToCast };
            return {};
        }

        // The unit at the place that the ability can be used on. The nearest one, if several are.
        Aim aimAt(const world::GameWorld& world, const AbilityData& ability, const model::Unit& caster,
                  const model::Vector2D& at) {
            if (ability.target != AbilityTarget::Unit) return { .spot = at };
            UnitPtr best;
            queries::ClickHit bestHit;
            for (const auto& element : world.getElements()) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (!unit || !AbilitySystem::affects(world, ability, caster.getTeamId(), caster, *unit)) continue;
                const auto hit = queries::clickHit(*unit, at);
                if (hit.isCommandTarget() && (!best || hit < bestHit)) {
                    bestHit = hit;
                    best = std::move(unit);
                }
            }
            return best ? Aim { best->getPosition(), best->entityId() } : Aim { .spot = at };
        }

        // Those it reaches from there, the nearest first.
        std::vector<UnitPtr> reachedFrom(const world::GameWorld& world, const std::vector<UnitPtr>& units,
                                         const AbilityData& ability, const int team, const model::Unit& caster,
                                         const model::Vector2D& spot, const float radius) {
            std::vector<std::tuple<sim::Fixed, std::uint32_t, UnitPtr>> near;
            for (const auto& unit : units) {
                if (!isAlive(*unit) || !AbilitySystem::affects(world, ability, team, caster, *unit)) continue;
                const auto distance = apart(unit->getPosition(), spot);
                if (distance <= sim::Fixed::fromFloat(radius)) {
                    near.emplace_back(distance, unit->entityId().index, unit);
                }
            }
            std::ranges::sort(near, {}, [](const auto& one) { return std::pair { std::get<0>(one), std::get<1>(one) }; });
            if (ability.most > 0 && near.size() > static_cast<std::size_t>(ability.most)) {
                near.resize(static_cast<std::size_t>(ability.most));
            }
            std::vector<UnitPtr> reached;
            for (auto& one : near) reached.push_back(std::move(std::get<2>(one)));
            return reached;
        }

        // Toward the middle, as far as the way is free.
        void pull(const world::GameWorld& world, const CollisionSystem& collision, model::Unit& unit,
                  const model::Vector2D& middle, const float distance) {
            // One in training for something else stands inside a building.
            if (unit.isSteady() || (unit.isConverting() && unit.conversion()->training)) return;
            constexpr auto kStep = sim::Fixed::fromInt(5);
            const auto to = walk::toFixed(middle);
            for (auto left = sim::Fixed::fromFloat(distance); left > sim::Fixed {}; left -= kStep) {
                const auto from = unit.getPosition();
                const auto next = walk::toWorld(sim::stepToward(walk::toFixed(from), to, std::min(left, kStep)));
                if (next.x == from.x && next.y == from.y) return;
                const auto cell = world.gridTransform().worldToGrid(next);
                if (!world.gridQuery().inBounds(cell) ||
                    CollisionSystem::entersBlockedTerrain(world, unit, from, next)) {
                    return;
                }
                // In a crowd they touch each other all the time. That stops only a step into somebody.
                if (const auto hit = collision.findMoveBlocker(world, unit, next, from);
                    hit && (!hit->isUnit || apart(next, hit->center) < apart(from, hit->center))) {
                    return;
                }
                unit.setPosition(next);
            }
        }

        // What it does at once. `caster` may be gone by then when it had to wait for the omen.
        void strike(world::GameWorld& world, const CollisionSystem& collision, const AbilityData& ability,
                    model::Unit* caster, const ecs::EntityId casterId, const std::vector<UnitPtr>& reached,
                    const model::Vector2D& spot) {
            for (const auto& unit : reached) {
                if (!isAlive(*unit)) continue;
                if (ability.damage > 0.0f) {
                    unit->sufferDamage(ability.damage * data::damageMultiplier(data::WeaponType::Magic, unit->armorType()),
                                       nullptr, { .aimed = ability.target == AbilityTarget::Unit, .skill = true });
                    unit->noticeShot(casterId);
                    if (!isAlive(*unit)) continue;
                }
                if (ability.heal > 0.0f) unit->heal(ability.heal);
                if (ability.cleanses) unit->cleanse();
                if (ability.stunSeconds > 0.0f) unit->beStunned(ability.stunSeconds);
                if (ability.lasts() && !ability.isZone) unit->receive(ability);
                if (ability.pull > 0.0f) pull(world, collision, *unit, spot, ability.pull);
            }
        }

        void show(world::GameWorld& world, const AbilityData& ability, const model::Vector2D& at, const float radius) {
            world::emitEffect(world, world::EffectType::AbilityRing, at, std::max(radius, 40.0f), 0.6f, effectColor(ability.color));
        }

        void release(world::GameWorld& world, const CollisionSystem& collision, const std::vector<UnitPtr>& units,
                     const AbilityData& ability, model::Unit& caster, const Aim& aim) {
            caster.payForCast();
            const auto target = targetOf(world, aim);
            const auto spot = ability.target == AbilityTarget::Self ? caster.getPosition()
                            : target ? target->getPosition() : aim.spot;
            world::emitSound(world, world::SoundCue::AttackFire, spot, 70.0f);
            show(world, ability, spot, ability.radius);
            if (ability.isZone || ability.omenSeconds > 0.0f) {
                world.zones().push_back({ .ability = ability.typeId, .team = caster.getTeamId(),
                                          .caster = caster.entityId(), .spot = spot,
                                          .ticksLeft = ticksOf(ability.omenSeconds > 0.0f ? ability.omenSeconds : ability.seconds),
                                          .radius = ability.radius });
                return;
            }
            std::vector<UnitPtr> reached;
            if (ability.radius > 0.0f) {
                reached = reachedFrom(world, units, ability, caster.getTeamId(), caster, spot, ability.radius);
            } else if (ability.target == AbilityTarget::Unit) {
                reached = { target };
            } else {
                reached = { std::static_pointer_cast<model::Unit>(caster.shared_from_this()) };
            }
            strike(world, collision, ability, &caster, caster.entityId(), reached, spot);
        }

        void workOnCasts(world::GameWorld& world, const CollisionSystem& collision, const std::vector<UnitPtr>& units) {
            for (const auto& unit : units) {
                if (!isAlive(*unit) || !unit->isCasting() || unit->advanceCast() > 0) continue;
                const auto* ability = unit->ability();
                if (!ability) continue;
                const auto cast = unit->cast();
                const Aim aim { cast.spot, cast.target };
                // Everything is asked again: the target may be gone, or out of reach by now.
                auto refusal = AbilitySystem::casterRefusal(*unit);
                if (!refusal.refused()) refusal = aimRefusal(world, *ability, *unit, aim);
                if (!refusal.refused()) {
                    release(world, collision, units, *ability, *unit, aim);
                } else if (!cast.byItself) {
                    world::emitRefusal(world, unit->getTeamId(), refusal);
                }
            }
        }

        // A zone lasts for whole ticks: whoever stands in it is told before the tick is counted.
        void workOnZones(world::GameWorld& world, const CollisionSystem& collision, const std::vector<UnitPtr>& units) {
            const auto& registry = data::DataRegistry::global();
            std::vector<world::Zone> done;
            for (auto& zone : world.zones()) {
                const auto* ability = registry.ability(zone.ability);
                if (!ability || zone.ticksLeft <= 0) {
                    if (ability && ability->omenSeconds > 0.0f) done.push_back(zone);
                    zone.ticksLeft = -1;
                    continue;
                }
                --zone.ticksLeft;
                if (!ability->isZone) continue;
                for (const auto& unit : units) {
                    // Friends and enemies are those of the one who cast it, dead or not.
                    if (isAlive(*unit) && !unit->isInZone(zone.ability) &&
                        AbilitySystem::affects(world, *ability, zone.team, *unit, *unit) &&
                        isWithin(unit->getPosition(), zone.spot, zone.radius)) {
                        unit->enterZone(zone.ability);
                    }
                }
            }
            std::erase_if(world.zones(), [](const world::Zone& zone) { return zone.ticksLeft < 0; });
            for (const auto& zone : done) {
                const auto* ability = registry.ability(zone.ability);
                const auto caster = std::dynamic_pointer_cast<model::Unit>(world.resolve(zone.caster));
                std::vector<UnitPtr> reached;
                if (!units.empty()) {
                    reached = reachedFrom(world, units, *ability, zone.team, *units.front(), zone.spot, zone.radius);
                }
                strike(world, collision, *ability, caster.get(), zone.caster, reached, zone.spot);
                world::emitEffect(world, world::EffectType::ConstructionDust, zone.spot, zone.radius, 0.8f);
                world::emitSound(world, world::SoundCue::Hit, zone.spot, 80.0f);
            }
        }

        // ===== Casting without being told to =====

        // Whether the unit has any use for it, or it any harm to do there, right now.
        bool isWorthIt(const AbilityData& ability, const model::Unit& unit) {
            if (unit.hasEffect(ability.typeId) || unit.isInZone(ability.typeId)) return false;
            if (ability.stunSeconds > 0.0f && !unit.canBeStunned()) return false;
            if (ability.cleanses) return unit.needsCleansing();
            if (ability.effect.silences) {
                // Only those who could cast something themselves before it is over.
                const auto* theirs = unit.ability();
                return theirs && !unit.isSilenced() && unit.mp() >= theirs->mpCost &&
                       unit.cast().restTicks < ticksOf(ability.seconds);
            }
            if (ability.isHarmful()) return true;
            if (ability.heal > 0.0f) {
                return sim::Fixed::fromFloat(unit.getMaxHp()) - sim::Fixed::fromFloat(unit.getHp()) >= sim::Fixed::fromFloat(ability.heal);
            }
            if (ability.effect.healPerSecond > 0.0f) {
                return unit.getMaxHp() - unit.getHp() >= 2.0f * ability.effect.healPerSecond;
            }
            return unit.isInBattle();
        }

        // Another one of the player prepares the same for this unit already.
        bool isSpokenFor(const std::vector<UnitPtr>& units, const AbilityData& ability, const model::Unit& caster,
                         const model::Unit& unit) {
            return std::ranges::any_of(units, [&](const auto& other) {
                if (!other->isCasting() || other->abilityId() != ability.typeId || other->getTeamId() != caster.getTeamId()) {
                    return false;
                }
                if (ability.radius <= 0.0f) return other->cast().target == unit.entityId();
                const auto spot = ability.target == AbilityTarget::Self ? other->getPosition() : other->cast().spot;
                return isWithin(spot, unit.getPosition(), ability.radius);
            });
        }

        // Omens and zones of an earlier cast count too, or two of them would go for the same crowd.
        bool isUnderOmen(const world::GameWorld& world, const AbilityData& ability, const model::Unit& caster,
                         const model::Unit& unit) {
            return std::ranges::any_of(world.zones(), [&](const world::Zone& zone) {
                return zone.ability == ability.typeId && zone.team == caster.getTeamId() &&
                       isWithin(zone.spot, unit.getPosition(), zone.radius);
            });
        }

        std::optional<Aim> bestAim(const world::GameWorld& world, const std::vector<UnitPtr>& units,
                                   const AbilityData& ability, const model::Unit& caster, const int worthFrom) {
            if (ability.side == AbilitySide::Self) {
                return isWorthIt(ability, caster) ? std::optional(Aim { caster.getPosition() }) : std::nullopt;
            }
            std::vector<const model::Unit*> useful;
            const float reach = ability.target == AbilityTarget::Self ? ability.radius : ability.reach + ability.radius;
            for (const auto& unit : units) {
                if (isAlive(*unit) && isWithin(unit->getPosition(), caster.getPosition(), reach) &&
                    AbilitySystem::affects(world, ability, caster.getTeamId(), caster, *unit) &&
                    canSee(world, caster.getTeamId(), unit->getPosition()) && isWorthIt(ability, *unit) &&
                    !isSpokenFor(units, ability, caster, *unit) && !isUnderOmen(world, ability, caster, *unit)) {
                    useful.push_back(unit.get());
                }
            }
            if (ability.target == AbilityTarget::Self) {
                return static_cast<int>(useful.size()) >= worthFrom ? std::optional(Aim { caster.getPosition() }) : std::nullopt;
            }
            std::optional<Aim> best;
            if (ability.target == AbilityTarget::Unit) {
                // The strongest one, or for healing the one that has the smallest part of its HP left; of
                // equal ones the nearest.
                std::pair<sim::Fixed, sim::Fixed> bestRank;
                for (const auto* unit : useful) {
                    const auto most = sim::Fixed::fromFloat(unit->getMaxHp());
                    const std::pair rank { ability.heal > 0.0f ? sim::Fixed::fromFloat(unit->getHp()) / most : -most,
                                           apart(unit->getPosition(), caster.getPosition()) };
                    if (rank.second > sim::Fixed::fromFloat(ability.reach) || (best && rank >= bestRank)) continue;
                    bestRank = rank;
                    best = Aim { unit->getPosition(), unit->entityId() };
                }
                return best;
            }
            int most = worthFrom - 1;
            for (const auto* middle : useful) {
                const auto spot = middle->getPosition();
                if (!isWithin(spot, caster.getPosition(), ability.reach)) continue;
                const auto count = static_cast<int>(std::ranges::count_if(useful, [&](const auto* unit) {
                    return isWithin(unit->getPosition(), spot, ability.radius);
                }));
                if (count > most) {
                    most = count;
                    best = Aim { .spot = spot };
                }
            }
            return best;
        }

        void castByThemselves(world::GameWorld& world, const std::vector<UnitPtr>& units, const bool aiCasts) {
            const auto tick = static_cast<std::uint32_t>(world.currentTick());
            for (const auto& unit : units) {
                if ((tick + unit->entityId().index) % kLookEvery != 0 || !isAlive(*unit) || unit->isCasting()) continue;
                const auto* ability = unit->ability();
                if (!ability || AbilitySystem::casterRefusal(*unit).refused()) continue;
                const bool ofAi = aiCasts && world.isAiControlled(unit->getTeamId());
                const bool leftToIt = ability->canRunItself && unit->cast().runsItself;
                // One that is told to go somewhere, perhaps to get away, does not stop for it.
                if (!ofAi && (!leftToIt || unit->getAction() == model::ActionType::Move)) continue;
                if (const auto aim = bestAim(world, units, *ability, *unit, ofAi ? ability->worthFrom : kWorthForPlayer)) {
                    unit->beginCast(aim->spot, aim->target, true);
                }
            }
        }

        std::vector<UnitPtr> castersAmong(const SelectionSystem::SelectedList& own, const type::TypeId ability) {
            std::vector<UnitPtr> casters;
            for (const auto& weak : own) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(weak.lock());
                if (unit && isAlive(*unit) && ability.valid() && unit->abilityId() == ability) casters.push_back(std::move(unit));
            }
            return casters;
        }

        // Of several reasons the player is told the one that is nearest to being no reason any more.
        int distanceFromYes(const Reason reason) {
            switch (reason) {
                case Reason::NoTargetForAbility: return 0;
                case Reason::UnseenTarget:       return 1;
                case Reason::TooFarToCast:       return 2;
                case Reason::NotEnoughMp:        return 3;
                case Reason::AbilityRests:       return 4;
                default:                         return 5;
            }
        }

        bool isNearerToYes(const world::OrderRefusal& a, const world::OrderRefusal& b) {
            const auto rank = [](const world::OrderRefusal& one) {
                return std::tuple { distanceFromYes(one.reason), one.missingMp, one.waitSeconds };
            };
            return rank(a) < rank(b);
        }
    }

    bool AbilitySystem::affects(const world::GameWorld& world, const AbilityData& ability, const int casterTeam,
                                const model::Unit& caster, const model::Unit& other) {
        if (!isAlive(other)) return false;
        switch (ability.side) {
            case AbilitySide::Self:    return &other == &caster;
            case AbilitySide::Friends: if (!world.areAllies(casterTeam, other.getTeamId())) return false; break;
            case AbilitySide::Enemies: if (!world.areEnemies(casterTeam, other.getTeamId())) return false; break;
        }
        // Soldiers only, also those who were raised for a while.
        if (!other.countsAsArmy() && !other.has(data::UnitTag::Summoned)) return false;
        const auto tags = data::DataRegistry::global().unitOrDefault(other.typeId()).tags;
        if ((ability.onlyTags != 0 && (tags & ability.onlyTags) == 0) || (tags & ability.exceptTags) != 0) return false;
        if (ability.onlyGround && other.isFlying()) return false;
        if ((ability.heal > 0.0f || ability.effect.healPerSecond > 0.0f) && !other.canBeHealed()) return false;
        // What has to run its course does not begin anew. And nobody is stunned right after the last time.
        if (ability.target == AbilityTarget::Unit) {
            if (ability.locks() && other.hasEffect(ability.typeId)) return false;
            if (ability.stunSeconds > 0.0f && !other.canBeStunned()) return false;
            if (ability.heal > 0.0f && other.getHp() >= other.getMaxHp()) return false;
        }
        return true;
    }

    world::OrderRefusal AbilitySystem::casterRefusal(const model::Unit& caster) {
        const auto* ability = caster.ability();
        if (!ability || !caster.canAct()) return { .reason = Reason::CannotCastNow };
        if (caster.isSilenced()) return { .reason = Reason::Silenced };
        const auto& state = caster.cast();
        if (state.restTicks > 0) {
            return { .reason = Reason::AbilityRests,
                     .waitSeconds = (state.restTicks + sim::kLogicTickHz - 1) / sim::kLogicTickHz };
        }
        if (caster.mp() < ability->mpCost) {
            return { .reason = Reason::NotEnoughMp, .missingMp = ability->mpCost - caster.mp() };
        }
        return {};
    }

    world::OrderRefusal AbilitySystem::castersRefusal(const SelectionSystem::SelectedList& own, const type::TypeId ability) {
        world::OrderRefusal problem;
        for (const auto& caster : castersAmong(own, ability)) {
            const auto refusal = casterRefusal(*caster);
            if (!refusal.refused()) return {};
            if (!problem.refused() || isNearerToYes(refusal, problem)) problem = refusal;
        }
        return problem;
    }

    world::OrderRefusal AbilitySystem::refusalAt(const world::GameWorld& world, const model::Unit& caster,
                                                 const model::Vector2D& at) {
        const auto refusal = casterRefusal(caster);
        if (refusal.refused()) return refusal;
        const auto& ability = *caster.ability();
        return aimRefusal(world, ability, caster, aimAt(world, ability, caster, at));
    }

    void AbilitySystem::order(world::GameWorld& world, const SelectionSystem::SelectedList& own,
                              const type::TypeId id, const model::Vector2D& at) {
        const auto* ability = data::DataRegistry::global().ability(id);
        if (!ability) return;
        UnitPtr best;
        Aim bestAim;
        std::tuple<sim::Fixed, int, std::uint32_t> bestRank;
        world::OrderRefusal problem;
        int team = world.localPlayerId();
        for (const auto& caster : castersAmong(own, id)) {
            team = caster->getTeamId();
            // One that was told to is at it. One that began by itself gives way to the player.
            if (caster->isCasting() && !caster->cast().byItself) continue;
            const auto aim = aimAt(world, *ability, *caster, at);
            auto refusal = casterRefusal(*caster);
            if (!refusal.refused()) refusal = aimRefusal(world, *ability, *caster, aim);
            if (refusal.refused()) {
                if (!problem.refused() || isNearerToYes(refusal, problem)) problem = refusal;
                continue;
            }
            const auto distance = ability->target == AbilityTarget::Self ? sim::Fixed {} : apart(caster->getPosition(), at);
            const std::tuple rank { distance, -caster->cast().mpParts, caster->entityId().index };
            if (!best || rank < bestRank) {
                best = caster;
                bestAim = aim;
                bestRank = rank;
            }
        }
        if (best) {
            best->beginCast(bestAim.spot, bestAim.target, false);
            world::emitSound(world, world::SoundCue::AttackOrder, best->getPosition(), 60.0f);
        } else if (problem.refused()) {
            world::emitRefusal(world, team, problem);
        }
    }

    void AbilitySystem::leaveToUnits(const SelectionSystem::SelectedList& own, const type::TypeId id, const bool on) {
        const auto* ability = data::DataRegistry::global().ability(id);
        if (!ability || !ability->canRunItself) return;
        for (const auto& caster : castersAmong(own, id)) caster->setRunsItself(on);
    }

    void AbilitySystem::update(world::GameWorld& world, const CollisionSystem& collision, const bool aiCasts) {
        const auto units = livingUnits(world);
        for (const auto& unit : units) unit->leaveZones();
        workOnCasts(world, collision, units);
        workOnZones(world, collision, units);
        castByThemselves(world, units, aiCasts);
    }
}
