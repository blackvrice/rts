// Unit: gathering, bringing goods home and building.
#include <algorithm>
#include <cmath>
#include <optional>

#include <core/data/AbilityData.hpp>
#include <core/data/DataRegistry.hpp>
#include <core/model/Building.hpp>
#include <core/model/Unit.hpp>
#include <core/sim/Fixed.hpp>
#include <core/sim/SimClock.hpp>
#include <core/world/GridTransform.hpp>

#include "UnitParts.hpp"

namespace rts::core::model {
    void Unit::gather(IGameElement* resource) {
        gather(dynamic_cast<ResourceNode*>(resource), nullptr);
    }

    namespace {
        // Rounded up, or a time that these steps fill exactly would take one more of them.
        float shareOfTick(const float dt, const int percent) {
            const auto raw = static_cast<std::int64_t>(sim::Fixed::fromFloat(dt).raw()) * percent;
            return sim::Fixed::fromRaw(static_cast<std::int32_t>((raw + 99) / 100)).toFloat();
        }
    }

    void Unit::gather(ResourceNode* resource, Building* dropOff) {
        if (!takesOrders()) return;

        m_attackRetargetRequested = false;
        // Its tools stay warm when it goes on at the same resource.
        const int worked = resource && gatherState().targetResourceId == resource->entityId() ? gatherState().workedTicks : 0;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        if (!canGather() ||
            !resource ||
            !dropOff ||
            resource->isDepleted() ||
            !resource->isOpenTo(getTeamId()) ||
            dropOff->getAction() == ActionType::Dead) {
            m_action = ActionType::Idle;
            m_animationAction = ActionType::Idle;
            return;
        }

        m_action = ActionType::Gather;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
        m_gridPath.clear();
        mutableGather() = GatherComponent {
            .targetResourceId = resource->entityId(),
            .targetDropOffId = dropOff->entityId(),
            .carryingType = resource->type(),
            .carryingAmount = 0,
            .maxCarryAmount = resource->gatherAmountPerTrip(),
            .gatherProgressSeconds = 0.0f,
            .phase = resource->reserveGatherSlot(*this) ? GatherPhase::MoveToResource : GatherPhase::WaitForSlot,
            .deliveryReady = false,
            .workedTicks = worked
        };
        m_moveTarget = resource->getPosition();
        m_finalTargetWorld = m_moveTarget;
    }

    void Unit::updateWork(const float dt, const world::GridTransform& tf) {
        if (isOccupied()) return;
        if (m_action == ActionType::Gather) {
            updateGather(dt, &tf);
        } else if (m_action == ActionType::Build) {
            updateBuild(dt, &tf);
        } else if (m_action == ActionType::Train) {
            walkToConversion(dt, &tf);
        }
    }

    namespace {
        WorkArea workAreaOf(const IGameElement& target, const float reach) {
            return { toFixed(target.getPosition()), target.bodyHalfExtents(), sim::Fixed::fromFloat(reach) };
        }
    }

    std::optional<WorkArea> Unit::workAhead() const {
        const IGameElement* target = nullptr;
        float reach = 0.0f;
        if (m_action == ActionType::Build) {
            target = resolveBuilding(buildState().targetSiteId);
            reach = kBuildReach;
        } else if (m_action == ActionType::Train && m_conversion && !m_conversion->training) {
            target = resolveBuilding(m_conversion->building);
            reach = kBuildReach;
        } else if (isWaitingToGather() ||
                   (m_action == ActionType::Gather && gatherState().phase == GatherPhase::MoveToResource)) {
            target = resolveResource(gatherState().targetResourceId);
            reach = kGatherReach;
        } else if (isReturningCargo()) {
            target = resolveBuilding(gatherState().targetDropOffId);
            reach = kDropOffReach;
        }
        return target ? std::optional(workAreaOf(*target, reach)) : std::nullopt;
    }

    bool Unit::isWalkingToSite() const {
        const bool toConvert = m_action == ActionType::Train && m_conversion && !m_conversion->training;
        if (m_action != ActionType::Build && !toConvert) {
            return false;
        }
        if (hasWorkRoute()) {
            return true;
        }
        // At work it still has the site ahead of it. It stops up to half a unit short.
        const auto job = workAhead();
        const auto at = toFixed(m_position);
        return job && (job->stopFrom(at) - at).length() > sim::Fixed::fromInt(1);
    }

