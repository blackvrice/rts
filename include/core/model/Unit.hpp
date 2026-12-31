//
// Created by black on 26. 1. 4..
//

#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "IGameElement.hpp"
#include "ResourceNode.hpp"
#include "core/data/AbilityData.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/model/AttackSwing.hpp"
#include "core/model/WorkArea.hpp"
#include "core/model/components/BuildComponent.hpp"
#include "core/model/components/GatherComponent.hpp"
#include "core/path/GridTypes.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::world {
    struct GridTransform;
}

namespace rts::core::model {
    class Building;

    enum class OrderType {
        Move,
        Attack,
        AttackMove,
        Patrol,
        Gather,
        Build,
        Ability
    };

    struct UnitOrder {
        OrderType type { OrderType::Move };
        ecs::EntityId targetEntityId { ecs::InvalidEntityId };
        Vector2D targetPosition {};
        int abilityId { -1 };
        // Nothing sets this: a build order names its site by targetEntityId. It is part of
        // worldHash and of saved games, so it goes only when those change anyway.
        int buildingTypeId { -1 };
    };

    class Unit : public IGameElement{
    public:
        explicit Unit();
        explicit Unit(::rts::UnitType unitType);
        // 문자열 id 로 만든다. 모르는 id 면 유효하지 않은 유닛이 아니라
        // 기본 스탯으로 떨어진다 — 생성 실패를 여기서 처리할 수 없기 때문이다.
        // 호출 전에 DataRegistry::unit(TypeId) 로 확인하십시오.
        explicit Unit(type::TypeId typeId);
        explicit Unit(const core::data::UnitStaticData& staticData);

        struct ResourceDelivery {
            ResourceNode::ResourceType type;
            int amount { 0 };
        };

        // GatherPhase 는 GatherComponent 와 함께 옮겼다. 저장/복원 코드가
        // Unit::GatherPhase 로 참조하므로 별칭을 남겨 둔다.
        using GatherPhase = ::rts::core::model::GatherPhase;

        enum class AttackPhase {
            Ready,
            PreCast,
            Cooldown
        };

        // An idle unit away from its post.
        struct SteppedAside {
            sim::FixedVec2 post;
            int ticks { 0 };  // to stay away; negative on the way back
        };

        // On its way to become another kind of unit, or in training for it.
        struct Conversion {
            type::TypeId target {};
            ecs::EntityId building { ecs::InvalidEntityId };
            float progress { 0.0f };  // seconds of training
            bool training { false };  // has a place in the building; before that it walks or waits
        };

        // Two of them become one, or one of them parts in two (FusionSystem). Both stand still for it.
        struct Reshaping {
            type::TypeId target {};  // invalid: it parts
            ecs::EntityId partner { ecs::InvalidEntityId };
            int ticksLeft { 0 };
        };

        // What one has to do with remains (RemainsSystem).
        struct GraveState {
            int remains { 0 };        // carries that many
            std::uint32_t claim { 0 };  // id of those it is on its way to; 0 without any
            ecs::EntityId summoner { ecs::InvalidEntityId };  // who raised it
            int ticksLeft { 0 };      // of its life, for one that was raised
        };

        // What is left of its first moments, for one that came out of a rift (ArrivalData).
        struct ArrivalState {
            int ticksLeft { 0 };
            int omenTicks { 0 };   // until something happens where it came out
            Vector2D spot {};      // that place
            bool fresh { false };  // has not struck yet
            float dashLeft { 0.0f };

            bool any() const noexcept { return ticksLeft > 0 || omenTicks > 0 || fresh; }
        };

        // A player who sees the unit even in the fog, and for how long yet.
        struct Reveal {
            int team { TeamId::Neutral };
            int ticks { 0 };
        };

        // What the skills of a unit remember from tick to tick (see trackSkills).
        struct SkillState {
            int stillTicks { 0 };       // since it last walked, up to a limit
            int cooldownTicks { 0 };    // until it can charge or reveal again
            sim::FixedVec2 lastSpot {};
            sim::FixedVec2 runFrom {};  // where the present straight run (or turn) began
            sim::Fixed run {};          // way walked since then
            sim::FixedVec2 facing {};   // length 1, or 0 before it ever turned anywhere
            std::vector<Reveal> reveals;  // at most one of each player, in the order they came
            int calmTicks { 0 };        // since it was hurt last, up to a limit
            int recoveryTicks { 0 };    // since it last got HP back by itself
            // The building its last blow fell on; invalid after a blow on anything else.
            ecs::EntityId struckBuilding { ecs::InvalidEntityId };
            int hits { 0 };        // since the last one that did something special
            int hasteTicks { 0 };  // how long it still runs faster after a shot
            bool settling { false };  // sets itself up and stays for it (UnitStaticData::foldSeconds)
            int foldTicks { 0 };      // still packs up
            int healTicks { 0 };   // since a zone or an effect last gave it HP, as long as one does
            int repairedHp { 0 };  // paid for only in part so far (RepairSystem)
        };

        // The trace a player's hunters left on it: their mark, or once they have used it up the
        // time in which they cannot leave another one.
        struct HuntMark {
            int team { TeamId::Neutral };
            type::TypeId huntsAs {};  // who left it; invalid while it is immune
            int ticks { 0 };
        };

        // The light that a fairy of this player put on it.
        struct Light {
            int team { TeamId::Neutral };
            int ticks { 0 };
        };

        // What enemies did to it that goes on for a while. Becoming another kind does not end it.
        struct Afflictions {
            std::vector<HuntMark> marks;  // at most one of each player, in the order they came
            int poisonTicks { 0 };
            int poisonBeat { 0 };         // since it last took damage from it
            float poisonPerSecond { 0.0f };
            int slowTicks { 0 };
            float slowShare { 0.0f };
            int stunTicks { 0 };          // counts the time after it too, in which nothing stuns it
            std::vector<Light> lights;    // at most one of each player, in the order they came
            int cutTicks { 0 };
            float cutShare { 0.0f };      // of its range
            int burnTicks { 0 };
            int burnBeat { 0 };
            float burnPerSecond { 0.0f };
        };

