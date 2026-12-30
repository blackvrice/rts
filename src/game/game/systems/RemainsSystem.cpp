#include "game/game/systems/RemainsSystem.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using Units = std::vector<std::shared_ptr<model::Unit>>;
        using Buildings = std::vector<std::shared_ptr<model::Building>>;

        // Past a soldier who stands on them: two bodies and a little more.
        constexpr sim::Fixed kPickUpReach = sim::Fixed::fromInt(72);
        // From the wall of a building to where a cart stops.
        constexpr sim::Fixed kStopBefore = sim::Fixed::fromInt(48);
        // From the wall of a building that stores them. Units keep 52 from it on their way out.
        constexpr sim::Fixed kUnloadReach = sim::Fixed::fromInt(80);
        // One that summons takes some along when it is this near to such a building.
        constexpr sim::Fixed kTakeAlongReach = sim::Fixed::fromInt(160);
        // Carts leave alone what an armed enemy stands beside.
        constexpr float kGuardedRadius = 280.0f;
        // Until a cart tries again after a way that led nowhere.
        constexpr float kCartRestSeconds = 3.0f;
        // Fights are what a summoner's soldiers are for: an enemy has to be this near.
        constexpr float kFightRadius = 320.0f;
        // The query measures to the middle of a building; its wall can be nearer by this much.
        constexpr float kLargestHalfBody = 128.0f;

        const data::UnitStaticData& dataOf(const model::Unit& unit) {
            return data::DataRegistry::global().unitOrDefault(unit.typeId());
        }
        const data::BuildingStaticData& dataOf(const model::Building& building) {
            return data::DataRegistry::global().buildingOrDefault(building.typeId());
        }

        sim::Fixed between(const model::Vector2D& a, const model::Vector2D& b) {
            return (walk::toFixed(a) - walk::toFixed(b)).length();
        }

        int stored(const world::GameWorld& world, const int team) { return world.playerResources(team).remains; }

        void store(world::GameWorld& world, const int team, const int change) {
            auto resources = world.playerResources(team);
            resources.remains += change;
            world.setPlayerResources(team, resources);
        }

        void showDust(world::GameWorld& world, const model::Vector2D& at) {
            world::emitEffect(world, world::EffectType::ConstructionDust, at, 34.0f, 0.4f);
        }

        // The nearest wall of a building of its player that stores remains.
        std::shared_ptr<model::Building> storeNear(const Buildings& buildings, const model::Unit& unit) {
            std::shared_ptr<model::Building> best;
            sim::Fixed bestDistance;
            for (const auto& building : buildings) {
                if (building->getTeamId() != unit.getTeamId() || !dataOf(*building).storesRemains) continue;
                const auto distance = unit.distanceToBody(*building);
                if (!best || distance < bestDistance) {
                    best = building;
                    bestDistance = distance;
                }
            }
            return best;
        }

        // ── At home ──

        void collectAtHome(world::GameWorld& world, const Buildings& buildings) {
            for (const auto& slot : world.players()) {
                data::RemainsSourceData source {};
                for (const auto& building : buildings) {
                    const auto& data = dataOf(*building);
                    if (building->getTeamId() == slot.id && data.remainsEvery.any()) source = data.remainsEvery;
                }
                auto resources = world.playerResources(slot.id);
                if (!source.any() || resources.remains >= source.upTo) {
                    if (resources.remainsTicks == 0) continue;
                    resources.remainsTicks = 0;
                } else if (++resources.remainsTicks >= static_cast<int>(source.seconds * sim::kLogicTickHz)) {
                    resources.remainsTicks = 0;
                    ++resources.remains;
                }
                world.setPlayerResources(slot.id, resources);
            }
        }

        void hurryTraining(world::GameWorld& world, const Buildings& buildings) {
            for (const auto& building : buildings) {
                const auto& hurry = dataOf(*building).remainsHurry;
                if (hurry.any() && stored(world, building->getTeamId()) >= hurry.remains &&
                    building->hurryTraining(hurry.share)) {
                    store(world, building->getTeamId(), -hurry.remains);
                }
            }
        }

        // ── Summoning ──

        bool isInFight(const world::GameWorld& world, const model::Unit& unit) {
            const auto near = world::queryRadius(world, unit.getPosition(), kFightRadius + kLargestHalfBody);
            // What it raises only walks, so it is of no use against flyers.
            return std::ranges::any_of(near, [&](const auto& other) {
                return other && other->getAction() != model::ActionType::Dead && other->getTeamId() != model::TeamId::Neutral &&
                       world.areEnemies(unit.getTeamId(), other->getTeamId()) &&
                       other->movementDomain() == data::MovementDomain::Ground &&
                       unit.distanceToBody(*other) <= sim::Fixed::fromFloat(kFightRadius);
            });
        }

        void takeAlong(world::GameWorld& world, const Buildings& buildings, model::Unit& summoner) {
            if (summoner.grave().remains > 0 || stored(world, summoner.getTeamId()) == 0) return;
            const auto home = storeNear(buildings, summoner);
            if (!home || summoner.distanceToBody(*home) > kTakeAlongReach) return;
            store(world, summoner.getTeamId(), -1);
            summoner.setRemains(1);
        }

        // The nearest first. Those a cart is on its way to are as good as gone.
        const world::Remains* remainsToRaise(const world::GameWorld& world, const Units& units,
                                             const model::Unit& summoner, const float radius) {
            const world::Remains* best = nullptr;
            sim::Fixed bestDistance = sim::Fixed::fromFloat(radius);
            for (const auto& one : world.remains()) {
                const auto distance = between(one.position, summoner.getPosition());
                if (distance > bestDistance || (best && distance == bestDistance)) continue;
                if (std::ranges::any_of(units, [&](const auto& unit) { return unit->grave().claim == one.id; })) continue;
                best = &one;
                bestDistance = distance;
            }
            return best;
        }

        std::shared_ptr<model::Unit> raise(world::GameWorld& world, const Units& units, model::Unit& summoner) {
            const auto& skill = dataOf(summoner).summons;
            int own = 0, all = 0;
            for (const auto& unit : units) {
                if (unit->typeId() != skill.kind || unit->getTeamId() != summoner.getTeamId()) continue;
                ++all;
                own += unit->grave().summoner == summoner.entityId() ? 1 : 0;
            }
            if (own >= skill.mostEach || all >= skill.mostInAll || !isInFight(world, summoner)) return nullptr;

            const auto* one = remainsToRaise(world, units, summoner, skill.radius);
            if (!one && summoner.grave().remains == 0) return nullptr;
            const auto at = ProductionSystem::findFreeSpawnPosition(
                world, one ? one->position : summoner.getPosition(), false);
            if (!at) return nullptr;
            if (one) world.takeRemains(one->id);
            else summoner.setRemains(summoner.grave().remains - 1);

            auto raised = std::make_shared<model::Unit>(skill.kind);
            raised->setPosition(*at);
            raised->setTeamId(summoner.getTeamId());
            raised->beRaisedBy(summoner.entityId(), static_cast<int>(dataOf(*raised).lifeSeconds * sim::kLogicTickHz));
            world.addElement(raised);
            summoner.restSkill(skill.everySeconds);
            world::emitEffect(world, world::EffectType::Raising, *at, 48.0f, 0.6f);
            return raised;
        }

        // ── Carts ──

        bool isGuarded(const world::GameWorld& world, const int team, const model::Vector2D& at) {
            const auto near = world::queryRadius(world, at, kGuardedRadius);
            return std::ranges::any_of(near, [&](const auto& other) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(other);
                return unit && unit->isArmed() && !unit->canGather() && unit->getAction() != model::ActionType::Dead &&
                       world.areEnemies(team, unit->getTeamId());
            });
        }

        // Its player sees them, and it can be there before they are gone.
        bool isWorthTheWay(const world::GameWorld& world, const model::Unit& cart, const world::Remains& one) {
            const auto cell = world.gridTransform().worldToGrid(one.position);
            // Per tick first: the speed times all the ticks would not fit into Fixed.
            const auto step = sim::Fixed::fromFloat(cart.getMoveSpeed()) / sim::Fixed::fromInt(sim::kLogicTickHz);
            return between(one.position, cart.getPosition()) <= step * sim::Fixed::fromInt(one.ticksLeft) &&
                   world.fog(cart.getTeamId()).get(cell.x, cell.y) == map::FogOfWar::State::Visible &&
                   !isGuarded(world, cart.getTeamId(), one.position);
        }

        // Ends a claim that leads nowhere any more. A cart that has one still walks to it: an order to
        // go somewhere else has ended the claim (MovementSystem::enqueuePathRequest).
        void checkClaim(const world::GameWorld& world, MovementSystem& movement, model::Unit& cart) {
            if (cart.grave().claim == 0) return;
            if (!world.findRemains(cart.grave().claim)) {
                cart.claimRemains(0);
                // Whoever had them first: it does not walk on to an empty spot.
                if (cart.getAction() == model::ActionType::Move && !cart.hasQueuedOrders()) {
                    movement.cancelQueuedPath(cart);
                    cart.stop();
                }
                return;
            }
            if (cart.getAction() != model::ActionType::Move && cart.getAction() != model::ActionType::Idle) {
                cart.claimRemains(0);  // it was told to do something else
            } else if (cart.isWaitingForOrders()) {
                cart.claimRemains(0);  // there is no way to them
                cart.restSkill(kCartRestSeconds);
            }
        }

        void loadAndUnload(world::GameWorld& world, const Units& carts, const Buildings& buildings, model::Unit& cart) {
            const int team = cart.getTeamId();
            while (cart.grave().remains < dataOf(cart).hauls) {
                const auto found = std::ranges::find_if(world.remains(), [&](const auto& one) {
                    return between(one.position, cart.getPosition()) <= kPickUpReach &&
                           std::ranges::none_of(carts, [&](const auto& other) {
                               return other.get() != &cart && other->grave().claim == one.id;
                           });
                });
                if (found == world.remains().end()) break;
                const auto id = found->id;
                showDust(world, found->position);
                world.takeRemains(id);
                cart.setRemains(cart.grave().remains + 1);
            }
            if (cart.grave().remains == 0) return;
            const auto home = storeNear(buildings, cart);
            if (!home || cart.distanceToBody(*home) > kUnloadReach) return;
            const int room = data::DataRegistry::global().remainsRule().mostStored - stored(world, team);
            const int brought = std::min(room, cart.grave().remains);
            if (brought <= 0) return;
            store(world, team, brought);
            cart.setRemains(cart.grave().remains - brought);
            showDust(world, cart.getPosition());
        }

        // Free carts and remains nobody goes for, the nearest pair first. Of equal ones the older.
        void sendForRemains(world::GameWorld& world, MovementSystem& movement, const Units& units, Units& free) {
            std::vector<const world::Remains*> open;
            for (const auto& one : world.remains()) {
                const bool claimed = std::ranges::any_of(units, [&](const auto& unit) { return unit->grave().claim == one.id; });
                if (!claimed) open.push_back(&one);
            }
            struct Pair { std::size_t cart, one; sim::Fixed distance; };
            std::vector<Pair> pairs;
            for (std::size_t c = 0; c < free.size(); ++c) {
                if (free[c]->grave().remains >= dataOf(*free[c]).hauls) continue;
                for (std::size_t r = 0; r < open.size(); ++r) {
                    if (isWorthTheWay(world, *free[c], *open[r])) {
                        pairs.push_back({ c, r, between(open[r]->position, free[c]->getPosition()) });
                    }
                }
            }
            std::ranges::stable_sort(pairs, {}, &Pair::distance);
            for (const auto& [c, r, distance] : pairs) {
                if (!free[c] || !open[r]) continue;
                movement.issueMove(world, *free[c], open[r]->position);
                free[c]->claimRemains(open[r]->id);  // after the order: every order ends a claim
                free[c] = nullptr;
                open[r] = nullptr;
            }
            std::erase(free, nullptr);
        }

        void sendHome(world::GameWorld& world, MovementSystem& movement, const Buildings& buildings, model::Unit& cart) {
            if (cart.grave().remains == 0 ||
                stored(world, cart.getTeamId()) >= data::DataRegistry::global().remainsRule().mostStored) {
                return;
            }
            const auto home = storeNear(buildings, cart);
            if (!home) return;
            // To the side of the building that it comes from.
            const auto center = walk::toFixed(home->getPosition());
            const auto way = walk::toFixed(cart.getPosition()) - center;
            const auto length = way.length();
            if (length == sim::Fixed {}) return;
            const auto half = home->bodyHalfExtents();
            const auto out = std::max(half.x, half.y) + kStopBefore;
            movement.issueMove(world, cart, walk::toWorld(center + way * (out / length)));
            cart.restSkill(kCartRestSeconds);
        }
    }

    world::OrderRefusal RemainsSystem::laborerRefusal(const world::GameWorld& world, const model::Unit& caller) {
        const auto& how = dataOf(caller).gathering;
        if (!how.laborer.valid() || !caller.canAct()) return { .reason = world::RefusalReason::CannotCastNow };
        const auto there = std::ranges::count_if(world.getElements(), [&](const auto& element) {
            const auto* unit = dynamic_cast<const model::Unit*>(element.get());
            return unit && unit->typeId() == how.laborer && unit->getTeamId() == caller.getTeamId() &&
                   unit->getAction() != model::ActionType::Dead;
        });
        if (there >= how.mostLaborers) return { .reason = world::RefusalReason::EnoughLaborers, .most = how.mostLaborers };
        if (stored(world, caller.getTeamId()) < how.laborerRemains) return { .reason = world::RefusalReason::NoRemains };
        return {};
    }

    world::OrderRefusal RemainsSystem::callLaborer(world::GameWorld& world, model::Unit& caller, const EconomySystem& economy) {
        if (const auto refusal = laborerRefusal(world, caller); refusal.refused()) return refusal;
        const auto& how = dataOf(caller).gathering;
        const auto at = ProductionSystem::findFreeSpawnPosition(world, caller.getPosition(), false);
        if (!at) return { .reason = world::RefusalReason::NoRoomToDescend };
        store(world, caller.getTeamId(), -how.laborerRemains);
        auto laborer = std::make_shared<model::Unit>(how.laborer);
        laborer->setPosition(*at);
        laborer->setTeamId(caller.getTeamId());
        laborer->beRaisedBy(caller.entityId(), static_cast<int>(dataOf(*laborer).lifeSeconds * sim::kLogicTickHz));
        world.addElement(laborer);
        world::emitEffect(world, world::EffectType::Raising, *at, 48.0f, 0.6f);
        // What its caller is at, or the gold around it. Its time is short, so it does not wait for an order.
        const bool atWork = caller.getAction() == model::ActionType::Gather;
        const auto type = atWork ? caller.targetGatherType() : model::ResourceNode::ResourceType::Gold;
        const auto node = atWork ? std::dynamic_pointer_cast<model::ResourceNode>(world.resolve(caller.targetResourceId())) : nullptr;
        if (!node || !economy.gatherAt(world, *laborer, *node)) economy.gatherNear(world, *laborer, type, *at);
        return {};
    }

    void RemainsSystem::orderLaborer(world::GameWorld& world, const SelectionSystem::SelectedList& own, const EconomySystem& economy) {
        world::OrderRefusal refusal;
        for (const auto& weak : own) {
            const auto caller = std::dynamic_pointer_cast<model::Unit>(weak.lock());
            if (!caller || !dataOf(*caller).gathering.laborer.valid()) continue;
            refusal = callLaborer(world, *caller, economy);
            if (!refusal.refused()) return;
        }
        if (refusal.refused()) world::emitRefusal(world, world.localPlayerId(), refusal);
    }

    void RemainsSystem::update(world::GameWorld& world, MovementSystem& movement) {
        world.ageRemains();
        Units units, carts, summoners;
        Buildings buildings;
        for (const auto& element : world.getElements()) {
            if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                unit->spendLife();
                if (unit->getAction() != model::ActionType::Dead) units.push_back(std::move(unit));
            } else if (auto building = std::dynamic_pointer_cast<model::Building>(element);
                       building && building->isComplete() && building->getAction() != model::ActionType::Dead) {
                const auto& data = dataOf(*building);
                if (data.storesRemains || data.remainsEvery.any() || data.remainsHurry.any()) {
                    buildings.push_back(std::move(building));
                }
            }
        }
        // In the order of their ids, which is the same after loading a game.
        const auto byId = [](const auto& one) { return one->entityId().index; };
        std::ranges::sort(units, {}, byId);
        std::ranges::sort(buildings, {}, byId);
        for (const auto& unit : units) {
            if (dataOf(*unit).hauls > 0) carts.push_back(unit);
            if (dataOf(*unit).summons.any()) summoners.push_back(unit);
        }

        collectAtHome(world, buildings);
        hurryTraining(world, buildings);
        for (const auto& summoner : summoners) {
            takeAlong(world, buildings, *summoner);
            if (!summoner->isSkillReady() || summoner->isStunned()) continue;
            if (auto raised = raise(world, units, *summoner)) units.push_back(std::move(raised));
        }

        Units free;
        for (const auto& cart : carts) {
            loadAndUnload(world, carts, buildings, *cart);
            checkClaim(world, movement, *cart);
            if (cart->grave().claim == 0 && cart->isWaitingForOrders() && !cart->hasQueuedOrders() && cart->isSkillReady()) {
                free.push_back(cart);
            }
        }
        if (free.empty()) return;
        sendForRemains(world, movement, units, free);
        for (const auto& cart : free) sendHome(world, movement, buildings, *cart);
    }
}