    bool Unit::isReturningCargo() const noexcept {
        return m_action == ActionType::Gather && gatherState().phase == GatherPhase::MoveToDropOff;
    }

    bool Unit::hasWorkRoute() const noexcept {
        return (m_action == ActionType::Gather || m_action == ActionType::Build || m_action == ActionType::Train) &&
               !m_gridPath.empty();
    }

    void Unit::setWorkRoute(const path::Path& cells) {
        m_gridPath.assign(cells.begin(), cells.end());
    }

    void Unit::clearWorkRoute() noexcept {
        m_gridPath.clear();
    }

    bool Unit::walkToWork(const IGameElement& target, const float reach, const float dt,
                          const world::GridTransform* tf) {
        if (workAreaOf(target, reach).isTouching(toFixed(m_position))) {
            m_gridPath.clear();
            return true;
        }
        if (tf && !m_gridPath.empty()) {
            walkRoute(dt, *tf);
            return false;
        }
        return moveToward(target.getPosition(), reach, dt);
    }

    void Unit::endWork() {
        clearGatherState(true);
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
    }

    void Unit::updateGather(const float dt, const world::GridTransform* tf) {
        // Redirect phases are handled by GameLogicManager each tick
        if (gatherState().phase == GatherPhase::NeedNewResource ||
            gatherState().phase == GatherPhase::NeedNewDropOff) {
            return;
        }

        auto* resource = resolveResource(gatherState().targetResourceId);
        auto* dropOff = resolveBuilding(gatherState().targetDropOffId);
        // The resource handle is only required while heading to or mining it; a
        // worker already carrying ore keeps delivering even if the node depleted.
        const bool needsResource =
            gatherState().phase == GatherPhase::MoveToResource ||
            gatherState().phase == GatherPhase::Gathering ||
            gatherState().phase == GatherPhase::WaitForSlot;
        if (!canGather()) {
            endWork();
            return;
        }
        if (needsResource && (!resource || resource->isDepleted())) {
            mutableGather().phase = GatherPhase::NeedNewResource;
            m_animationAction = ActionType::Idle;
            return;
        }

        if (!dropOff || dropOff->getAction() == ActionType::Dead) {
            if (gatherState().carryingAmount > 0) {
                mutableGather().phase = GatherPhase::NeedNewDropOff;
                mutableGather().targetDropOffId = ecs::InvalidEntityId;
            } else {
                // Starts over from its resource, for another building.
                mutableGather().phase = GatherPhase::NeedNewResource;
            }
            return;
        }

        // The building that gave access to it fell. An empty one is up to EconomySystem.
        if (needsResource && !resource->isOpenTo(getTeamId())) {
            endWork();
            return;
        }

        switch (gatherState().phase) {
            case GatherPhase::WaitForSlot:
                if (resource->reserveGatherSlot(*this)) {
                    mutableGather().phase = GatherPhase::MoveToResource;
                }
                m_animationAction = walkToWork(*resource, kGatherReach, dt, tf)
                    ? ActionType::Idle : ActionType::Move;
                break;

            case GatherPhase::MoveToResource:
                if (!resource->hasGatherReservation(*this) &&
                    !resource->reserveGatherSlot(*this)) {
                    mutableGather().phase = GatherPhase::NeedNewResource;
                    return;
                }

                m_animationAction = ActionType::Move;
                if (walkToWork(*resource, kGatherReach, dt, tf)) {
                    mutableGather().phase = GatherPhase::Gathering;
                    mutableGather().gatherProgressSeconds = 0.0f;
                    m_animationAction = ActionType::Attack;
                }
                break;

            case GatherPhase::Gathering: {
                m_animationAction = ActionType::Attack;
                const auto& how = core::data::DataRegistry::global().unitOrDefault(m_typeId).gathering;
                if (how.keepsTime()) ++mutableGather().workedTicks;
                const int percent = gatherPercent(*resource);
                mutableGather().gatherProgressSeconds += percent == 100 ? dt : shareOfTick(dt, percent);
                if (gatherState().gatherProgressSeconds <
                    (how.transmits() ? how.transmitSeconds : resource->gatherDurationSeconds())) {
                    break;
                }
                if (how.transmits()) {
                    const auto load = resource->draw(how.takes, how.gives);
                    if (load.given <= 0 && load.lost <= 0) {
                        endWork();
                        return;
                    }
                    spill(resource->type(), load.lost);
                    // It keeps its place. EconomySystem pays in this tick, as for what others carry home.
                    mutableGather().carryingType = resource->type();
                    mutableGather().carryingAmount = load.given;
                    mutableGather().gatherProgressSeconds = 0.0f;
                    if (load.given > 0) {
                        mutableGather().phase = GatherPhase::DropResource;
                        mutableGather().deliveryReady = true;
                    }
                    break;
                }

                int gatheredAmount = 0;
                if (!resource->tryGather(gatheredAmount) || gatheredAmount <= 0) {
                    endWork();
                    return;
                }

                resource->releaseGatherSlot(*this);
                mutableGather().carryingType = resource->type();
                mutableGather().carryingAmount = std::min(
                    gatheredAmount,
                    gatherState().maxCarryAmount
                );
                mutableGather().phase = GatherPhase::MoveToDropOff;
                mutableGather().gatherProgressSeconds = 0.0f;
                m_animationAction = ActionType::Move;
                m_moveTarget = dropOff->getPosition();
                m_finalTargetWorld = m_moveTarget;
                break;
            }

            case GatherPhase::MoveToDropOff:
                m_animationAction = ActionType::Move;
                if (walkToWork(*dropOff, kDropOffReach, dt, tf)) {
                    mutableGather().phase = GatherPhase::DropResource;
                    mutableGather().deliveryReady = true;
                    m_animationAction = ActionType::Idle;
                }
                break;

            case GatherPhase::DropResource:
                m_animationAction = ActionType::Idle;
                break;

            case GatherPhase::None:
                endWork();
                break;
        }
    }