        // Something an ability put on it (AbilitySystem). At most one of each ability.
        struct Effect {
            type::TypeId ability {};
            int ticks { 0 };
            float shield { 0.0f };  // HP that it still keeps off
            int idle { 0 };         // so many of the last ticks it only locks (AbilityData::idleSeconds)

            bool isHarmful() const;
        };

        // Its own ability. One that is a part of a fusion keeps this for the time after it.
        struct CastState {
            int mpParts { 0 };  // AbilityData::kPartsPerMp of them are one MP
            int restTicks { 0 };
            // While it prepares: where, or on whom. 0 ticks when it does not.
            int windupTicks { 0 };
            Vector2D spot {};
            ecs::EntityId target { ecs::InvalidEntityId };
            bool byItself { false };    // nobody told it to
            bool runsItself { false };  // its player leaves the ability to it

            bool any() const noexcept { return mpParts != 0 || restTicks != 0 || windupTicks != 0 || runsItself; }
        };

        struct RuntimeState {
            ActionType action { ActionType::Idle };
            ActionType animationAction { ActionType::Idle };
            Vector2D moveTarget {};
            Vector2D finalTargetWorld {};
            Vector2D attackMoveTarget {};
            Vector2D patrolStart {};
            Vector2D patrolEnd {};
            Vector2D patrolDestination {};
            ecs::EntityId attackTargetId { ecs::InvalidEntityId };
            ecs::EntityId buildTargetId { ecs::InvalidEntityId };
            bool attackMoveActive { false };
            bool patrolActive { false };
            bool patrolHeadingToEnd { true };
            bool attackRetargetRequested { false };
            std::vector<UnitOrder> orderQueue;
            ResourceNode::ResourceType carryingType {};
            int carryingAmount { 0 };
            int maxCarryAmount { 10 };
            float gatherProgressSeconds { 0.0f };
            GatherPhase gatherPhase { GatherPhase::None };
            bool deliveryReady { false };
            int workedTicks { 0 };
            ecs::EntityId targetResourceId { ecs::InvalidEntityId };
            ecs::EntityId targetDropOffId { ecs::InvalidEntityId };
            AttackPhase attackPhase { AttackPhase::Ready };
            float attackTimer { 0.0f };
            // Jam detection for moving units (see trackMoveProgress).
            sim::FixedVec2 progressAnchor {};
            int blockedTicks { 0 };
            sim::FixedVec2 lingerAnchor {};
            int lingerTicks { 0 };
            std::optional<SteppedAside> aside;
            // Remaining path waypoints (next first). Saves before v4 lack them;
            // such units resume without a path, as they used to.
            std::vector<path::GridPos> gridPath;
            std::optional<Conversion> conversion;
            SkillState skills;
            Afflictions afflictions;
            std::optional<Reshaping> reshaping;
            int reshapeRest { 0 };
            GraveState grave;
            ArrivalState arrival;
            CastState cast;
            std::vector<Effect> effects;
        };

        ActionType getAction() const override;
        ActionType getAnimationAction() const;
        // The blow this unit is striking; empty while it does not fight. Only the view reads it.
        std::optional<AttackSwing> swing() const;
        // Data-driven render key such as "move.mana" or "gather.pickaxe";
        // UnitViewModel prefixes this with unit.<set>.<team>. before lookup.
        std::string spriteActionKey() const;

        void moveTo(const Vector2D &target) override;

        void attack(IGameElement *target) override;

        void tick(float dt) override;

        void updateMove(float dt);

        void updateMove(float dt, const world::GridTransform& tf);

        // Call once per tick after collision has settled this unit's position. A
        // move that stops getting anywhere close to its destination (the spot is
        // taken, or walled in by a crowd) counts as arrived, so the unit turns Idle
        // instead of pushing forever. Jams far from the destination keep trying.
        // Attackers walking up to their target are tracked too (see needsAttackRoute).
        void trackMoveProgress();
        // The move gets nowhere: the unit stands still, or sways back and forth between
        // two ways that are both taken. Too far away to count as arrived, it goes on until
        // MovementSystem finds that a crowd fills the whole way to its spot.
        bool isMoveJammed() const noexcept;
        // Ends the move here; the unit goes on with its patrol or its queued orders.
        void settle() { finishMove(); }
        int lingerTicks() const noexcept { return m_lingerTicks; }
        bool isTraveling() const noexcept;
        // Where the path leads: the first waypoint that is not right in front of the unit, or the
        // destination. The next one alone may point sideways, on the way back onto the path.
        Vector2D wayAhead(const world::GridTransform& tf) const;
        // Drops the nearest waypoints when `isClear(from, to)` accepts the straight way to a later
        // one. A unit that had to leave its path then goes on instead of back.
        void skipWaypoints(const world::GridTransform& tf,
                           const std::function<bool(const sim::FixedVec2&, const sim::FixedVec2&)>& isClear);

        // An idle unit makes room for a friend walking by (see GiveWay) and then goes back to
        // the place it stood on, its post. It counts as idle all the while.
        bool isAwayFromPost() const noexcept { return m_action == ActionType::Idle && m_aside.has_value(); }
        bool isMakingRoom() const noexcept { return isAwayFromPost() && m_aside->ticks > 0; }
        // Only while isAwayFromPost().
        const sim::FixedVec2& post() const { return m_aside->post; }
        // Leaves the post, or stays away from it a little longer.
        void leavePost();
        void stepTo(const Vector2D& spot, float dt);
        void returnToPost(float dt);
        // The place it stands on becomes its post.
        void settleHere();

        // Near enough to a taken spot: about the radius of a 50-unit crowd standing on it.
        static constexpr sim::Fixed kArrivalRadius = sim::Fixed::fromInt(256);

        void updateAttack(float dt);
        // Same, but first follows an attack route when the unit has one.
        void updateAttack(float dt, const world::GridTransform& tf);

