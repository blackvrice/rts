#include "game/game/systems/RiftSystem.hpp"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        constexpr std::uint32_t kRiftColor = 0xE0507AFFu;

        const data::BuildingStaticData& dataOf(const model::Building& building) {
            return data::DataRegistry::global().buildingOrDefault(building.typeId());
        }

        int ticksOf(const float seconds) { return static_cast<int>(seconds * sim::kLogicTickHz); }

        int foodOf(const type::TypeId kind) { return data::DataRegistry::global().unitOrDefault(kind).foodCost; }

        bool stands(const model::Building* building) {
            return building && building->isComplete() && building->getAction() != model::ActionType::Dead;
        }

        // The oldest pacts wait in front, so those that did not come go back there in their order.
        void waitAgain(world::Pacts& pacts, const std::vector<type::TypeId>& kinds) {
            pacts.waiting.insert(pacts.waiting.begin(), kinds.begin(), kinds.end());
        }

        void callOff(world::Pacts& pacts, const data::DescentData& rule) {
            waitAgain(pacts, std::exchange(pacts.coming, {}));
            pacts.gate = ecs::InvalidEntityId;
            pacts.omenTicks = 0;
            pacts.gateRest = ticksOf(rule.retrySeconds);
        }

        // The first throne of each player calls them in: a second one is no second way out.
        void callInOne(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy,
                       const int team, world::Pacts& pacts) {
            std::shared_ptr<model::Building> throne;
            for (const auto& element : world.getElements()) {
                auto building = std::dynamic_pointer_cast<model::Building>(element);
                if (building && building->getTeamId() == team && stands(building.get()) &&
                    dataOf(*building).deliversEvery > 0.0f) {
                    throne = std::move(building);
                    break;
                }
            }
            if (!throne || pacts.held || pacts.waiting.empty()) {
                pacts.throneTicks = 0;
                return;
            }
            const int whole = ticksOf(dataOf(*throne).deliversEvery);
            pacts.throneTicks = std::min(pacts.throneTicks + 1, whole);
            if (pacts.throneTicks < whole ||
                !ProductionSystem::comeOut(world, movement, economy, *throne, pacts.waiting.front())) {
                return;  // or there is no room around it yet
            }
            pacts.waiting.erase(pacts.waiting.begin());
            pacts.throneTicks = 0;
        }

        void comeDown(world::GameWorld& world, const int team, world::Pacts& pacts, const data::DescentData& rule) {
            std::vector<type::TypeId> left;
            bool came = false;
            for (const auto kind : pacts.coming) {
                auto unit = std::make_shared<model::Unit>(kind);
                const auto at = ProductionSystem::findFreeSpawnPosition(world, pacts.spot, unit->isFlying());
                if (!at) {
                    left.push_back(kind);
                    continue;
                }
                unit->setPosition(*at);
                unit->setTeamId(team);
                unit->arrive();
                world.addElement(unit);
                world.recordTrained(team);
                world::emitEffect(world, world::EffectType::Heal, *at, 54.0f, 0.6f, kRiftColor);
                came = true;
            }
            pacts.coming.clear();
            pacts.gate = ecs::InvalidEntityId;
            waitAgain(pacts, left);
            pacts.gateRest = ticksOf(came ? rule.restSeconds : rule.retrySeconds);
            if (came) world::emitSound(world, world::SoundCue::ProductionComplete, pacts.spot, 70.0f, team);
        }

        void workOnDescent(world::GameWorld& world, const int team, world::Pacts& pacts) {
            const auto gate = std::dynamic_pointer_cast<model::Building>(world.resolve(pacts.gate));
            if (!gate || !stands(gate.get())) {
                // The kind of gate is gone with it, and there is only one kind that a race builds.
                data::DescentData rule {};
                const auto& registry = data::DataRegistry::global();
                for (const auto id : registry.raceOrDefault(world.player(team)->race).buildings) {
                    if (registry.buildingOrDefault(id).descent.any()) rule = registry.buildingOrDefault(id).descent;
                }
                callOff(pacts, rule);
            } else if (--pacts.omenTicks <= 0) {
                comeDown(world, team, pacts, dataOf(*gate).descent);
            }
        }

        // What some of them bring along, a moment after they came.
        void fulfilOmen(world::GameWorld& world, const model::Unit& unit) {
            const auto& data = data::DataRegistry::global().unitOrDefault(unit.typeId());
            const auto& omen = data.arrival;
            const auto center = walk::toFixed(unit.arrival().spot);
            const auto reach = sim::Fixed::fromFloat(omen.radius);
            for (const auto& element : world.getElements()) {
                const auto victim = std::dynamic_pointer_cast<model::IGameElement>(element);
                if (!victim || victim->getAction() == model::ActionType::Dead ||
                    victim->movementDomain() != data::MovementDomain::Ground ||
                    !world.areEnemies(unit.getTeamId(), victim->getTeamId())) {
                    continue;
                }
                const auto nearest = sim::clampToRect(center, walk::toFixed(victim->getPosition()), victim->bodyHalfExtents());
                if ((nearest - center).length() > reach) continue;
                if (auto* other = dynamic_cast<model::Unit*>(victim.get()); other && omen.slowShare > 0.0f) {
                    other->beSlowed(omen.slowShare, omen.slowSeconds);
                }
                if (omen.damage > 0.0f) {
                    const bool building = dynamic_cast<const model::Building*>(victim.get()) != nullptr;
                    victim->sufferDamage(omen.damage * (building ? omen.buildingShare : 1.0f) *
                                           data::damageMultiplier(data.weaponType, victim->armorType()), nullptr, { .skill = true });
                    victim->noticeShot(unit.entityId());
                }
            }
            world::emitEffect(world, world::EffectType::ConstructionDust, unit.arrival().spot, omen.radius, 0.8f);
        }

        std::vector<std::shared_ptr<model::Building>> gatesAmong(const SelectionSystem::SelectedList& own) {
            std::vector<std::shared_ptr<model::Building>> gates;
            for (const auto& weak : own) {
                auto building = std::dynamic_pointer_cast<model::Building>(weak.lock());
                if (building && building->getAction() != model::ActionType::Dead && dataOf(*building).descent.any()) {
                    gates.push_back(std::move(building));
                }
            }
            return gates;
        }
    }

    void RiftSystem::update(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy) {
        std::vector<std::shared_ptr<model::Unit>> omens;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->getAction() != model::ActionType::Dead && unit->omenFulfilled()) omens.push_back(std::move(unit));
        }
        for (const auto& unit : omens) fulfilOmen(world, *unit);

        for (const auto& slot : world.players()) {
            if (!world.pacts(slot.id).any()) continue;
            // Taken out for the work on it: whoever comes out changes the world.
            auto pacts = world.pacts(slot.id);
            pacts.gateRest = std::max(0, pacts.gateRest - 1);
            if (!pacts.coming.empty()) workOnDescent(world, slot.id, pacts);
            callInOne(world, movement, economy, slot.id, pacts);
            world.pacts(slot.id) = std::move(pacts);
        }
    }

    world::OrderRefusal RiftSystem::descendRefusal(
        const world::GameWorld& world, const model::Building& gate, const model::Vector2D& at) {
        using Reason = world::RefusalReason;
        if (!gate.isComplete()) return { .reason = Reason::UnderConstruction };
        const auto& pacts = world.pacts(gate.getTeamId());
        if (!pacts.coming.empty()) return { .reason = Reason::GateIsOpen };
        if (pacts.gateRest > 0) return { .reason = Reason::GateRests };
        if (pacts.waiting.empty()) return { .reason = Reason::NoPacts };
        if ((walk::toFixed(at) - walk::toFixed(gate.getPosition())).length() > sim::Fixed::fromFloat(dataOf(gate).descent.reach)) {
            return { .reason = Reason::TooFarFromGate };
        }
        const auto cell = world.gridTransform().worldToGrid(at);
        if (world.fog(gate.getTeamId()).get(cell.x, cell.y) != map::FogOfWar::State::Visible) {
            return { .reason = Reason::UnseenGround };
        }
        if (!world.gridQuery().inBounds(cell) || world.gridQuery().isBlockedStatic(cell)) {
            return { .reason = Reason::NoRoomToDescend };
        }
        return {};
    }

    void RiftSystem::open(world::GameWorld& world, const model::Building& gate, const model::Vector2D& at) {
        const auto& rule = dataOf(gate).descent;
        auto& pacts = world.pacts(gate.getTeamId());
        // In the order they wait. One that is too big for what is left does not keep back the others.
        int food = rule.food;
        std::vector<type::TypeId> left;
        for (const auto kind : pacts.waiting) {
            const bool fits = foodOf(kind) <= food;
            if (fits) food -= foodOf(kind);
            (fits ? pacts.coming : left).push_back(kind);
        }
        pacts.waiting = std::move(left);
        pacts.gate = gate.entityId();
        pacts.spot = at;
        pacts.omenTicks = ticksOf(rule.omenSeconds);
        pacts.throneTicks = 0;
    }

    void RiftSystem::descend(
        world::GameWorld& world, const SelectionSystem::SelectedList& own, const model::Vector2D& at) {
        std::shared_ptr<model::Building> best;
        world::OrderRefusal problem;
        const auto target = walk::toFixed(at);
        sim::Fixed bestDistance;
        for (const auto& gate : gatesAmong(own)) {
            const auto refusal = descendRefusal(world, *gate, at);
            const auto distance = (walk::toFixed(gate->getPosition()) - target).length();
            if (refusal.refused()) {
                if (!problem.refused()) problem = refusal;
            } else if (!best || distance < bestDistance ||
                       (distance == bestDistance && gate->entityId().index < best->entityId().index)) {
                best = gate;
                bestDistance = distance;
            }
        }
        if (best) {
            open(world, *best, at);
            world::emitSound(world, world::SoundCue::AttackOrder, at, 60.0f);
        } else if (problem.refused()) {
            world::emitRefusal(world, own.empty() ? world.localPlayerId() : gatesAmong(own).front()->getTeamId(), problem);
        }
    }

    bool RiftSystem::cancel(world::GameWorld& world, const SelectionSystem::SelectedList& own) {
        for (const auto& gate : gatesAmong(own)) {
            auto& pacts = world.pacts(gate->getTeamId());
            if (pacts.coming.empty() || pacts.gate != gate->entityId()) continue;
            callOff(pacts, dataOf(*gate).descent);
            return true;
        }
        return false;
    }
}