    bool Unit::moveToward(const Vector2D& target, float stopDistance, float dt) {
        Vector2D delta{ target.x - m_position.x, target.y - m_position.y };
        const float distSq = delta.x * delta.x + delta.y * delta.y;
        const float stopDistanceSq = stopDistance * stopDistance;
        if (distSq <= stopDistanceSq) {
            return true;
        }

        const float dist = std::sqrt(distSq);
        if (dist <= 0.0f) {
            return true;
        }

        const Vector2D dir{ delta.x / dist, delta.y / dist };
        const float advance = std::min(getMoveSpeed() * dt, std::max(0.0f, dist - stopDistance));
        if (advance <= 0.0f) {
            return true;
        }

        m_position.x += dir.x * advance;
        m_position.y += dir.y * advance;
        return (dist - advance) <= stopDistance + 0.5f;
    }

    void Unit::clearGatherState(bool releaseReservation) {
        if (releaseReservation) {
            if (auto* resource = resolveResource(gatherState().targetResourceId)) {
                resource->releaseGatherSlot(*this);
            }
        }

        // 컴포넌트가 없으면 지울 것도 없다. 여기서 만들면 "유무 = 능력"이 깨진다 —
        // clearGatherState 는 전사의 이동/공격 전환에서도 불린다.
        if (m_gather) {
            spill(m_gather->carryingType, m_gather->carryingAmount);
            *m_gather = GatherComponent {};
        }
        // The route led to the job. Callers that start a walk of their own set theirs later.
        m_gridPath.clear();
        // Every action-transition entry point clears gather state, so cancelling an
        // in-progress build order here keeps the two worker jobs mutually exclusive.
        // buildAt() reassigns the build target after its own clearGatherState() call.
        clearBuildTarget();
    }

    void Unit::buildAt(Building* site) {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        if (!canBuild() || !site || !site->needsWork()) {
            clearBuildTarget();
            m_action = ActionType::Idle;
            m_animationAction = ActionType::Idle;
            return;
        }

        mutableBuild().targetSiteId = site->entityId();
        m_action = ActionType::Build;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
        m_gridPath.clear();
        m_moveTarget = site->getPosition();
        m_finalTargetWorld = m_moveTarget;
    }