        IGameElement* attackTarget() const;  // null when there is none or it is gone
        // The building this unit is under orders to attack; null for any other target.
        Building* attackedBuilding() const;
        // It walks, but stays about where it is.
        bool makesNoHeadway() const noexcept;
        // The walk up to a building is stuck, usually behind the units already hitting
        // it, or an attack route is jammed. MovementSystem answers with a (new) route.
        bool needsAttackRoute() const;
        bool hasAttackRoute() const noexcept;
        // Walk `cells` to `spot`, keeping the attack order and its target.
        void setAttackRoute(const path::Path& cells, const Vector2D& spot);
        void clearAttackRoute();
        // The target has walked away since the route was made.
        bool isAttackRouteOutdated() const;
        // Lets go of the target as if it had died: attack-move and patrol go on, a
        // direct order looks for another target nearby.
        void endAttack();

        // One tick of gathering or building. Follows a work route when the unit has one.
        void updateWork(float dt, const world::GridTransform& tf);
        // Where a worker is heading to gather, drop off or build; nullopt when it is not
        // on its way to any of these.
        std::optional<WorkArea> workAhead() const;
        bool isReturningCargo() const noexcept;
        // A builder that is not at its site yet, or a unit on its way to the building that converts it.
        bool isWalkingToSite() const;
        bool hasWorkRoute() const noexcept;
        path::GridPos nextWorkRouteCell() const { return m_gridPath.front(); }
        // Walk `cells` first, then straight on to the job.
        void setWorkRoute(const path::Path& cells);
        void clearWorkRoute() noexcept;

        // Distance from this unit's center to a building's footprint rectangle, or to
        // another unit's center.
        sim::Fixed distanceToBody(const IGameElement& target) const;
        // Weapon range is measured to the edge of the target's body.
        bool isInWeaponRange(const IGameElement& target) const;
        // Strikes from where it stands instead of walking up to the target: it is in weapon range,
        // or left it during the wind-up and will still be hit.
        bool fightsInPlace(const IGameElement& target) const;
        // How close to that edge a chase walks before it stops to attack.
        sim::Fixed chaseStopDistance(const IGameElement& target) const;

        // Turns on the attacker only when free to: a unit told to move, gather or build carries
        // on, or no unit could ever retreat. One that gets nowhere fights first and moves on
        // afterwards.
        void takeDamage(float amount, IGameElement *attacker) override { sufferDamage(amount, attacker, {}); }
        void sufferDamage(float amount, IGameElement* attacker, const core::data::HitKind& hit) override;

        // Healing is an attack on a wounded friend that gives HP back: it chases, swings and
        // recovers in the same way, so the target is the attack target too.
        bool canHeal() const noexcept { return m_healAmount > 0.f || canRepair(); }
        // Those who repair do it for machines only, and all others for anything but machines.
        bool canRepair() const noexcept { return m_repair.any(); }
        const core::data::RepairData& repair() const noexcept { return m_repair; }
        // Whether its work landed on a machine in this tick. RepairSystem takes it in the same tick
        // and gives the HP, since somebody has to pay for them.
        bool takeRepairStroke() noexcept { return std::exchange(m_repairStroke, false); }
        // HP that were given back so far and not yet paid for in full.
        int repairedHp() const noexcept { return m_skills.repairedHp; }
        void setRepairedHp(const int hp) noexcept { m_skills.repairedHp = hp; }
        // Near a building that flying machines are repaired at. AuraSystem sets it anew in every tick.
        void setAtDock(const bool value) noexcept { m_atDock = value; }
        bool isAtDock() const noexcept { return m_atDock; }
        // A friend that lost HP and that it can do something for. Nobody heals itself.
        bool canHealTarget(const IGameElement* target) const;
        // The attack target is a friend.
        bool isHealing() const;
        // May turn to someone else now: not in the middle of a swing, nor while it recovers.
        bool isBetweenSwings() const noexcept { return m_attackPhase == AttackPhase::Ready; }
        // Turns to a wounded friend. An attack-move, a patrol or the attack it leaves goes on afterwards.
        void healEngage(IGameElement* target);
        // Own and allied units.
        bool isFriend(const Unit& other) const;

        // ===== Becoming another kind of unit (ConversionSystem) =====
        // It stays on the map as what it is and takes no other orders until it is done.
        bool isConverting() const noexcept { return m_conversion.has_value(); }
        // It stays what it is, and the building gives it HP back.
        bool isRestoring() const noexcept { return m_conversion && m_conversion->target == m_typeId; }
        const std::optional<Conversion>& conversion() const noexcept { return m_conversion; }
        void beginConversion(type::TypeId target, const Building& building);
        // Stands at the building and waits for a place.
        bool isAtConversion() const noexcept { return m_conversion && m_animationAction == ActionType::Idle; }
        void startTraining() { m_conversion->training = true; }
        // Returns the seconds it has been trained for.
        float advanceTraining(const float dt) { return m_conversion->progress += dt; }
        void startTrainingAgain() { m_conversion->progress = 0.0f; }
        // Drops it and stands idle, as it was before.
        void endConversion();
        // There is no way to the building. Read and answered in the same tick.
        void loseWayToConversion() noexcept { m_wayLost = true; }
        bool hasLostWay() const noexcept { return m_wayLost; }
        // Turns into another kind: the same unit with the same share of its HP.
        void becomeKind(const core::data::UnitStaticData& kind);

        // ===== Becoming one with another unit, and parting again (FusionSystem) =====
        bool isReshaping() const noexcept { return m_reshaping.has_value(); }
        const std::optional<Reshaping>& reshaping() const noexcept { return m_reshaping; }
        // Free to begin, and long enough after the last time.
        // It has begun to set itself up and can do nothing else before that is done.
        bool isSettling() const noexcept { return m_skills.settling; }
        // Stands so firmly that nobody pushes it aside or stuns it.
        bool isSteady() const noexcept { return m_brace.steady && hasStoodFor(m_brace.stillSeconds); }
        bool canReshape() const noexcept { return takesOrders() && !isOccupied() && m_reshapeRest == 0; }
        void beginReshaping(const Reshaping& change);
        // Returns the ticks that are left.
        int advanceReshaping() { return --m_reshaping->ticksLeft; }
        // Drops it and stands idle, as it was before.
        void endReshaping();
        // Takes in the other one, with its HP and whatever enemies did to it. The other one is gone,
        // but it did not die.
        void fuseWith(Unit& other, const core::data::UnitStaticData& kind, int restTicks);
        // Becomes the first of the two kinds it is made of with `hp` of its HP. The second one has the
        // rest; it still has to be put into the world.
        std::shared_ptr<Unit> split(float hp, int restTicks);
        bool isAbsorbed() const noexcept { return m_absorbed; }

        // ===== Skills =====
        // Long enough on one spot; walking starts it over, being pushed does not.
        bool hasStoodFor(float seconds) const noexcept;
        // Nearer to its body than the weapon can hit.
        bool isTooClose(const IGameElement& target) const;
        bool prefersAir() const noexcept { return m_prefersAir; }
        // It ran straight ahead far enough for a harder blow.
        bool isCharging() const;
        void loseCharge();
        // The skill that has to rest between two uses.
        bool isSkillReady() const noexcept { return m_skills.cooldownTicks == 0; }
        void restSkill(float seconds);
        const core::data::LightData& light() const noexcept { return m_light; }
        const core::data::BurstData& burst() const noexcept { return m_burst; }
        const core::data::ShieldWallData& shieldWall() const noexcept { return m_shieldWall; }
        // Set anew in every tick by AuraSystem, like the attack bonus.
        void setInShieldWall(const bool value) noexcept { m_inShieldWall = value; }
        bool isInShieldWall() const noexcept { return m_inShieldWall; }
        float shieldedDamage(float amount, core::data::WeaponType weapon, const Vector2D& from) const override;
        void reveal(int toTeam, float seconds);
        const std::vector<Reveal>& reveals() const noexcept { return m_skills.reveals; }
        bool isRevealedTo(int team) const noexcept;
        bool has(const core::data::UnitTag tag) const noexcept {
            return (m_tags & static_cast<unsigned char>(tag)) != 0;
        }

        // ===== Remains (RemainsSystem) =====
        const GraveState& grave() const noexcept { return m_grave; }
        void setRemains(const int count) noexcept { m_grave.remains = count; }
        void claimRemains(const std::uint32_t id) noexcept { m_grave.claim = id; }
        void beRaisedBy(const ecs::EntityId summoner, const int ticks) noexcept {
            m_grave.summoner = summoner;
            m_grave.ticksLeft = ticks;
        }
        // Counts down the life of one that was raised. It is gone at the end of it.
        void spendLife();
        // Flesh and blood that fights: what leaves remains.
        bool isLivingSoldier() const noexcept {
            return has(core::data::UnitTag::Living) && !has(core::data::UnitTag::Summoned) && !canGather();
        }
        bool leavesRemains() const noexcept { return isLivingSoldier() && !isFlying(); }
        const core::data::DrainData& drain() const noexcept { return m_drain; }
        // One that fights, for however long: neither a worker nor a cart.
        bool isFighter() const noexcept {
            return (m_countsAsArmy || has(core::data::UnitTag::Summoned)) && !canGather();
        }
        // It took so many HP from fighters with one blow, all of them together.
        void drinkFrom(sim::Fixed lostHp);
        // Every way to give HP back to a unit ends here, so that those who cannot be healed never are.
        // Returns how much it was. setHp is for making units and for loading them.
        float heal(float amount);
        bool canBeHealed() const noexcept { return m_canBeHealed; }
        const core::data::ScentData& scent() const noexcept { return m_scent; }
        // Remains are near. AuraSystem sets it anew in every tick.
        void setNearRemains(const bool value) noexcept { m_nearRemains = value; }

        // ===== Rifts (RiftSystem) =====
        // It comes out here now. Before it is put into the world.
        void arrive();
        const ArrivalState& arrival() const noexcept { return m_arrival; }
        // True in the tick in which it happens.
        bool omenFulfilled() noexcept { return m_arrival.omenTicks > 0 && --m_arrival.omenTicks == 0; }
        const core::data::NearGateData& nearGate() const noexcept { return m_nearGate; }
        // Armor a gate beside it gives. AuraSystem sets it anew in every tick.
        void setGateArmor(const float armor) noexcept { m_gateArmor = armor; }

        // ===== Abilities that cost MP (AbilitySystem) =====
        // Null for one without any.
        // With what its player has researched.
        const core::data::AbilityData* ability() const;
        type::TypeId abilityId() const noexcept { return m_ability; }
        const CastState& cast() const noexcept { return m_cast; }
        // Whole ones.
        int mp() const noexcept { return m_cast.mpParts / core::data::AbilityData::kPartsPerMp; }
        void setMp(const int points) noexcept { m_cast.mpParts = points * core::data::AbilityData::kPartsPerMp; }
        void setRunsItself(const bool on) noexcept { m_cast.runsItself = on; }
        // Prepares it: stands still and strikes nobody for that time, and then goes on with its orders.
        bool isCasting() const noexcept { return m_cast.windupTicks > 0; }
        void beginCast(const Vector2D& spot, ecs::EntityId target, bool byItself);
        // Returns the ticks that are left.
        int advanceCast() noexcept { return --m_cast.windupTicks; }
        // Costs nothing.
        void callOffCast() noexcept { m_cast.windupTicks = 0; }
        void payForCast();
        // Free to cast, whatever its MP.
        bool canAct() const noexcept { return takesOrders() && !isStunned(); }

        const std::vector<Effect>& effects() const noexcept { return m_effects; }
        bool hasEffect(type::TypeId ability) const noexcept;
        void receive(const core::data::AbilityData& ability);
        // The zones it stands in. AbilitySystem sets them anew in every tick.
        void leaveZones() noexcept { m_zones.clear(); }
        void enterZone(const type::TypeId ability) { m_zones.push_back(ability); }
        bool isInZone(const type::TypeId ability) const noexcept { return std::ranges::contains(m_zones, ability); }
        // Takes off what the abilities of enemies put on it, slowness and numbness from their blows too.
        void cleanse();
        bool needsCleansing() const;
        bool isSilenced() const { return anyEffect(&core::data::EffectData::silences); }
        bool isRooted() const { return anyEffect(&core::data::EffectData::roots); }
        bool isDisarmed() const { return anyEffect(&core::data::EffectData::disarms); }
        // Cannot be refitted: something it was given has to run its course first.
        bool isLockedByEffect() const;
        float shield() const noexcept;
        // Fights now, or lost HP a moment ago.
        bool isInBattle() const;
        void beStunned(float seconds);
        // Neither stunned now nor safe from it.
        bool canBeStunned() const noexcept { return m_afflictions.stunTicks == 0 && !isSteady(); }