    void Unit::updateBuild(const float dt, const world::GridTransform* tf) {
        auto* site = resolveBuilding(buildState().targetSiteId);
        if (!canBuild() || !site || !site->needsWork()) {
            endWork();
            return;
        }

        m_animationAction = ActionType::Move;
        if (walkToWork(*site, kBuildReach, dt, tf)) {
            // In range: pour work into the site. Construction completes inside
            // advanceConstruction once accumulated progress reaches build time.
            // Repairs have to be paid for, so ConstructionSystem does them.
            m_animationAction = ActionType::Attack;
            if (site->advanceConstruction(dt)) {
                endWork();
            }
        }
    }

    bool Unit::isAtBuildTarget() const noexcept {
        return m_action == ActionType::Build && m_animationAction == ActionType::Attack;
    }

    bool Unit::isNeedingResourceRedirect() const noexcept {
        return m_action == ActionType::Gather &&
               gatherState().phase == GatherPhase::NeedNewResource;
    }

    bool Unit::isNeedingDropOffRedirect() const noexcept {
        return m_action == ActionType::Gather &&
               gatherState().phase == GatherPhase::NeedNewDropOff;
    }

    bool Unit::isWaitingToGather() const noexcept {
        return m_action == ActionType::Gather &&
               gatherState().phase == GatherPhase::WaitForSlot;
    }

    ResourceNode::ResourceType Unit::targetGatherType() const noexcept {
        return gatherState().carryingType;
    }

    ecs::EntityId Unit::targetResourceId() const noexcept {
        return gatherState().targetResourceId;
    }

    void Unit::setNextResource(const ResourceNode& resource) {
        if (isReturningCargo()) {
            if (gatherState().targetResourceId != resource.entityId()) mutableGather().workedTicks = 0;
            mutableGather().targetResourceId = resource.entityId();
        }
    }

    bool Unit::isInCrewOf(const ecs::EntityId resource) const noexcept {
        const auto& state = gatherState();
        return m_action == ActionType::Gather && state.targetResourceId == resource && state.workedTicks > 0 &&
               state.phase != GatherPhase::WaitForSlot && state.phase != GatherPhase::NeedNewResource;
    }

    bool Unit::isWarmedUp() const {
        const auto& how = core::data::DataRegistry::global().unitOrDefault(m_typeId).gathering;
        return how.warmUpSeconds > 0.0f &&
               gatherState().workedTicks >= sim::ticksIn(how.warmUpSeconds);
    }

    int Unit::gatherPercent(const ResourceNode& resource) const {
        const auto& how = core::data::DataRegistry::global().unitOrDefault(m_typeId).gathering;
        int percent = isWarmedUp() ? how.warmPercent : 100;
        if (how.worksInCrew()) {
            const int crew = std::max(1, resource.crewOf(getTeamId()));
            const auto last = how.crewPercent.size() - 1;
            const auto step = crew >= resource.maxGatherers() ? last : std::min(last, static_cast<std::size_t>(crew - 1));
            percent = percent * how.crewPercent[step] / 100;
        }
        return percent;
    }

    void Unit::spill(const ResourceNode::ResourceType type, const int amount) {
        if (amount <= 0) return;
        // Of both kinds within one tick only the last one is known: it would take two orders.
        if (m_spilled && m_spilled->type == type) m_spilled->amount += amount;
        else m_spilled = ResourceDelivery { type, amount };
    }

    void Unit::redirectToDropOff(Building* newDropOff) {
        if (!newDropOff || (gatherState().phase != GatherPhase::NeedNewDropOff && !isReturningCargo())) return;
        clearWorkRoute();
        mutableGather().targetDropOffId = newDropOff->entityId();
        mutableGather().phase = GatherPhase::MoveToDropOff;
        m_moveTarget = newDropOff->getPosition();
        m_finalTargetWorld = m_moveTarget;
        m_animationAction = ActionType::Move;
    }
}