        // ===== What enemies did to it =====
        // The hunters of this player have marked it and may use that.
        bool isMarkedBy(int team) const noexcept;
        // They have used it, so for a while they cannot mark it again.
        bool wasHuntedBy(int team) const noexcept;
        bool isPoisoned() const noexcept { return m_afflictions.poisonTicks > 0; }
        bool isBurning() const noexcept { return m_afflictions.burnTicks > 0; }
        void burn(const core::data::PoisonData& fire);
        bool isSlowed() const noexcept { return m_afflictions.slowTicks > 0; }
        // Neither walks nor strikes.
        bool isStunned() const noexcept { return m_afflictions.stunTicks > kStunGuardTicks; }
        // The light of this player's fairies is on it.
        bool isLitBy(int team) const noexcept;
        void beLit(int team, float seconds);
        const std::vector<Light>& lights() const noexcept { return m_afflictions.lights; }
        // Its range is shorter. Only shooters suffer from that, siege weapons aside.
        bool isCutShort() const noexcept { return m_afflictions.cutTicks > 0; }
        bool canBeCutShort() const noexcept { return isRanged() && m_weaponType != core::data::WeaponType::Siege; }
        void beCutShort(float share, float seconds);
        void beSlowed(float share, float seconds);
        const std::vector<HuntMark>& huntMarks() const noexcept { return m_afflictions.marks; }
        type::TypeId huntsAs() const noexcept { return m_huntsAs; }
        // What the place it is at gives back to it. AuraSystem sets it anew in every tick.
        void setRest(const core::data::RecoveryData& rest) noexcept { m_rest = rest; }

        const core::data::AuraData& aura() const noexcept { return m_aura; }
        // What the auras around it add to each hit. AuraSystem sets it anew in every tick, so it
        // is no part of a save or of the WorldHash.
        void setAttackBonus(const float bonus) noexcept { m_attackBonus = bonus; }
        float attackBonus() const noexcept { return m_attackBonus; }
        // What the research of its player does for it, whole percent of its own values. ResearchSystem sets it
        // anew in every tick, so it is neither saved nor part of the hash.
        struct Improvements {
            int damagePercent { 0 };
            int takenPercent { 0 };  // less
            int speedPercent { 0 };
            std::shared_ptr<const core::data::AbilityData> ability {};  // null: as in the data
        };
        void improve(Improvements by) { m_improvements = std::move(by); }
        const Improvements& improvements() const noexcept { return m_improvements; }
        // The part of its damage that comes from research.
        float researchedDamage() const;
        // The part of pierce damage they keep off, set in the same way.
        void setPierceCut(const float cut) noexcept { m_pierceCut = cut; }
        float pierceCut() const noexcept { return m_pierceCut; }
        bool isUnarmed() const noexcept { return attackDamage <= 0.f; }
        // Who shot this unit in the current tick. CombatSystem reads it and forgets it in the
        // same tick, so it is never part of a save or the WorldHash.
        void noticeShot(const ecs::EntityId shooter) override { m_shotBy = shooter; }
        ecs::EntityId shotBy() const noexcept { return m_shotBy; }
        void forgetShot() noexcept { m_shotBy = ecs::InvalidEntityId; }

        float getHp() const;
        // Restores HP (clamped to [0, maxHp]); used by save/load.
        void setHp(float hp) { m_hp = hp < 0.f ? 0.f : (hp > m_maxHp ? m_maxHp : hp); }

        float getMaxHp() const;
        float getAttackDamage() const;
        float getAttackRange() const;
        float getAttackCooldown() const;
        // With everything that makes it faster or slower at the moment.
        float getMoveSpeed() const;
        float getArmor() const;
        float getSightRange() const noexcept;
        // Distance at which the unit notices enemies by itself; never less than its weapon range.
        float getAcquisitionRange() const noexcept;
        float getCollisionRadius() const noexcept;
        float getBuildTimeSeconds() const noexcept;
        core::data::WeaponType getWeaponType() const noexcept;
        core::data::ArmorType getArmorType() const noexcept;
        core::data::ArmorType armorType() const override { return m_armorType; }
        core::data::MovementDomain movementDomain() const override { return m_domain; }
        // Flyers pass over water, walls, buildings and everything that walks (docs/17 chapter 2.2).
        bool isFlying() const noexcept { return m_domain == core::data::MovementDomain::Air; }
        bool attacksAir() const noexcept { return m_attacksAir; }
        // Some only help others and hurt nobody.
        bool isArmed() const noexcept { return m_attacksGround || m_attacksAir; }
        float attackHitRadius() const noexcept override { return m_collisionRadius; }
        // 공격 가능 대상 판정: 살아있는 적(다른 팀, 중립 자원 제외)이며
        // 이 유닛의 지상/공중 공격 능력이 대상 레이어를 커버할 때만 true.
        bool canAttackTarget(const IGameElement* target) const;
        // 이 유닛의 타입 id. 유닛의 종류를 말하는 유일한 값이며, 해시·저장·전송에 그대로
        // 쓴다 (docs/03-DETERMINISM.md H2). 데이터에만 있는 유닛에는 enum 값이 없다.
        type::TypeId typeId() const noexcept { return m_typeId; }
        // 능력 질의 — 타입이 아니라 데이터가 정한다. docs/13-ROLE-SURVEY.md
        // 채집 능력은 이제 플래그가 아니라 컴포넌트의 존재 여부다.
        // 컴포넌트의 유무 = 능력의 유무 (docs/12-ROADMAP.md Phase 1.5).
        bool canGather() const noexcept { return m_gather.has_value(); }
        bool canBuild() const noexcept { return m_build.has_value(); }
        bool autoAcquiresTargets() const noexcept { return m_autoAcquiresTargets; }
        bool countsAsArmy() const noexcept { return m_countsAsArmy; }
        bool hasResourceDeliveryReady() const noexcept;
        bool isNeedingResourceRedirect() const noexcept;
        bool isNeedingDropOffRedirect() const noexcept;
        // Sent to a resource whose slots are all taken; takes the first one that opens.
        bool isWaitingToGather() const noexcept;
        // Has no order that fighting would interrupt; attack-move and patrol go on afterwards.
        bool isFreeToFight() const noexcept;
        bool isAttackMoveActive() const noexcept;
        bool isAttackMoveSearching() const noexcept;
        bool needsAttackMoveResume() const noexcept;
        bool isHoldingPosition() const noexcept;
        bool isPatrolActive() const noexcept;
        bool isPatrolSearching() const noexcept;
        bool needsPatrolResume() const noexcept;
        bool needsAttackRetarget() const noexcept;
        void clearAttackRetarget() noexcept;
        const Vector2D& attackMoveTarget() const noexcept;
        const Vector2D& patrolDestination() const noexcept;
        ResourceNode::ResourceType targetGatherType() const noexcept;
        ecs::EntityId targetResourceId() const noexcept;
        // The site it works on or walks to while its action is Build.
        ecs::EntityId buildSiteId() const noexcept { return buildState().targetSiteId; }
        // Where a worker with cargo goes after it has brought that home.
        void setNextResource(const ResourceNode& resource);
        // Brings the cargo to another building, on the way as well as when the old one is gone.
        void redirectToDropOff(Building* newDropOff);
        void attackMoveEngage(IGameElement* target);
        void holdEngage(IGameElement* target);
        void patrolEngage(IGameElement* target);
        std::optional<ResourceDelivery> takeReadyResourceDelivery();
        // What came out of a resource and never got home since the last call: cargo it lost or left
        // behind, and what was lost on the way of a transmission. For the record of the match only.
        std::optional<ResourceDelivery> takeSpilledResource() noexcept { return std::exchange(m_spilled, std::nullopt); }
        // Is one of those who work at that resource: at it, or on the way between it and home.
        bool isInCrewOf(ecs::EntityId resource) const noexcept;
        bool isWarmedUp() const;
        std::string displayName() const override;

        void update() override;
        const GameState& state() const override;
        Vector2D getPosition() const override;
        void setPosition(const Vector2D&) override;
        void idle() override;
        void stop() override;
        void holdPosition() override;
        void patrol(const Vector2D& a, const Vector2D& b) override;
        void attackMove(const Vector2D& target) override;
        void gather(IGameElement*) override;
        // Waits at the resource for its turn when every slot there is taken.
        void gather(ResourceNode* resource, Building* dropOff);
        void build(int, const Vector2D&) override {}
        // Sends this worker to finish a construction site, or to repair a finished building.
        void buildAt(Building* site);
        // The building of that order, or InvalidEntityId.
        ecs::EntityId buildTargetId() const noexcept { return buildState().targetSiteId; }
        // Has arrived there and swings its hammer.
        bool isAtBuildTarget() const noexcept;
        void cast(int, const Vector2D&) override {}
        void setSelected(bool selected) override;

        int getTeamId() const override;
        void setTeamId(int teamId) override;
        void setEntityResolver(std::function<IGameElement*(ecs::EntityId)> resolver) override;
        void setProjectileSpawner(ProjectileSpawner spawner) override;
        void setRelationQuery(RelationQuery query) override { m_areEnemies = std::move(query); }

        void setPath(path::Path p);
        void setMoveTargetWithPath(const std::vector<path::GridPos>& gridPath,
                                   const Vector2D& finalWorldTarget);
        void setAttackMoveTargetWithPath(const std::vector<path::GridPos>& gridPath,
                                         const Vector2D& finalWorldTarget);
        void setPatrolRouteWithPath(const std::vector<path::GridPos>& gridPath,
                                    const Vector2D& finalWorldTarget,
                                    const Vector2D& from,
                                    const Vector2D& to);
        void setPatrolTargetWithPath(const std::vector<path::GridPos>& gridPath,
                                     const Vector2D& finalWorldTarget);
        const Vector2D& finalTargetWorld() const noexcept;
        // Id of the request MovementSystem still has to find a way for, 0 without one. Only a
        // few get theirs per tick, so a unit with a new order may stand idle for a moment.
        std::uint64_t pathRequest() const noexcept { return m_pathRequest; }
        void setPathRequest(const std::uint64_t id) noexcept { m_pathRequest = id; }
        // Idle, and not only because the way for its new order is still to be found.
        bool isWaitingForOrders() const noexcept { return m_action == ActionType::Idle && m_pathRequest == 0; }
        void enqueueOrder(const UnitOrder& order);
        void clearOrderQueue();
        bool hasQueuedOrders() const noexcept;
        std::optional<UnitOrder> popNextOrder();
        RuntimeState runtimeState() const;
        void restoreRuntimeState(const RuntimeState& state);

    protected:
        float sufferBlow(const core::data::Blow& blow, int team) override;

    private:
        // 읽기 — 컴포넌트가 없으면 "빈 기본값"을 돌려준다.
        //
        // 이 기본값은 바꾸면 안 된다. GameWorld::worldHash() 는 채집할 수 없는
        // 유닛에 대해서도 채집 필드 8개를 먹는다 (전사의 maxCarryAmount 도 10이다).
        // 여기서 0 을 돌려주면 아무도 채집하지 않은 상태에서 해시가 바뀐다.
        const GatherComponent& gatherState() const noexcept {
            static const GatherComponent kEmpty {};
            return m_gather ? *m_gather : kEmpty;
        }
        // 쓰기 — 이름을 따로 둔다. gatherState() 를 오버로드로 두면 비-const
        // 함수 안의 *읽기*까지 비-const 판을 타서, 읽었다는 이유만으로 컴포넌트가
        // 생긴다. 그러면 "유무 = 능력"이 조용히 깨진다.
        // 정상 경로에서는 applyStaticData 가 이미 만들어 두었으므로 아래 생성은
        // 방어적이다.
        GatherComponent& mutableGather() {
            if (!m_gather) m_gather.emplace();
            return *m_gather;
        }

        // 건설도 같은 규칙. 없을 때 돌려주는 targetSiteId 는 InvalidEntityId 여야
        // 한다 — worldHash 가 건설 못 하는 유닛의 buildTargetId 도 먹는다.
        const BuildComponent& buildState() const noexcept {
            static const BuildComponent kEmpty {};
            return m_build ? *m_build : kEmpty;
        }
        BuildComponent& mutableBuild() {
            if (!m_build) m_build.emplace();
            return *m_build;
        }
        // 해제는 "있으면 비운다". buildAt/updateBuild 의 실패 분기는 건설 능력이
        // 없는 유닛에서도 실행되므로, 거기서 mutableBuild() 를 부르면 전사에게
        // 건설 컴포넌트가 생긴다.
        void clearBuildTarget() noexcept {
            if (m_build) m_build->targetSiteId = ecs::InvalidEntityId;
        }

        void applyStaticData(const core::data::UnitStaticData& staticData);
        // Neither dead nor busy becoming something else.
        bool takesOrders() const noexcept { return m_action != ActionType::Dead && !m_conversion && !m_reshaping; }
        void walkToConversion(float dt, const world::GridTransform* tf);
        void trackSkills();
        // Damage of the blow or the shot it lands on `target` now.
        float strikeDamage(const IGameElement& target) const;
        // What the blow sets off besides its damage.
        void applySkillsOf(IGameElement& target);
        // What it carries to the target, where sufferBlow makes something of it.
        core::data::Blow blowAt(const IGameElement& target);
        // Runs at that enemy in the rush of its first moments.
        bool isDashingAt(const IGameElement& target) const;
        // From one blow to the next on what it attacks now.
        float swingSeconds() const;
        // Takes the HP, whatever its armor. False when that killed it.
        bool loseHp(float amount);
        void trackAfflictions();
        void trackAbility();
        // What the effect does now; null when its ability is gone from the data.
        static const core::data::EffectData* partOf(const Effect& effect);
        // Of everything that is on it: the strongest one up and the strongest one down.
        std::pair<float, float> strongestEffects(float core::data::EffectData::* of) const;
        // Both together.
        float effectSum(float core::data::EffectData::* of) const;
        bool anyEffect(bool core::data::EffectData::* of) const;
        // The present swing goes on from the same part of it at another speed.
        void keepSwing(float secondsBefore);
        void recover();
        // It neither walks nor turns to anything else now.
        // Can do nothing but what it is in.
        bool isOccupied() const noexcept { return isStunned() || isCasting(); }
        bool isHeldInPlace() const { return isOccupied() || isRooted() || isSettling() || m_skills.foldTicks > 0 || isSetUp(); }
        // Has to pack up before it can move (trackSkills begins that as soon as it wants to).
        bool isSetUp() const noexcept { return m_foldSeconds > 0.f && hasStoodFor(m_settleSeconds); }
        // Damage a second kind of hunter adds; leaves or uses up the mark of their player.
        float beHunted(int team, type::TypeId huntsAs);
        // Carries on what enemies did to someone that is a part of this one now.
        void shareAfflictions(const Unit& other);
        // Gone from the map, dead or not.
        void leaveTheMap();
        // Whether this blow is one of the few that do something special.
        bool countsUp(int everyHits);
        void updateHold(float dt);
        // An enemy to attack or a friend to heal.
        bool canEngage(const IGameElement* target) const {
            return canAttackTarget(target) || canHealTarget(target);
        }
        // One tick of the attack cycle, for a unit that fights in place.
        void swingAt(IGameElement& target, float dt);
        // One tick without anyone in reach.
        void breakOffSwing(float dt);
        void recoverFromSwing(float dt);
        // Without a grid transform the unit cannot follow a route and walks straight.
        // Percent of the usual speed that it works at the resource with.
        int gatherPercent(const ResourceNode& resource) const;
        void spill(ResourceNode::ResourceType type, int amount);
        void updateGather(float dt, const world::GridTransform* tf);
        void updateBuild(float dt, const world::GridTransform* tf);
        // One tick on the way to a job; true once the unit is close enough to do it.
        bool walkToWork(const IGameElement& target, float reach, float dt, const world::GridTransform* tf);
        bool moveToward(const Vector2D& target, float stopDistance, float dt);
        // Drops the job, and the unit stands idle.
        void endWork();
        void clearGatherState(bool releaseReservation);
        void beginAttack(IGameElement* target, bool preserveAttackMove, bool preservePatrol = false);
        void clearAttackMoveOrder();
        void clearPatrolOrder();
        // Ends the current Move/Patrol leg where the unit stands.
        void finishMove();
        // One tick of walking along m_gridPath. Returns what is left of the step past its end.
        sim::Fixed walkRoute(float dt, const world::GridTransform& tf);
        // Walks straight at a point and takes the distance off `rest`; true once it is reached.
        bool walkStraight(const Vector2D& target, sim::Fixed& rest);
        // One tick of walking to a spot nearby; true in the tick after it got there.
        bool walkToward(const Vector2D& target, float dt);
        sim::Fixed weaponReach(const IGameElement& target) const;
        void resetMoveProgress();
        void advancePatrolDestination();
        // Resolves an EntityId to a live element via the injected resolver
        // (nullptr if dead/recycled or no resolver). Typed helpers downcast.
        IGameElement* resolveEntity(ecs::EntityId id) const;
        ResourceNode* resolveResource(ecs::EntityId id) const;
        Building* resolveBuilding(ecs::EntityId id) const;
        // Ranged attackers fire a projectile at the fire point; melee hit instantly.
        bool isRanged() const noexcept;
        // Clip of what this unit shoots or throws; empty when the data has no picture of it.
        std::string projectileSpriteKey() const;

        std::deque<path::GridPos> m_gridPath; // 다음 노드부터 pop_front
        std::deque<UnitOrder> m_orderQueue;
        Vector2D m_finalTargetWorld{};
        path::Path m_path;
        size_t m_pathIndex{0};
        std::uint64_t m_pathRequest { 0 };  // saved with MovementSystem's queue

        ActionType m_action = ActionType::Idle;
        ActionType m_animationAction = ActionType::Idle;

        Vector2D m_position{};
        Vector2D m_moveTarget{};
        Vector2D m_attackMoveTarget{};
        Vector2D m_patrolStart{};
        Vector2D m_patrolEnd{};
        Vector2D m_patrolDestination{};

        // Attack target referenced by handle, resolved through m_resolveEntity so
        // a dead/recycled target stops resolving instead of dangling.
        ecs::EntityId m_attackTargetId { ecs::InvalidEntityId };
        ecs::EntityId m_shotBy { ecs::InvalidEntityId };
        std::function<IGameElement*(ecs::EntityId)> m_resolveEntity;
        ProjectileSpawner m_fireProjectile;  // set for ranged attacks by GameWorld
        // Set by GameWorld. Without it (a unit outside any world) every other
        // non-neutral owner counts as an enemy, the pre-alliance rule.
        RelationQuery m_areEnemies;
        bool isEnemyOwner(int ownerId) const;
        bool m_attackMoveActive { false };
        bool m_patrolActive { false };
        bool m_patrolHeadingToEnd { true };
        bool m_attackRetargetRequested { false };
        sim::FixedVec2 m_progressAnchor{};  // where the unit last made real headway
        int m_blockedTicks { 0 };           // logic ticks spent within reach of that anchor
        sim::FixedVec2 m_lingerAnchor{};    // the same over a wider area and a longer time
        int m_lingerTicks { 0 };
        std::optional<SteppedAside> m_aside;
        std::optional<Conversion> m_conversion;
        bool m_wayLost { false };
        std::optional<Reshaping> m_reshaping;
        int m_reshapeRest { 0 };
        bool m_absorbed { false };  // only told apart from the dead in the tick it happens
        SkillState m_skills;
        Afflictions m_afflictions;
        type::TypeId m_ability {};
        CastState m_cast;
        std::vector<Effect> m_effects;      // in the order they came
        std::vector<type::TypeId> m_zones;  // none twice
        GraveState m_grave;
        ArrivalState m_arrival;
        // Two seconds in which nothing stuns it again (docs/19 chapter 4.5).
        static constexpr int kStunGuardTicks = 2 * sim::kLogicTickHz;

        type::TypeId m_typeId {};
        // 채집할 수 있는 유닛만 이 묶음을 들고 다닌다. applyStaticData 가
        // units.json 의 canGather 를 보고 만들거나 버린다.
        std::optional<GatherComponent> m_gather {};
        // 건물을 지을 수 있는 유닛만 이 묶음을 들고 다닌다.
        std::optional<BuildComponent> m_build {};
        std::string m_displayName { "Unit" };
        float moveSpeed = 120.f;

        // Attack swing phases (Epic 4.3): Ready -> PreCast (wind-up) -> [FirePoint:
        // damage lands] -> Cooldown (recovery) -> Ready. A move/stop during PreCast
        // cancels the swing; after the fire point the hit is already committed. A target that
        // walks away cancels it only when it gets far enough (see fightsInPlace).
        float attackRange = 64.f;
        float attackCooldown = 0.8f;
        float attackTimer = 0.f;        // counts down the current attack phase
        AttackPhase m_attackPhase = AttackPhase::Ready;
        float attackDamage = 10.f;
        float m_armor = 0.f;
        float m_sightRange = 8.f;  // tile-count reveal radius from UnitStaticData
        float m_acquisitionRange = 320.f;
        float m_collisionRadius = 28.f;
        float m_buildTimeSeconds = 8.f;
        core::data::WeaponType m_weaponType = core::data::WeaponType::Normal;
        core::data::ArmorType m_armorType = core::data::ArmorType::Light;
        core::data::SplashRadii m_splash {};  // ranged splash; outer==0 means single-target
        core::data::MovementDomain m_domain = core::data::MovementDomain::Ground;
        bool m_attacksGround = true;
        bool m_attacksAir = true;
        float m_healAmount = 0.f;
        bool m_canBeHealed = true;
        std::optional<ResourceDelivery> m_spilled;
        core::data::RepairData m_repair {};
        bool m_repairStroke = false;
        bool m_atDock = false;
        core::data::AuraData m_aura {};
        float m_attackBonus = 0.f;
        Improvements m_improvements;
        float m_pierceCut = 0.f;
        unsigned char m_tags = static_cast<unsigned char>(core::data::UnitTag::Living);
        float m_settleSeconds = 0.f;
        float m_foldSeconds = 0.f;
        float m_minRange = 0.f;
        float m_bonusVsAir = 0.f;
        bool m_prefersAir = false;
        core::data::ChargeData m_charge {};
        bool m_stopsCharges = false;
        core::data::ShieldWallData m_shieldWall {};
        bool m_inShieldWall = false;
        core::data::RevealData m_reveal {};
        type::TypeId m_huntsAs {};
        core::data::SlowData m_slow {};
        core::data::PursuitData m_pursuit {};
        core::data::RecoveryData m_recovery {};
        core::data::RecoveryData m_rest {};
        core::data::LightData m_light {};
        float m_rangeVsLit = 0.f;
        core::data::HasteData m_haste {};
        core::data::BraceData m_brace {};
        core::data::FarSightData m_farSight {};
        core::data::BurstData m_burst {};
        core::data::BreachData m_breach {};
        float m_wreckingHaste = 0.f;
        core::data::DrainData m_drain {};
        core::data::ScentData m_scent {};
        core::data::LastStandData m_lastStand {};
        core::data::ArrivalData m_firstMoments {};
        core::data::NearGateData m_nearGate {};
        float m_gateArmor = 0.f;
        bool m_nearRemains = false;
        bool m_autoAcquiresTargets = true;
        bool m_countsAsArmy = true;

        float m_hp = 100.f;
        float m_maxHp = 100.f;

        int m_teamId{TeamId::Neutral};

        GameState m_state{};
    };
}
