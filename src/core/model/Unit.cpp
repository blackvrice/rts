#include <cmath>
#include <iostream>
#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include <core/data/DataRegistry.hpp>
#include <core/model/Building.hpp>
#include <core/model/PlayerSlot.hpp>
#include <core/model/Unit.hpp>
#include <core/sim/Fixed.hpp>
#include <core/sim/SimClock.hpp>
#include <core/viewmodel/UnitViewModel.hpp>
#include <core/world/GridTransform.hpp>

namespace {
    // Fraction of the attack cooldown spent winding up before the hit lands.
    constexpr float kAttackWindupFraction = 0.35f;
    // Attack range at/above which a unit fires a projectile instead of hitting now.
    constexpr float kRangedAttackThreshold = 120.0f;
    // World units per second for fired projectiles.
    constexpr float kProjectileSpeed = 520.0f;

    float distanceSq(
        const rts::core::model::Vector2D& a,
        const rts::core::model::Vector2D& b) {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        return dx * dx + dy * dy;
    }

    // Positions are still stored as float; decisions made from them are Fixed.
    rts::core::sim::FixedVec2 toFixed(const rts::core::model::Vector2D& p) {
        using rts::core::sim::Fixed;
        return { Fixed::fromFloat(p.x), Fixed::fromFloat(p.y) };
    }

    const char* baseSpriteActionKey(const rts::core::model::ActionType action) {
        using A = rts::core::model::ActionType;
        switch (action) {
            case A::Move:   return "move";
            case A::Attack: return "attack";
            case A::Hold:   return "hold";
            default:        return "idle";
        }
    }

    const char* gatherToolKey(const rts::core::model::ResourceNode::ResourceType type) {
        using R = rts::core::model::ResourceNode::ResourceType;
        switch (type) {
            case R::Mana:
            case R::Gold: return "pickaxe";
        }
        return "pickaxe";
    }

    const char* carriedResourceKey(const rts::core::model::ResourceNode::ResourceType type) {
        using R = rts::core::model::ResourceNode::ResourceType;
        switch (type) {
            case R::Mana: return "mana";
            case R::Gold: return "gold";
        }
        return "gold";
    }
}


namespace rts::core::model {
    namespace {
        int ticksOf(const float seconds) {
            return static_cast<int>(std::lround(seconds * static_cast<float>(sim::kLogicTickHz)));
        }
    }

    Unit::Unit()
        : Unit(core::data::warriorUnitStaticData())
    {
    }

    Unit::Unit(const ::rts::UnitType unitType)
        : Unit(core::data::unitStaticDataFor(unitType))
    {
    }

    Unit::Unit(const type::TypeId typeId)
        : Unit(core::data::DataRegistry::global().unitOrDefault(typeId))
    {
    }

    Unit::Unit(const core::data::UnitStaticData& staticData)
    {
        // ===== 기본 스탯 초기화 =====
        m_position = { 0.f, 0.f };

        applyStaticData(staticData);
        attackTimer = 0.f;
        if (const auto* own = ability()) setMp(own->mpAtStart);

        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
    }

    void Unit::applyStaticData(const core::data::UnitStaticData& staticData) {
        m_typeId = staticData.typeId;
        m_displayName = staticData.displayName;
        m_maxHp = staticData.maxHp;
        m_hp = m_maxHp;
        moveSpeed = staticData.moveSpeed;
        attackRange = staticData.attackRange;
        attackDamage = staticData.attackDamage;
        attackCooldown = staticData.attackCooldown;
        m_armor = staticData.armor;
        m_sightRange = staticData.sightRange;
        m_acquisitionRange = staticData.acquisitionRange;
        m_collisionRadius = staticData.collisionRadius;
        m_buildTimeSeconds = staticData.buildTimeSeconds;
        m_weaponType = staticData.weaponType;
        m_armorType = staticData.armorType;
        m_splash = staticData.splash;
        m_domain = staticData.domain;
        m_attacksGround = staticData.attacksGround;
        m_attacksAir = staticData.attacksAir;
        m_healAmount = staticData.healAmount;
        m_healSpirits = staticData.healSpirits;
        m_repair = staticData.repair;
        m_aura = staticData.aura;
        m_tags = staticData.tags;
        m_settleSeconds = staticData.settleSeconds;
        m_foldSeconds = staticData.foldSeconds;
        m_minRange = staticData.minRange;
        m_bonusVsAir = staticData.bonusVsAir;
        m_prefersAir = staticData.prefersAir;
        m_charge = staticData.charge;
        m_stopsCharges = staticData.stopsCharges;
        m_shieldWall = staticData.shieldWall;
        m_reveal = staticData.reveal;
        m_huntsAs = staticData.huntsAs;
        m_ability = staticData.ability;
        m_slow = staticData.slow;
        m_pursuit = staticData.pursuit;
        m_recovery = staticData.recovery;
        m_light = staticData.light;
        m_rangeVsLit = staticData.rangeVsLit;
        m_haste = staticData.haste;
        m_brace = staticData.brace;
        m_farSight = staticData.farSight;
        m_burst = staticData.burst;
        m_breach = staticData.breach;
        m_wreckingHaste = staticData.wreckingHaste;
        m_drain = staticData.drain;
        m_scent = staticData.scent;
        m_lastStand = staticData.lastStand;
        m_firstMoments = staticData.arrival;
        m_nearGate = staticData.nearGate;
        // 컴포넌트의 유무 = 능력의 유무. 데이터가 능력을 정하는 지점이다.
        if (staticData.canGather) {
            if (!m_gather) m_gather.emplace();
        } else {
            m_gather.reset();
        }
        if (staticData.canBuild) {
            if (!m_build) m_build.emplace();
        } else {
            m_build.reset();
        }
        m_autoAcquiresTargets = staticData.autoAcquiresTargets;
        m_countsAsArmy = staticData.countsAsArmy;
    }

    ActionType Unit::getAction() const {
        return m_action;
    }

    ActionType Unit::getAnimationAction() const {
        const bool waits = isOccupied() || (m_animationAction == ActionType::Move && isHeldInPlace());
        return waits ? ActionType::Idle : m_animationAction;
    }

    std::optional<AttackSwing> Unit::swing() const {
        // Gathering and building show ActionType::Attack too, but strike no blows.
        const bool fights = m_action == ActionType::Attack || m_action == ActionType::Hold;
        if (!fights || m_animationAction != ActionType::Attack || isOccupied()) {
            return std::nullopt;
        }
        const bool landed = m_attackPhase == AttackPhase::Cooldown;
        const float length = swingSeconds() * (landed ? 1.0f - kAttackWindupFraction : kAttackWindupFraction);
        const float left = m_attackPhase == AttackPhase::Ready ? length : attackTimer;
        return AttackSwing { .landed = landed, .elapsed = std::max(0.0f, length - left), .length = length };
    }

    std::string Unit::spriteActionKey() const {
        // Every branch below is a carry/gather sprite variant, so the gather
        // capability is what decides it.
        if (!canGather()) {
            return baseSpriteActionKey(getAnimationAction());
        }

        if (m_action == ActionType::Gather) {
            const char* tool = gatherToolKey(gatherState().carryingType);
            const char* carried = carriedResourceKey(gatherState().carryingType);
            switch (gatherState().phase) {
                case GatherPhase::MoveToResource:
                    return std::string("move.") + tool;
                case GatherPhase::Gathering:
                    return std::string("gather.") + tool;
                case GatherPhase::MoveToDropOff:
                    return std::string("move.") + carried;
                case GatherPhase::DropResource:
                case GatherPhase::NeedNewDropOff:
                    return std::string("idle.") + carried;
                case GatherPhase::NeedNewResource:
                    return std::string("idle.") + tool;
                case GatherPhase::WaitForSlot:
                    return std::string(m_animationAction == ActionType::Move ? "move." : "idle.") + tool;
                case GatherPhase::None:
                    break;
            }
        }

        if (m_action == ActionType::Build) {
            if (m_animationAction == ActionType::Move) return "move.hammer";
            if (m_animationAction == ActionType::Attack) return "build";
            return "idle.hammer";
        }

        if (m_action == ActionType::Attack ||
            (m_action == ActionType::Hold && m_animationAction == ActionType::Attack)) {
            if (canRepair() && isHealing()) return m_animationAction == ActionType::Move ? "move.hammer" : "build";
            return m_animationAction == ActionType::Move ? "move.knife" : "attack.knife";
        }

        if (m_action == ActionType::Hold) {
            return "idle.knife";
        }

        return baseSpriteActionKey(m_animationAction);
    }

    void Unit::moveTo(const Vector2D& target) {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        m_action = ActionType::Move;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
        m_moveTarget = target;
        m_finalTargetWorld = target;
        m_gridPath.clear();
    }

    void Unit::attack(IGameElement* target) {
        beginAttack(target, false);
    }

    void Unit::setEntityResolver(std::function<IGameElement*(ecs::EntityId)> resolver) {
        m_resolveEntity = std::move(resolver);
    }

    IGameElement* Unit::resolveEntity(const ecs::EntityId id) const {
        if (!m_resolveEntity || id == ecs::InvalidEntityId) {
            return nullptr;
        }
        return m_resolveEntity(id);
    }

    ResourceNode* Unit::resolveResource(const ecs::EntityId id) const {
        return dynamic_cast<ResourceNode*>(resolveEntity(id));
    }

    Building* Unit::resolveBuilding(const ecs::EntityId id) const {
        return dynamic_cast<Building*>(resolveEntity(id));
    }

    IGameElement* Unit::attackTarget() const {
        return resolveEntity(m_attackTargetId);
    }

    void Unit::setProjectileSpawner(ProjectileSpawner spawner) {
        m_fireProjectile = std::move(spawner);
    }

    bool Unit::isRanged() const noexcept {
        return attackRange >= kRangedAttackThreshold;
    }

    std::string Unit::projectileSpriteKey() const {
        // Part of the unit's pictures, so a unit that borrows the bow shoots its arrows as well.
        const auto& registry = core::data::DataRegistry::global();
        // Placeholder until per-color sprite sets exist (roadmap M2-E6).
        std::string key = "unit." + registry.unitSpriteSet(std::string { m_typeId.str() }) +
                          (usesBlueSprites(m_teamId) ? ".blue" : ".red") + ".projectile";
        return registry.sprite(key) ? key : std::string {};
    }

    bool Unit::isEnemyOwner(const int ownerId) const {
        if (ownerId == TeamId::Neutral || ownerId == m_teamId) return false;
        return !m_areEnemies || m_areEnemies(m_teamId, ownerId);
    }

    bool Unit::canAttackTarget(const IGameElement* target) const {
        if (!target || target == this) return false;
        if (target->getAction() == ActionType::Dead) return false;
        // Neutral attackers don't fight, and only enemy players are valid victims
        // (neutral resources are gathered, own and allied units are never hit).
        if (m_teamId == TeamId::Neutral) return false;
        if (!isEnemyOwner(target->getTeamId())) return false;
        if (isTooClose(*target)) return false;
        // Those without a weapon do no harm to it. They keep their distance and help the others.
        if (isUnarmed()) {
            const auto* soldier = canHeal() || m_light.any() ? dynamic_cast<const Unit*>(target) : nullptr;
            return soldier && soldier->m_countsAsArmy;
        }
        // Air/ground targeting capability must cover the target's layer.
        switch (target->movementDomain()) {
            case core::data::MovementDomain::Ground: return m_attacksGround;
            case core::data::MovementDomain::Air:    return m_attacksAir;
        }
        return false;
    }

    bool Unit::isFriend(const Unit& other) const {
        return m_teamId != TeamId::Neutral && other.m_teamId != TeamId::Neutral && !isEnemyOwner(other.m_teamId);
    }

    bool Unit::canHealTarget(const IGameElement* target) const {
        const auto* unit = canHeal() ? dynamic_cast<const Unit*>(target) : nullptr;
        if (!unit || unit == this || unit->m_action == ActionType::Dead || !isFriend(*unit) || unit->m_hp >= unit->m_maxHp) {
            return false;
        }
        using enum core::data::UnitTag;
        if (canRepair()) {
            // Nobody works on it while it gets other equipment.
            return unit->has(Machine) && !unit->isConverting() &&
                   (!unit->isFlying() || (m_repair.flyers && unit->isAtDock()));
        }
        return !unit->has(Machine) && !unit->has(Construct) && !(has(Fairy) && unit->has(Fairy));
    }

    bool Unit::isHealing() const {
        const auto* unit = canHeal() ? dynamic_cast<const Unit*>(attackTarget()) : nullptr;
        return unit && isFriend(*unit);
    }

    void Unit::healEngage(IGameElement* target) {
        const IGameElement* enemy = attackTarget();
        // Neither attack-move nor patrol would bring it back to this one.
        if (m_action == ActionType::Attack && !m_attackMoveActive && !m_patrolActive && canAttackTarget(enemy)) {
            m_orderQueue.push_front({ .type = OrderType::Attack, .targetEntityId = enemy->entityId() });
        }
        beginAttack(target, m_attackMoveActive, m_patrolActive);
    }

    void Unit::beginAttack(IGameElement* target, bool preserveAttackMove, bool preservePatrol) {
        if (!takesOrders()) return;
        if (!canEngage(target)) return;

        m_attackRetargetRequested = false;
        const bool keepAttackMove = preserveAttackMove && m_attackMoveActive;
        const bool keepPatrol = preservePatrol && m_patrolActive;
        clearGatherState(true);
        m_attackMoveActive = keepAttackMove;
        if (!keepPatrol) {
            clearPatrolOrder();
        }
        m_action = ActionType::Attack;
        m_attackTargetId = target->entityId();
        m_attackPhase = AttackPhase::Ready;  // fresh swing for the new target
        attackTimer = 0.f;
        m_moveTarget = target->getPosition();
        m_finalTargetWorld = m_moveTarget;
        // The order is attack, but the sprite should run until the weapon is in range.
        m_animationAction = isInWeaponRange(*target) ? ActionType::Attack : ActionType::Move;
        m_gridPath.clear();
    }

    void Unit::attackMoveEngage(IGameElement* target) {
        beginAttack(target, true);
    }

    void Unit::attackMove(const Vector2D& target) {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearPatrolOrder();
        m_attackMoveActive = true;
        m_attackMoveTarget = target;
        m_action = ActionType::Move;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
        m_moveTarget = target;
        m_finalTargetWorld = target;
        m_gridPath.clear();
    }

    void Unit::patrol(const Vector2D& a, const Vector2D& b) {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        m_patrolActive = true;
        m_patrolStart = a;
        m_patrolEnd = b;
        m_patrolDestination = b;
        m_patrolHeadingToEnd = true;
        m_action = ActionType::Patrol;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
        m_moveTarget = b;
        m_finalTargetWorld = b;
        m_gridPath.clear();
    }

    void Unit::holdEngage(IGameElement* target) {
        if (!takesOrders()) return;
        if (!canEngage(target)) return;

        if (!isInWeaponRange(*target)) {
            return;
        }

        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        m_action = ActionType::Hold;
        // The closest enemy changes all the time in a melee, so the swing goes on with the new
        // target. Starting over as beginAttack does, it might never land.
        m_attackTargetId = target->entityId();
        m_animationAction = ActionType::Attack;
        m_gridPath.clear();
    }

    void Unit::patrolEngage(IGameElement* target) {
        beginAttack(target, false, true);
    }

    void Unit::tick(float dt) {
        if (m_action == ActionType::Dead || isOccupied())
            return;

        switch (m_action) {
        case ActionType::Move:
        case ActionType::Patrol:
            updateMove(dt);
            break;
        case ActionType::Attack:
            updateAttack(dt);
            break;
        case ActionType::Hold:
            updateHold(dt);
            break;
        case ActionType::Gather:
            updateGather(dt, nullptr);
            break;
        case ActionType::Build:
            updateBuild(dt, nullptr);
            break;
        case ActionType::Train:
            walkToConversion(dt, nullptr);
            break;
        default:
            break;
        }
    }

    void Unit::updateHold(float dt) {
        if (m_action != ActionType::Hold || isOccupied()) {
            return;
        }

        // Hold position never chases; targets outside weapon range are released, and so are
        // friends that are well again.
        IGameElement* target = attackTarget();
        const bool healed = isHealing() && isBetweenSwings() && !canHealTarget(target);
        if (!target || target->getAction() == ActionType::Dead || healed || !fightsInPlace(*target) ||
            (isBetweenSwings() && isTooClose(*target))) {
            m_attackTargetId = ecs::InvalidEntityId;
            m_animationAction = ActionType::Hold;
            breakOffSwing(dt);
            return;
        }

        swingAt(*target, dt);
    }

    void Unit::updateMove(float dt)
    {
        if (!isTraveling() || isHeldInPlace()) return;

        Vector2D delta{ m_moveTarget.x - m_position.x, m_moveTarget.y - m_position.y };
        float distSq = delta.x * delta.x + delta.y * delta.y;

        constexpr float ARRIVE_EPS = 1.0f; // 타일 중심으로 붙는 오차
        if (distSq <= ARRIVE_EPS * ARRIVE_EPS) {
            m_position = m_moveTarget;
            finishMove();
            return;
        }

        float dist = std::sqrt(distSq);
        Vector2D dir{ delta.x / dist, delta.y / dist };

        float step = getMoveSpeed() * dt;
        if (step >= dist) {
            m_position = m_moveTarget;
        } else {
            m_position.x += dir.x * step;
            m_position.y += dir.y * step;
        }
    }

    void Unit::updateMove(float dt, const world::GridTransform& tf)
    {
        if (!isTraveling() || isHeldInPlace()) return;

        sim::Fixed rest = walkRoute(dt, tf);
        if (m_gridPath.empty() && walkStraight(m_finalTargetWorld, rest)) {
            finishMove();
        }
    }

    sim::Fixed Unit::walkRoute(const float dt, const world::GridTransform& tf) {
        sim::Fixed rest = sim::Fixed::fromFloat(getMoveSpeed() * dt);
        // The step goes on past a waypoint. There is one in every tile, so a unit that ended
        // its tick there would walk a good deal slower than its data says.
        while (!m_gridPath.empty() && walkStraight(tf.gridToWorldCenter(m_gridPath.front()), rest)) {
            m_gridPath.pop_front();
        }
        return rest;
    }

    bool Unit::walkStraight(const Vector2D& target, sim::Fixed& rest) {
        // Movement integration runs in fixed-point (Epic 1.4.3) so the step is
        // platform-independent. Position is still stored as float and bridged here;
        // migrating the stored position and collision push to Fixed are the
        // follow-up increments toward full determinism.
        const sim::FixedVec2 from = toFixed(m_position);
        const sim::FixedVec2 dest = toFixed(target);
        const sim::Fixed way = (dest - from).length();
        if (way <= rest) {
            m_position = target;
            rest -= way;
            return true;
        }
        const sim::FixedVec2 next = sim::stepToward(from, dest, rest);
        m_position = { next.x.toFloat(), next.y.toFloat() };
        rest = sim::Fixed {};
        return false;
    }

    bool Unit::walkToward(const Vector2D& target, const float dt) {
        constexpr sim::Fixed kArriveDistance = sim::Fixed::fromInt(1);
        if ((toFixed(target) - toFixed(m_position)).length() <= kArriveDistance) {
            return true;
        }
        sim::Fixed rest = sim::Fixed::fromFloat(getMoveSpeed() * dt);
        walkStraight(target, rest);
        return false;
    }

    void Unit::finishMove() {
        if (m_action != ActionType::Patrol) {
            m_attackMoveActive = false;
        } else if (m_orderQueue.empty()) {
            advancePatrolDestination();
        } else {
            clearPatrolOrder();  // it would go on forever, and the next order would never begin
        }
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
        m_gridPath.clear();
        resetMoveProgress();
    }

    void Unit::resetMoveProgress() {
        m_progressAnchor = m_lingerAnchor = toFixed(m_position);
        m_blockedTicks = m_lingerTicks = 0;
    }

    void Unit::trackMoveProgress() {
        trackSkills();
        trackAfflictions();
        if (isHeldInPlace()) {
            return;  // it does not move, but nothing is in its way either
        }
        if (m_action != ActionType::Idle) {
            m_aside.reset();  // it has something else to do now
        }
        const bool traveling = isTraveling();
        // An attacker plays its move animation exactly while the target is out of range.
        const bool chasing =
            m_action == ActionType::Attack && m_animationAction == ActionType::Move;
        if (!traveling && !chasing) {
            resetMoveProgress();
            return;
        }

        // Being pushed back and forth by neighbours is not progress, so compare with
        // an anchor instead of the previous tick. Any unit walking freely leaves
        // this distance behind within a few ticks.
        constexpr sim::Fixed kProgressDistance = sim::Fixed::fromInt(12);
        // Swaying between two blocked ways covers more than that every time.
        constexpr sim::Fixed kLingerDistance = sim::Fixed::fromInt(160);

        const sim::FixedVec2 position = toFixed(m_position);
        const auto countNear = [&position](sim::FixedVec2& anchor, int& ticks, const sim::Fixed distance) {
            const bool stayed = (position - anchor).length() <= distance;
            ticks = stayed ? ticks + 1 : 0;
            if (!stayed) anchor = position;
        };
        countNear(m_progressAnchor, m_blockedTicks, kProgressDistance);
        countNear(m_lingerAnchor, m_lingerTicks, kLingerDistance);
        if (isMoveJammed() &&
            (position - toFixed(m_finalTargetWorld)).length() <= kArrivalRadius) {
            finishMove();
        }
    }

    bool Unit::isTraveling() const noexcept {
        return m_action == ActionType::Move || m_action == ActionType::Patrol;
    }

    Vector2D Unit::wayAhead(const world::GridTransform& tf) const {
        constexpr sim::Fixed kNear = sim::Fixed::fromInt(48);
        const sim::FixedVec2 position = toFixed(m_position);
        for (const auto& cell : m_gridPath) {
            const Vector2D waypoint = tf.gridToWorldCenter(cell);
            if ((toFixed(waypoint) - position).length() >= kNear) {
                return waypoint;
            }
        }
        return m_finalTargetWorld;
    }

    void Unit::skipWaypoints(
        const world::GridTransform& tf,
        const std::function<bool(const sim::FixedVec2&, const sim::FixedVec2&)>& isClear) {
        constexpr sim::Fixed kNear = sim::Fixed::fromInt(96);
        const sim::FixedVec2 position = toFixed(m_position);
        while (m_gridPath.size() > 1) {
            const sim::FixedVec2 next = toFixed(tf.gridToWorldCenter(m_gridPath[1]));
            if ((next - position).length() > kNear || !isClear(position, next)) {
                return;
            }
            m_gridPath.pop_front();
        }
    }

    void Unit::leavePost() {
        constexpr int kStayAwayTicks = sim::kLogicTickHz / 2;
        if (!m_aside) {
            m_aside = SteppedAside { .post = toFixed(m_position) };
        }
        m_aside->ticks = kStayAwayTicks;
    }

    void Unit::stepTo(const Vector2D& spot, const float dt) {
        if (isHeldInPlace()) {
            if (isSetUp() && !isStunned()) m_animationAction = ActionType::Move;  // it packs up first
            return;
        }
        m_animationAction = walkToward(spot, dt) ? ActionType::Idle : ActionType::Move;
    }

    void Unit::settleHere() {
        m_aside.reset();
        m_animationAction = ActionType::Idle;
    }

    void Unit::returnToPost(const float dt) {
        if (!m_aside || isHeldInPlace()) {
            return;
        }
        constexpr int kGiveUpTicks = 3 * sim::kLogicTickHz;
        m_animationAction = ActionType::Idle;
        if (--m_aside->ticks > 0) {
            return;
        }
        const Vector2D post { m_aside->post.x.toFloat(), m_aside->post.y.toFloat() };
        if (walkToward(post, dt)) {
            m_position = post;
            settleHere();
        } else if (m_aside->ticks <= -kGiveUpTicks) {
            settleHere();
        } else {
            m_animationAction = ActionType::Move;
        }
    }

    bool Unit::isMoveJammed() const noexcept {
        // Two seconds. Shorter waits cut off units still sliding past a crowd.
        constexpr int kJammedTicks = 2 * sim::kLogicTickHz;
        // Eight seconds. A free walk covers six times the lingering distance in that time,
        // so not even a winding way keeps a unit around for so long.
        constexpr int kLingeringTicks = 8 * sim::kLogicTickHz;
        return isTraveling() &&
               (m_blockedTicks >= kJammedTicks || m_lingerTicks >= kLingeringTicks);
    }

    Building* Unit::attackedBuilding() const {
        return m_action == ActionType::Attack ? resolveBuilding(m_attackTargetId) : nullptr;
    }

    bool Unit::makesNoHeadway() const noexcept {
        // Half a second: long enough that slowing down behind a moving neighbour does
        // not count, short enough to look responsive.
        constexpr int kStuckTicks = sim::kLogicTickHz / 2;
        return m_blockedTicks >= kStuckTicks;
    }

    bool Unit::needsAttackRoute() const {
        return makesNoHeadway() && m_action == ActionType::Attack;
    }

    bool Unit::hasAttackRoute() const noexcept {
        return m_action == ActionType::Attack && !m_gridPath.empty();
    }

    void Unit::setAttackRoute(const path::Path& cells, const Vector2D& spot) {
        // As in setMoveTargetWithPath, the first cell is the one the unit stands on.
        m_gridPath.assign(cells.empty() ? cells.begin() : std::next(cells.begin()), cells.end());
        const IGameElement* target = attackTarget();
        m_moveTarget = target ? target->getPosition() : spot;  // see isAttackRouteOutdated
        m_finalTargetWorld = spot;
        resetMoveProgress();
    }

    bool Unit::isAttackRouteOutdated() const {
        constexpr sim::Fixed kMovedAway = sim::Fixed::fromInt(64);
        const IGameElement* target = attackTarget();
        return hasAttackRoute() && target &&
               (toFixed(target->getPosition()) - toFixed(m_moveTarget)).length() > kMovedAway;
    }

    void Unit::clearAttackRoute() {
        m_gridPath.clear();
        resetMoveProgress();
    }

    void Unit::endAttack() {
        const bool worked = canGather() && isHealing();
        m_attackTargetId = ecs::InvalidEntityId;
        // Direct attacks ask the logic layer for a nearby replacement target;
        // attack-move and patrol keep using their existing search/resume flow.
        m_attackRetargetRequested = !m_attackMoveActive && !m_patrolActive && !worked;
        m_gridPath.clear();
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
    }

    sim::Fixed Unit::distanceToBody(const IGameElement& target) const {
        const sim::FixedVec2 position = toFixed(m_position);
        const sim::FixedVec2 nearest = sim::clampToRect(
            position, toFixed(target.getPosition()), target.bodyHalfExtents());
        return (nearest - position).length();
    }

    sim::Fixed Unit::weaponReach(const IGameElement& target) const {
        float range = isCutShort() && canBeCutShort() ? attackRange * (1.0f - m_afflictions.cutShare) : attackRange;
        const auto* unit = m_rangeVsLit > 0.0f || isUnarmed() ? dynamic_cast<const Unit*>(&target) : nullptr;
        if (unit && m_rangeVsLit > 0.0f && unit->isLitBy(m_teamId)) {
            range += m_rangeVsLit;
        }
        if (m_arrival.fresh && m_arrival.ticksLeft > 0) range += m_firstMoments.firstShotRange;
        // A healer without a weapon comes no closer to an enemy than it has to for seeing it.
        if (unit && isUnarmed() && canHeal() && isEnemyOwner(unit->m_teamId)) {
            range = std::max(range, m_acquisitionRange);
        }
        return sim::Fixed::fromFloat(range) + sim::Fixed::fromFloat(target.attackHitRadius());
    }

    bool Unit::isInWeaponRange(const IGameElement& target) const {
        return distanceToBody(target) <= weaponReach(target);
    }

    bool Unit::fightsInPlace(const IGameElement& target) const {
        // Two tiles. A blow lands this far beyond weapon range when the target walked away during
        // the wind-up: enough for any unit on foot, except out of the slow aim of a catapult.
        constexpr sim::Fixed kFollowThrough = sim::Fixed::fromInt(64);
        const sim::Fixed beyond = m_attackPhase == AttackPhase::PreCast ? kFollowThrough : sim::Fixed {};
        return distanceToBody(target) <= weaponReach(target) + beyond;
    }

    sim::Fixed Unit::chaseStopDistance(const IGameElement& target) const {
        // Aim slightly inside weapon range. Stopping exactly on the edge let
        // rounding leave the unit a hair outside it, frozen for good.
        constexpr sim::Fixed kChaseInset = sim::Fixed::fromInt(2);
        return weaponReach(target) - kChaseInset;
    }

    void Unit::updateAttack(const float dt, const world::GridTransform& tf) {
        if (isOccupied()) return;
        if (hasAttackRoute()) {
            const IGameElement* target = attackTarget();
            if (target && target->getAction() != ActionType::Dead && !fightsInPlace(*target)) {
                m_animationAction = ActionType::Move;
                breakOffSwing(dt);
                if (!isHeldInPlace()) walkRoute(dt, tf);
                return;
            }
            m_gridPath.clear();
        }
        // Past the last waypoint the ordinary chase covers the straight way in.
        updateAttack(dt);
    }

    void Unit::updateAttack(float dt) {
        if (m_action != ActionType::Attack || isOccupied())
            return;

        IGameElement* target = attackTarget();
        if (!target || target->getAction() == ActionType::Dead ||
            (isBetweenSwings() && isTooClose(*target))) {
            endAttack();
            return;
        }

        Vector2D targetPos = target->getPosition();
        m_moveTarget = targetPos;
        m_finalTargetWorld = targetPos;

        if (!fightsInPlace(*target)) {
            m_animationAction = ActionType::Move;
            const bool recovering = m_attackPhase == AttackPhase::Cooldown;
            breakOffSwing(dt);
            if (isHeldInPlace()) return;

            // Head for the nearest point of the body, not its center: attackers of a
            // building then spread along the wall instead of crowding toward one line.
            const sim::FixedVec2 position = toFixed(m_position);
            const sim::FixedVec2 nearest =
                sim::clampToRect(position, toFixed(targetPos), target->bodyHalfExtents());
            // Attack chase stops at weapon range instead of entering the target's body.
            constexpr float kDashSpeed = 3.0f;
            const bool dashes = isDashingAt(*target);
            const sim::Fixed step = std::min(
                sim::Fixed::fromFloat(getMoveSpeed() * (dashes ? kDashSpeed : 1.0f) * dt),
                distanceToBody(*target) - chaseStopDistance(*target));
            if (dashes) m_arrival.dashLeft = std::max(0.0f, m_arrival.dashLeft - step.toFloat());
            const sim::FixedVec2 next = sim::stepToward(position, nearest, step);
            m_position = { next.x.toFloat(), next.y.toFloat() };
            // The swing begins with the arrival, not in the next tick: a target that walks away
            // would be out of range again by then, and a faster unit would run at its heels
            // without ever striking. Only the tick that ends a recovery is no time to begin one.
            if (recovering || !isInWeaponRange(*target)) {
                return;
            }
        }

        swingAt(*target, dt);
    }

    bool Unit::isDashingAt(const IGameElement& target) const {
        // Kept for an enemy that it reaches with it.
        return m_arrival.ticksLeft > 0 && m_arrival.dashLeft > 0.0f && !isHealing() &&
               distanceToBody(target) - weaponReach(target) <= sim::Fixed::fromFloat(m_arrival.dashLeft);
    }

    void Unit::swingAt(IGameElement& target, const float dt) {
        if ((isUnarmed() && !isHealing()) || isDisarmed()) {
            m_animationAction = ActionType::Idle;
            return;
        }
        m_animationAction = ActionType::Attack;
        // Wind-up + recovery sum to attackCooldown, so the attack rate (DPS) is
        // unchanged; the damage lands at the fire point between the two phases.
        switch (m_attackPhase) {
            case AttackPhase::Ready:
                if (!hasStoodFor(m_settleSeconds)) {
                    m_skills.settling = m_foldSeconds > 0.0f;
                    break;
                }
                m_attackPhase = AttackPhase::PreCast;
                attackTimer = swingSeconds() * kAttackWindupFraction;
                break;
            case AttackPhase::PreCast:
                attackTimer -= dt;
                if (attackTimer <= 0.f) {
                    // FirePoint: ranged units launch a projectile (damage applied on
                    // arrival); melee units land the hit immediately.
                    if (canRepair() && isHealing()) {
                        m_repairStroke = true;
                    } else if (auto* ally = isHealing() ? dynamic_cast<Unit*>(&target) : nullptr) {
                        const bool spirit = ally->has(core::data::UnitTag::Spirit) && m_healSpirits >= 0.0f;
                        ally->setHp(ally->m_hp + (spirit ? m_healSpirits : m_healAmount));
                    } else {
                        const float damage = strikeDamage(target);
                        const auto blow = blowAt(target);
                        applySkillsOf(target);
                        if (m_haste.any()) m_skills.hasteTicks = ticksOf(m_haste.seconds);
                        const bool spreads = m_arrival.fresh && m_firstMoments.firstBlast.any() &&
                                             target.movementDomain() == core::data::MovementDomain::Ground;
                        m_arrival.fresh = false;
                        if (isRanged() && m_fireProjectile) {
                            m_fireProjectile(m_position, &target, damage, m_weaponType, m_teamId,
                                             spreads ? m_firstMoments.firstBlast : m_splash,
                                             projectileSpriteKey(), blow);
                        } else {
                            const auto* victim = drinks() ? dynamic_cast<const Unit*>(&target) : nullptr;
                            const float hpBefore = victim && victim->isLivingSoldier() ? victim->m_hp : 0.0f;
                            target.takeHit(damage, m_weaponType, m_position, m_teamId, blow, this);
                            if (hpBefore > 0.0f) drinkFrom(hpBefore - victim->m_hp);
                        }
                        m_skills.struckBuilding = dynamic_cast<Building*>(&target) ? target.entityId()
                                                                                   : ecs::InvalidEntityId;
                    }
                    m_attackPhase = AttackPhase::Cooldown;
                    attackTimer = swingSeconds() * (1.0f - kAttackWindupFraction);
                }
                break;
            case AttackPhase::Cooldown:
                recoverFromSwing(dt);
                break;
        }
    }

    float Unit::strikeDamage(const IGameElement& target) const {
        const bool air = target.movementDomain() == core::data::MovementDomain::Air;
        return attackDamage + m_attackBonus + (air ? m_bonusVsAir : 0.0f) + (isCharging() ? m_charge.bonus : 0.0f);
    }

    void Unit::applySkillsOf(IGameElement& target) {
        if (isCharging()) {
            loseCharge();
        }
        auto* victim = dynamic_cast<Unit*>(&target);
        if (!victim) {
            return;
        }
        if (m_stopsCharges && victim->isCharging()) {
            victim->loseCharge();
        }
        if (m_reveal.any() && m_skills.cooldownTicks == 0 && (!m_reveal.onlyMarked || victim->isMarkedBy(m_teamId))) {
            victim->reveal(m_teamId, m_reveal.seconds);
            m_skills.cooldownTicks = ticksOf(m_reveal.reuseSeconds);
        }
    }

    core::data::Blow Unit::blowAt(const IGameElement& target) {
        core::data::Blow blow { .kind = m_typeId, .special = isCharging() };
        const auto* victim = m_slow.reuseSeconds > 0.0f ? dynamic_cast<const Unit*>(&target) : nullptr;
        // Kept for someone it can slow down.
        if (victim && m_skills.cooldownTicks == 0 && (!m_slow.onlyAir || victim->isFlying()) &&
            (!m_slow.onlyMarked || victim->isMarkedBy(m_teamId))) {
            blow.special = true;
            m_skills.cooldownTicks = ticksOf(m_slow.reuseSeconds);
        }
        const bool building = dynamic_cast<const Building*>(&target) != nullptr;
        if ((building && m_breach.any() && countsUp(m_breach.everyHits)) ||
            (!building && m_slow.everyHits > 0 && countsUp(m_slow.everyHits))) {
            blow.special = true;
        }
        return blow;
    }

    bool Unit::countsUp(const int everyHits) {
        if (++m_skills.hits < everyHits) return false;
        m_skills.hits = 0;
        return true;
    }

    float Unit::swingSeconds() const {
        const bool goesOn = m_wreckingHaste > 0.0f && ecs::isValid(m_attackTargetId) &&
                            m_attackTargetId == m_skills.struckBuilding;
        const float usual = goesOn ? attackCooldown * (1.0f - m_wreckingHaste) : attackCooldown;
        const float share = std::clamp(effectSum(&core::data::EffectData::attackSpeed), -0.5f, 0.6f);
        if (share == 0.0f) return usual;
        // Whole ticks, or a little more speed would sometimes give nothing. The tiny bit less keeps
        // a quotient that is whole already from being rounded up.
        const float ticks = std::ceil(usual * static_cast<float>(sim::kLogicTickHz) / (1.0f + share) - 0.001f);
        return std::max(1.0f, ticks) * sim::kFixedDeltaSeconds;
    }

    float Unit::sufferBlow(const core::data::Blow& blow, const int team) {
        const auto* kind = core::data::DataRegistry::global().unit(blow.kind);
        if (!kind || m_action == ActionType::Dead) {
            return 0.0f;
        }
        using enum core::data::UnitTag;
        if (kind->charge.stunSeconds > 0.0f && blow.special && !has(Machine)) {
            beStunned(kind->charge.stunSeconds);
        }
        // The mark counts as it was before this blow, which may use it up.
        const auto& slow = kind->slow;
        if (slow.any() && ((slow.reuseSeconds <= 0.0f && slow.everyHits <= 0) || blow.special) && (!slow.onlyAir || isFlying()) &&
            (!slow.onlyMarked || isMarkedBy(team))) {
            beSlowed(slow.share, slow.seconds);
        }
        if (kind->poison.any() && has(Living)) {
            m_afflictions.poisonPerSecond = std::max(kind->poison.perSecond, isPoisoned() ? m_afflictions.poisonPerSecond : 0.0f);
            m_afflictions.poisonTicks = std::max(m_afflictions.poisonTicks, ticksOf(kind->poison.seconds));
        }
        if (kind->burn.any()) burn(kind->burn);
        return beHunted(team, kind->huntsAs);
    }

    float Unit::beHunted(const int team, const type::TypeId huntsAs) {
        if (!huntsAs.valid() || !m_countsAsArmy || has(core::data::UnitTag::Summoned)) {
            return 0.0f;
        }
        const auto& rule = core::data::DataRegistry::global().huntRule();
        const auto known = std::ranges::find(m_afflictions.marks, team, &HuntMark::team);
        if (known == m_afflictions.marks.end()) {
            m_afflictions.marks.push_back({ .team = team, .huntsAs = huntsAs, .ticks = ticksOf(rule.markSeconds) });
            return 0.0f;
        }
        if (!known->huntsAs.valid()) {
            return 0.0f;  // immune
        }
        if (known->huntsAs == huntsAs) {
            known->ticks = ticksOf(rule.markSeconds);
            return 0.0f;
        }
        *known = { .team = team, .ticks = ticksOf(rule.immuneSeconds) };
        return rule.bonus;
    }

    bool Unit::isMarkedBy(const int team) const noexcept {
        return std::ranges::any_of(m_afflictions.marks, [team](const HuntMark& mark) {
            return mark.team == team && mark.huntsAs.valid();
        });
    }

    bool Unit::wasHuntedBy(const int team) const noexcept {
        return std::ranges::any_of(m_afflictions.marks, [team](const HuntMark& mark) {
            return mark.team == team && !mark.huntsAs.valid();
        });
    }

    void Unit::burn(const core::data::PoisonData& fire) {
        if (m_action == ActionType::Dead) return;
        auto& now = m_afflictions;
        now.burnPerSecond = std::max(fire.perSecond, isBurning() ? now.burnPerSecond : 0.0f);
        now.burnTicks = std::max(now.burnTicks, ticksOf(fire.seconds));
    }

    void Unit::beStunned(const float seconds) {
        if (m_afflictions.stunTicks > 0 || isSteady()) {
            return;
        }
        m_afflictions.stunTicks = kStunGuardTicks + ticksOf(seconds);
        callOffCast();
        if (m_attackPhase == AttackPhase::PreCast) {
            m_attackPhase = AttackPhase::Ready;
        }
    }

    const core::data::AbilityData* Unit::ability() const {
        return core::data::DataRegistry::global().ability(m_ability);
    }

    void Unit::beginCast(const Vector2D& spot, const ecs::EntityId target, const bool byItself) {
        const auto* own = ability();
        if (!own || !canAct()) return;
        m_cast.windupTicks = std::max(1, ticksOf(own->windupSeconds));
        m_cast.spot = spot;
        m_cast.target = target;
        m_cast.byItself = byItself;
        if (m_attackPhase == AttackPhase::PreCast) {
            m_attackPhase = AttackPhase::Ready;
        }
    }

    void Unit::payForCast() {
        const auto* own = ability();
        if (!own) return;
        m_cast.windupTicks = 0;
        m_cast.mpParts = std::max(0, m_cast.mpParts - own->mpCost * core::data::AbilityData::kPartsPerMp);
        m_cast.restTicks = ticksOf(own->reuseSeconds);
    }

    bool Unit::hasEffect(const type::TypeId ability) const noexcept {
        return std::ranges::contains(m_effects, ability, &Effect::ability);
    }

    void Unit::receive(const core::data::AbilityData& ability) {
        if (m_action == ActionType::Dead) return;
        const float before = swingSeconds();
        const int ticks = ticksOf(ability.seconds + ability.afterSeconds);
        const auto known = std::ranges::find(m_effects, ability.typeId, &Effect::ability);
        if (known == m_effects.end()) {
            m_effects.push_back({ .ability = ability.typeId, .ticks = ticks, .shield = ability.effect.shield });
        } else {
            known->ticks = std::max(known->ticks, ticks);
            known->shield = std::max(known->shield, ability.effect.shield);
        }
        if (ability.effect.silences) callOffCast();
        keepSwing(before);
    }

    void Unit::keepSwing(const float secondsBefore) {
        const float now = swingSeconds();
        if (m_attackPhase != AttackPhase::Ready && now != secondsBefore && secondsBefore > 0.0f) {
            attackTimer *= now / secondsBefore;
        }
    }

    const core::data::EffectData* Unit::partOf(const Effect& effect) {
        const auto* data = core::data::DataRegistry::global().ability(effect.ability);
        if (!data) return nullptr;
        return data->locks() && effect.ticks <= ticksOf(data->afterSeconds) ? &data->after : &data->effect;
    }

    float Unit::effectSum(float core::data::EffectData::* of) const {
        float up = 0.0f, down = 0.0f;
        const auto count = [&](const core::data::EffectData* part) {
            if (!part) return;
            up = std::max(up, part->*of);
            down = std::min(down, part->*of);
        };
        for (const auto& effect : m_effects) count(partOf(effect));
        for (const auto id : m_zones) {
            if (const auto* data = core::data::DataRegistry::global().ability(id)) count(&data->effect);
        }
        return up + down;
    }

    bool Unit::anyEffect(bool core::data::EffectData::* of) const {
        return std::ranges::any_of(m_effects, [of](const Effect& effect) {
            const auto* part = partOf(effect);
            return part && part->*of;
        });
    }

    namespace {
        bool isHarmfulEffect(const Unit::Effect& effect) {
            const auto* data = core::data::DataRegistry::global().ability(effect.ability);
            return data && data->isHarmful();
        }
    }

    bool Unit::needsCleansing() const {
        return isSlowed() || isStunned() || std::ranges::any_of(m_effects, isHarmfulEffect);
    }

    void Unit::cleanse() {
        const float before = swingSeconds();
        std::erase_if(m_effects, isHarmfulEffect);
        m_afflictions.slowTicks = 0;
        // It keeps the time after it, in which nothing stuns it again.
        m_afflictions.stunTicks = std::min(m_afflictions.stunTicks, kStunGuardTicks);
        keepSwing(before);
    }

    bool Unit::isLockedByEffect() const {
        return std::ranges::any_of(m_effects, [](const Effect& effect) {
            const auto* data = core::data::DataRegistry::global().ability(effect.ability);
            return data && data->locks();
        });
    }

    float Unit::shield() const noexcept {
        float sum = 0.0f;
        for (const auto& effect : m_effects) sum += effect.shield;
        return sum;
    }

    bool Unit::isInBattle() const {
        const bool strikes = m_animationAction == ActionType::Attack && !isHealing() &&
                             (m_action == ActionType::Attack || m_action == ActionType::Hold);
        return strikes || (m_hp < m_maxHp && m_skills.calmTicks < 2 * sim::kLogicTickHz);
    }

    void Unit::trackAbility() {
        m_cast.restTicks = std::max(0, m_cast.restTicks - 1);
        // Neither one that becomes something else regains any, nor one that has its ability no more.
        if (const auto* own = m_reshaping ? nullptr : ability()) {
            m_cast.mpParts = std::min(own->mpMost * core::data::AbilityData::kPartsPerMp,
                                      m_cast.mpParts + own->mpPartsPerTick);
        }
        if (m_effects.empty()) return;
        const float before = swingSeconds();
        for (auto& effect : m_effects) {
            const auto* part = partOf(effect);
            if (part && part->healPerSecond > 0.0f && ++effect.beat >= sim::kLogicTickHz) {
                effect.beat = 0;
                setHp(m_hp + part->healPerSecond);
            }
            --effect.ticks;
        }
        std::erase_if(m_effects, [](const Effect& effect) { return effect.ticks <= 0; });
        keepSwing(before);
    }

    void Unit::beSlowed(const float share, const float seconds) {
        // The strongest one counts, and the same again only lasts longer.
        if (isSlowed() && share < m_afflictions.slowShare) {
            return;
        }
        const bool same = isSlowed() && share == m_afflictions.slowShare;
        m_afflictions.slowTicks = std::max(same ? m_afflictions.slowTicks : 0, ticksOf(seconds));
        m_afflictions.slowShare = share;
    }

    bool Unit::isLitBy(const int team) const noexcept {
        return std::ranges::contains(m_afflictions.lights, team, &Light::team);
    }

    void Unit::beLit(const int team, const float seconds) {
        const auto known = std::ranges::find(m_afflictions.lights, team, &Light::team);
        if (known == m_afflictions.lights.end()) {
            m_afflictions.lights.push_back({ .team = team, .ticks = ticksOf(seconds) });
        } else {
            known->ticks = std::max(known->ticks, ticksOf(seconds));
        }
    }

    void Unit::beCutShort(const float share, const float seconds) {
        auto& now = m_afflictions;
        // As with slowness: the strongest one counts, and the same again only lasts longer.
        if (isCutShort() && share < now.cutShare) return;
        const bool same = isCutShort() && share == now.cutShare;
        now.cutTicks = std::max(same ? now.cutTicks : 0, ticksOf(seconds));
        now.cutShare = share;
    }

    void Unit::shareAfflictions(const Unit& other) {
        auto& mine = m_afflictions;
        const auto& theirs = other.m_afflictions;
        // As when they are hit: the strongest one counts, and the same again only lasts longer.
        const auto keepStronger = [](float& share, int& ticks, const float otherShare, const int otherTicks) {
            if (otherTicks <= 0 || (ticks > 0 && otherShare < share)) return;
            ticks = ticks > 0 && otherShare == share ? std::max(ticks, otherTicks) : otherTicks;
            share = otherShare;
        };
        for (const auto& mark : theirs.marks) {
            const auto known = std::ranges::find(mine.marks, mark.team, &HuntMark::team);
            if (known == mine.marks.end()) mine.marks.push_back(mark);
        }
        for (const auto& light : theirs.lights) {
            const auto known = std::ranges::find(mine.lights, light.team, &Light::team);
            if (known == mine.lights.end()) mine.lights.push_back(light);
            else known->ticks = std::max(known->ticks, light.ticks);
        }
        const bool worsePoison = theirs.poisonTicks > 0 &&
            (mine.poisonTicks == 0 || theirs.poisonPerSecond > mine.poisonPerSecond);
        if (worsePoison) {
            mine.poisonPerSecond = theirs.poisonPerSecond;
            mine.poisonBeat = theirs.poisonBeat;
        }
        mine.poisonTicks = std::max(mine.poisonTicks, theirs.poisonTicks);
        if (theirs.burnTicks > 0 && (mine.burnTicks == 0 || theirs.burnPerSecond > mine.burnPerSecond)) {
            mine.burnPerSecond = theirs.burnPerSecond;
            mine.burnBeat = theirs.burnBeat;
        }
        mine.burnTicks = std::max(mine.burnTicks, theirs.burnTicks);
        keepStronger(mine.slowShare, mine.slowTicks, theirs.slowShare, theirs.slowTicks);
        keepStronger(mine.cutShare, mine.cutTicks, theirs.cutShare, theirs.cutTicks);
        mine.stunTicks = std::max(mine.stunTicks, theirs.stunTicks);
        for (const auto& effect : other.m_effects) {
            const auto known = std::ranges::find(m_effects, effect.ability, &Effect::ability);
            if (known == m_effects.end()) {
                m_effects.push_back(effect);
            } else {
                known->ticks = std::max(known->ticks, effect.ticks);
                known->shield = std::max(known->shield, effect.shield);
            }
        }
        if (other.m_skills.revealTicks > m_skills.revealTicks) {
            m_skills.revealTicks = other.m_skills.revealTicks;
            m_skills.revealedTo = other.m_skills.revealedTo;
        }
    }

    void Unit::trackAfflictions() {
        if (m_action == ActionType::Dead) {
            return;
        }
        auto& now = m_afflictions;
        for (auto& mark : now.marks) --mark.ticks;
        std::erase_if(now.marks, [](const HuntMark& mark) { return mark.ticks <= 0; });
        now.slowTicks = std::max(0, now.slowTicks - 1);
        now.stunTicks = std::max(0, now.stunTicks - 1);
        now.cutTicks = std::max(0, now.cutTicks - 1);
        for (auto& light : now.lights) --light.ticks;
        std::erase_if(now.lights, [](const Light& light) { return light.ticks <= 0; });
        m_reshapeRest = std::max(0, m_reshapeRest - 1);
        // Once a second, and a new dose does not start that second again. False when it died of it.
        const auto suffer = [this](int& ticks, int& beat, const float perSecond) {
            if (ticks <= 0) {
                beat = 0;
                return true;
            }
            --ticks;
            if (++beat < sim::kLogicTickHz) return true;
            beat = 0;
            return loseHp(perSecond);
        };
        if (!suffer(now.poisonTicks, now.poisonBeat, now.poisonPerSecond) ||
            !suffer(now.burnTicks, now.burnBeat, now.burnPerSecond)) {
            return;
        }
        trackAbility();
        recover();
    }

    void Unit::recover() {
        constexpr int kCalmLimit = 60 * sim::kLogicTickHz;  // nothing asks for more
        m_skills.calmTicks = std::min(m_skills.calmTicks + 1, kCalmLimit);
        const auto& recovery = m_recovery.any() ? m_recovery : m_rest;
        // Burns do not close while they burn.
        if (!recovery.any() || isBurning() || m_hp >= m_maxHp || m_skills.calmTicks < ticksOf(recovery.afterSeconds)) {
            m_skills.recoveryTicks = 0;
        } else if (++m_skills.recoveryTicks >= ticksOf(recovery.everySeconds)) {
            m_skills.recoveryTicks = 0;
            setHp(m_hp + recovery.amount);
        }
    }

    bool Unit::hasStoodFor(const float seconds) const noexcept {
        return m_skills.stillTicks >= ticksOf(seconds);
    }

    bool Unit::isTooClose(const IGameElement& target) const {
        return m_minRange > 0.0f && distanceToBody(target) < sim::Fixed::fromFloat(m_minRange);
    }

    bool Unit::isCharging() const {
        return m_charge.any() && m_skills.cooldownTicks == 0 &&
               (m_skills.lastSpot - m_skills.runFrom).length() >= sim::Fixed::fromFloat(m_charge.distance);
    }

    void Unit::loseCharge() {
        m_skills.runFrom = m_skills.lastSpot;
        m_skills.run = {};
        m_skills.cooldownTicks = ticksOf(m_charge.reuseSeconds);
    }

    void Unit::restSkill(const float seconds) {
        m_skills.cooldownTicks = ticksOf(seconds);
    }

    void Unit::reveal(const int toTeam, const float seconds) {
        m_skills.revealedTo = toTeam;
        m_skills.revealTicks = ticksOf(seconds);
    }

    float Unit::shieldedDamage(const float amount, const core::data::WeaponType weapon, const Vector2D& from) const {
        if (weapon != core::data::WeaponType::Pierce) {
            return amount;
        }
        // What the friends around it keep off comes from everywhere. Of both the stronger one counts.
        const float cut = m_arrival.ticksLeft > 0 ? std::max(m_pierceCut, m_firstMoments.pierceCut) : m_pierceCut;
        const float around = amount * (1.0f - cut);
        if (!m_inShieldWall) {
            return around;
        }
        // In front is up to 60 degrees to either side: cos >= 1/2, squared to stay in whole numbers.
        const auto way = toFixed(from) - toFixed(m_position);
        const std::int64_t wayX = way.x.toInt(), wayY = way.y.toInt();
        const std::int64_t faceX = m_skills.facing.x.raw() >> 6, faceY = m_skills.facing.y.raw() >> 6;
        const std::int64_t along = wayX * faceX + wayY * faceY;
        const bool inFront = along > 0 &&
            4 * along * along >= (wayX * wayX + wayY * wayY) * (faceX * faceX + faceY * faceY);
        return inFront ? std::min(around, amount * (1.0f - m_shieldWall.reduction)) : around;
    }

    void Unit::trackSkills() {
        constexpr int kStillLimit = 10 * sim::kLogicTickHz;  // nothing asks for more
        const bool walks = m_animationAction == ActionType::Move && !isSettling();
        m_skills.foldTicks = std::max(0, m_skills.foldTicks - 1);
        if (walks && isSetUp()) m_skills.foldTicks = ticksOf(m_foldSeconds);
        m_skills.stillTicks = walks ? 0 : std::min(m_skills.stillTicks + 1, kStillLimit);
        if (isSettling() && hasStoodFor(m_settleSeconds)) m_skills.settling = false;
        m_skills.cooldownTicks = std::max(0, m_skills.cooldownTicks - 1);
        m_skills.revealTicks = std::max(0, m_skills.revealTicks - 1);
        m_skills.hasteTicks = std::max(0, m_skills.hasteTicks - 1);
        if (m_arrival.ticksLeft > 0 && --m_arrival.ticksLeft == 0) {
            m_arrival.dashLeft = 0.0f;
            if (!m_firstMoments.firstBlast.any()) m_arrival.fresh = false;
        }
        if (!m_charge.any() && !m_shieldWall.any()) {
            return;
        }

        const sim::FixedVec2 position = toFixed(m_position);
        const sim::FixedVec2 step = position - m_skills.lastSpot;
        const sim::Fixed length = step.length();
        m_skills.lastSpot = position;
        // Longer than any step: it was put here, by the map or by the building it comes out of.
        constexpr sim::Fixed kPlaced = sim::Fixed::fromInt(64);
        if (m_shieldWall.any()) {
            // It takes some way to turn round: a unit steps a little past its goal and comes back.
            constexpr sim::Fixed kTurn = sim::Fixed::fromInt(24);
            const IGameElement* target = walks ? nullptr : attackTarget();
            const sim::FixedVec2 way = target ? toFixed(target->getPosition()) - position : position - m_skills.runFrom;
            const sim::Fixed distance = way.length();
            const bool turns = target ? distance > sim::Fixed {} : walks && length <= kPlaced && distance >= kTurn;
            if (turns) {
                m_skills.facing = { way.x / distance, way.y / distance };
            }
            if (turns || !walks || length > kPlaced) {
                m_skills.runFrom = position;
            }
            return;
        }

        // The run goes on while it swings at the end of it.
        const bool strikes = m_animationAction == ActionType::Attack && m_attackPhase == AttackPhase::PreCast;
        if (!walks && !strikes) {
            m_skills.runFrom = position;
            m_skills.run = {};
            return;
        }
        m_skills.run += length;
        const sim::FixedVec2 way = position - m_skills.runFrom;
        const sim::Fixed ahead = way.length();
        if (length > kPlaced || ahead * sim::Fixed::fromInt(10) < m_skills.run * sim::Fixed::fromInt(9)) {
            m_skills.runFrom = position;  // it turned
            m_skills.run = {};
            return;
        }
        // Only the last stretch counts, or a turn after a long way would not be noticed.
        const sim::Fixed kept = sim::Fixed::fromFloat(m_charge.distance) + sim::Fixed::fromInt(16);
        if (ahead > kept) {
            const sim::Fixed part = kept / ahead;
            m_skills.runFrom = position - way * part;
            m_skills.run = kept;
        }
    }

    void Unit::beginConversion(const type::TypeId target, const Building& building) {
        if (!takesOrders()) return;
        callOffCast();
        idle();
        clearOrderQueue();
        m_attackPhase = AttackPhase::Ready;
        m_conversion = Conversion { .target = target, .building = building.entityId() };
        m_wayLost = false;
        m_action = ActionType::Train;
        m_animationAction = ActionType::Move;
        m_moveTarget = building.getPosition();
        m_finalTargetWorld = m_moveTarget;
    }

    void Unit::endConversion() {
        m_conversion.reset();
        m_wayLost = false;
        if (m_action == ActionType::Dead) return;
        m_gridPath.clear();
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
        resetMoveProgress();
    }

    void Unit::becomeKind(const core::data::UnitStaticData& kind) {
        const float share = m_maxHp > 0.0f ? m_hp / m_maxHp : 1.0f;
        endConversion();
        applyStaticData(kind);
        // A wounded one stays wounded, but nobody dies of it.
        m_hp = std::max(1.0f, m_maxHp * share);
        m_attackPhase = AttackPhase::Ready;
        attackTimer = 0.0f;
        m_attackBonus = 0.0f;
        m_pierceCut = 0.0f;
        m_inShieldWall = false;
        // Whoever sees it goes on seeing it.
        m_cast = {};
        if (const auto* own = ability()) setMp(own->mpAtStart);
        m_skills = { .revealTicks = m_skills.revealTicks, .revealedTo = m_skills.revealedTo };
        m_skills.lastSpot = m_skills.runFrom = toFixed(m_position);
    }

    void Unit::beginReshaping(const Reshaping& change) {
        if (!takesOrders()) return;
        callOffCast();
        idle();
        clearOrderQueue();
        m_attackPhase = AttackPhase::Ready;
        m_reshaping = change;
        m_action = ActionType::Train;
    }

    void Unit::endReshaping() {
        m_reshaping.reset();
        if (m_action == ActionType::Dead) return;
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
        resetMoveProgress();
    }

    void Unit::fuseWith(Unit& other, const core::data::UnitStaticData& kind, const int restTicks) {
        const float hp = m_hp + other.m_hp;
        // Nobody gets its MP back or its ability sooner by this. Only one of the two has one.
        CastState cast = m_ability.valid() ? m_cast : other.m_cast;
        cast.windupTicks = 0;
        endReshaping();
        shareAfflictions(other);
        becomeKind(kind);
        m_cast = cast;
        m_hp = std::min(m_maxHp, hp);
        m_reshapeRest = restTicks;
        other.endReshaping();
        other.m_absorbed = true;
        other.leaveTheMap();
    }

    std::shared_ptr<Unit> Unit::split(const float hp, const int restTicks) {
        const auto& registry = core::data::DataRegistry::global();
        const auto parts = registry.unitOrDefault(m_typeId).fusedFrom;
        const float rest = m_hp - hp;
        endReshaping();
        auto second = std::make_shared<Unit>(parts[1]);
        second->m_teamId = m_teamId;
        second->m_position = m_position;
        second->shareAfflictions(*this);
        // What friends gave it stays with the first one, or a shield would be there twice.
        std::erase_if(second->m_effects, [](const Effect& effect) { return !isHarmfulEffect(effect); });
        const CastState cast = m_cast;
        second->m_hp = std::min(second->m_maxHp, rest);
        second->m_reshapeRest = restTicks;
        becomeKind(registry.unitOrDefault(parts[0]));
        m_cast = m_ability.valid() ? cast : CastState {};
        second->m_cast = second->m_ability.valid() ? cast : CastState {};
        m_hp = std::min(m_maxHp, hp);
        m_reshapeRest = restTicks;
        return second;
    }

    void Unit::walkToConversion(const float dt, const world::GridTransform* tf) {
        const auto* building = m_conversion ? resolveBuilding(m_conversion->building) : nullptr;
        if (!building || building->getAction() == ActionType::Dead || m_conversion->training) {
            m_animationAction = ActionType::Idle;
            return;
        }
        if (m_foldSeconds > 0.0f && isHeldInPlace()) {
            m_animationAction = ActionType::Move;  // it packs up first
            return;
        }
        m_animationAction = walkToWork(*building, kBuildReach, dt, tf) ? ActionType::Idle : ActionType::Move;
    }

    void Unit::breakOffSwing(const float dt) {
        // This cancels a wind-up, but not the recovery from the last blow: a unit must not
        // strike a target that walks away more often than one that stands.
        if (m_attackPhase == AttackPhase::Cooldown) {
            recoverFromSwing(dt);
        } else {
            m_attackPhase = AttackPhase::Ready;
        }
    }

    void Unit::recoverFromSwing(const float dt) {
        attackTimer -= dt;
        if (attackTimer <= 0.f) {
            m_attackPhase = AttackPhase::Ready;
        }
    }

    void Unit::sufferDamage(const float amount, IGameElement* attacker, const core::data::HitKind& hit) {
        if (m_action == ActionType::Dead)
            return;

        // Armor is static unit data and mitigates each hit while still allowing chip damage.
        const float change = (hit.aimed ? effectSum(&core::data::EffectData::damageTaken) : 0.0f) +
                             (hit.shot ? effectSum(&core::data::EffectData::rangedTaken) : 0.0f);
        if (!loseHp(std::max(1.0f, amount - getArmor()) * (1.0f + std::clamp(change, -0.6f, 0.5f)))) {
            return;
        }

        // A healer stays with its friend, and those without a weapon do not strike back.
        if (!attacker || !isEnemyOwner(attacker->getTeamId()) || isHealing() || isUnarmed()) {
            return;
        }
        if (m_action == ActionType::Hold) {
            holdEngage(attacker);
        } else if (isFreeToFight()) {
            beginAttack(attacker, m_attackMoveActive, m_patrolActive);
        } else if (m_action == ActionType::Move && makesNoHeadway() && canAttackTarget(attacker)) {
            // Pinned down, it would only stand there and die. The way goes on after the fight.
            m_orderQueue.push_front({ .type = OrderType::Move, .targetPosition = m_finalTargetWorld });
            beginAttack(attacker, false);
        }
    }

    bool Unit::loseHp(float amount) {
        m_skills.calmTicks = 0;
        for (auto& effect : m_effects) {
            const float kept = std::min(effect.shield, amount);
            effect.shield -= kept;
            amount -= kept;
        }
        std::erase_if(m_effects, [](const Effect& effect) {
            const auto* part = effect.shield <= 0.0f ? partOf(effect) : nullptr;
            return part && part->shield > 0.0f;
        });
        m_hp -= amount;
        if (m_hp > 0.f) {
            return true;
        }
        m_hp = 0.f;
        leaveTheMap();
        return false;
    }

    void Unit::spendLife() {
        if (m_action == ActionType::Dead || m_grave.ticksLeft <= 0 || --m_grave.ticksLeft > 0) return;
        m_hp = 0.f;
        leaveTheMap();
    }

    void Unit::arrive() {
        m_arrival = { .ticksLeft = ticksOf(m_firstMoments.seconds), .omenTicks = ticksOf(m_firstMoments.omenSeconds),
                      .spot = m_position,
                      .fresh = m_firstMoments.firstShotRange > 0.0f || m_firstMoments.firstBlast.any(),
                      .dashLeft = m_firstMoments.dash };
        if (const auto* own = ability()) m_cast.restTicks = ticksOf(own->restAfterArrival);
    }

    void Unit::drinkFrom(const float lostHp) {
        if (m_action == ActionType::Dead) return;
        const float own = std::min(m_drain.most, lostHp * m_drain.share);
        setHp(m_hp + std::floor(std::max(own, lostHp * effectSum(&core::data::EffectData::drink))));
    }

    void Unit::leaveTheMap() {
        m_action = ActionType::Dead;
        m_animationAction = ActionType::Dead;
        callOffCast();
        m_attackTargetId = ecs::InvalidEntityId;
        m_attackRetargetRequested = false;
        clearAttackMoveOrder();
        clearPatrolOrder();
        clearOrderQueue();
        clearGatherState(true);
        m_conversion.reset();
        // A fusion that is broken off this way still has to be paid back: see FusionSystem.
    }

    bool Unit::isFreeToFight() const noexcept {
        // Between two queued orders a unit is idle for a moment only.
        return (m_action == ActionType::Idle && m_orderQueue.empty()) ||
               isAttackMoveSearching() || isPatrolSearching();
    }

    float Unit::getHp() const {
        return m_hp;
    }

    float Unit::getMaxHp() const {
        return m_maxHp;
    }

    float Unit::getAttackDamage() const {
        return attackDamage;
    }

    float Unit::getAttackRange() const {
        return attackRange;
    }

    float Unit::getAttackCooldown() const {
        return attackCooldown;
    }

    float Unit::getMoveSpeed() const {
        // Of what slows it down only the strongest counts, wherever it comes from.
        const float effect = effectSum(&core::data::EffectData::moveSpeed);
        const float slow = isSlowed() ? -m_afflictions.slowShare : 0.0f;
        float change = effect < 0.0f ? std::min(effect, slow) : slow + effect;
        if (m_skills.hasteTicks > 0) change += m_haste.speed;
        if (m_nearRemains) change += m_scent.speed;
        if (m_pursuit.any() && m_action == ActionType::Attack) {
            const auto* prey = dynamic_cast<const Unit*>(attackTarget());
            if (prey && prey->m_hp <= prey->m_maxHp * m_pursuit.hpShare) change += m_pursuit.speed;
        }
        change = std::clamp(change, -0.7f, 0.5f);
        return change == 0.0f ? moveSpeed : moveSpeed * (1.0f + change);
    }

    float Unit::getArmor() const {
        float armor = m_armor;
        if (m_brace.any() && hasStoodFor(m_brace.stillSeconds)) armor += m_brace.armor;
        if (m_lastStand.any() && m_hp <= m_maxHp * m_lastStand.hpShare) armor += m_lastStand.armor;
        if (m_arrival.ticksLeft > 0) armor += m_firstMoments.armor;
        return armor + m_gateArmor + effectSum(&core::data::EffectData::armor);
    }

    float Unit::getSightRange() const noexcept {
        return m_farSight.any() && hasStoodFor(m_farSight.stillSeconds) ? m_farSight.sightRange : m_sightRange;
    }

    float Unit::getAcquisitionRange() const noexcept {
        return std::max(m_acquisitionRange, attackRange);
    }

    float Unit::getCollisionRadius() const noexcept {
        return m_collisionRadius;
    }

    float Unit::getBuildTimeSeconds() const noexcept {
        return m_buildTimeSeconds;
    }

    core::data::WeaponType Unit::getWeaponType() const noexcept {
        return m_weaponType;
    }

    core::data::ArmorType Unit::getArmorType() const noexcept {
        return m_armorType;
    }

    bool Unit::hasResourceDeliveryReady() const noexcept {
        return m_action == ActionType::Gather &&
               gatherState().phase == GatherPhase::DropResource &&
               gatherState().deliveryReady &&
               gatherState().carryingAmount > 0;
    }

    std::optional<Unit::ResourceDelivery> Unit::takeReadyResourceDelivery() {
        if (!hasResourceDeliveryReady()) {
            return std::nullopt;
        }

        ResourceDelivery delivery {
            gatherState().carryingType,
            gatherState().carryingAmount
        };

        mutableGather().carryingAmount = 0;
        mutableGather().deliveryReady = false;

        auto* resource = resolveResource(gatherState().targetResourceId);
        auto* dropOff = resolveBuilding(gatherState().targetDropOffId);
        if (resource &&
            dropOff &&
            resource->getAction() != ActionType::Dead &&
            dropOff->getAction() != ActionType::Dead &&
            resource->reserveGatherSlot(*this)) {
            mutableGather().phase = GatherPhase::MoveToResource;
            mutableGather().gatherProgressSeconds = 0.0f;
            m_animationAction = ActionType::Move;
            m_moveTarget = resource->getPosition();
            m_finalTargetWorld = m_moveTarget;
        } else {
            const auto savedType = gatherState().carryingType;
            const auto savedResource = gatherState().targetResourceId;  // the next one should be close to it
            clearGatherState(false);
            mutableGather().carryingType = savedType;
            mutableGather().targetResourceId = savedResource;
            mutableGather().phase = GatherPhase::NeedNewResource;
            m_animationAction = ActionType::Idle;
        }

        return delivery;
    }

    std::string Unit::displayName() const {
        return m_displayName;
    }

    // ===== IElement / IGameElement 구현 =====

    void Unit::update() {
        // tick은 외부에서 호출
    }

    void Unit::idle() {
        if (!takesOrders()) return;
        m_aside.reset();
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
        m_attackTargetId = ecs::InvalidEntityId;
        m_gridPath.clear();
    }

    Vector2D Unit::getPosition() const {
        return m_position;
    }

    void Unit::setPosition(const Vector2D& pos) {
        m_position = pos;
    }

    void Unit::holdPosition() {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        // A wind-up that an earlier order cut short does not count.
        if (m_action != ActionType::Hold && m_attackPhase == AttackPhase::PreCast) {
            m_attackPhase = AttackPhase::Ready;
        }
        m_action = ActionType::Hold;
        m_animationAction = ActionType::Hold;
        m_attackTargetId = ecs::InvalidEntityId;
        m_gridPath.clear();
    }

    void Unit::setSelected(bool selected) {
        m_state.selected = selected;
    }

    int Unit::getTeamId() const {
        return m_teamId;
    }

    void Unit::setTeamId(int teamId) {
        m_teamId = teamId;
    }

    void Unit::setPath(path::Path p) {
        m_path = std::move(p);
        m_pathIndex = 0;
        // 상태 Move로 전환 등...
    }

    void Unit::setMoveTargetWithPath(const std::vector<path::GridPos>& gridPath,
                                 const Vector2D& finalWorldTarget)
    {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        m_gridPath.clear();
        // PathManager returns the start cell too; movement should begin at the next cell.
        for (std::size_t i = 1; i < gridPath.size(); ++i) {
            m_gridPath.push_back(gridPath[i]);
        }

        m_finalTargetWorld = finalWorldTarget;
        m_moveTarget = finalWorldTarget;
        m_action = ActionType::Move;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
    }

    void Unit::setAttackMoveTargetWithPath(const std::vector<path::GridPos>& gridPath,
                                           const Vector2D& finalWorldTarget)
    {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        m_gridPath.clear();
        for (std::size_t i = 1; i < gridPath.size(); ++i) {
            m_gridPath.push_back(gridPath[i]);
        }

        m_attackMoveActive = true;
        m_attackMoveTarget = finalWorldTarget;
        m_finalTargetWorld = finalWorldTarget;
        m_moveTarget = finalWorldTarget;
        m_action = ActionType::Move;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
    }

    void Unit::setPatrolRouteWithPath(const std::vector<path::GridPos>& gridPath,
                                      const Vector2D& finalWorldTarget,
                                      const Vector2D& from,
                                      const Vector2D& to)
    {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        m_gridPath.clear();
        for (std::size_t i = 1; i < gridPath.size(); ++i) {
            m_gridPath.push_back(gridPath[i]);
        }

        m_patrolActive = true;
        m_patrolStart = from;
        m_patrolEnd = to;
        m_patrolDestination = finalWorldTarget;
        m_patrolHeadingToEnd = true;
        m_finalTargetWorld = finalWorldTarget;
        m_moveTarget = finalWorldTarget;
        m_action = ActionType::Patrol;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
    }

    void Unit::setPatrolTargetWithPath(const std::vector<path::GridPos>& gridPath,
                                       const Vector2D& finalWorldTarget)
    {
        if (!takesOrders() || !m_patrolActive) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        m_gridPath.clear();
        for (std::size_t i = 1; i < gridPath.size(); ++i) {
            m_gridPath.push_back(gridPath[i]);
        }

        m_patrolDestination = finalWorldTarget;
        m_finalTargetWorld = finalWorldTarget;
        m_moveTarget = finalWorldTarget;
        m_action = ActionType::Patrol;
        m_animationAction = ActionType::Move;
        m_attackTargetId = ecs::InvalidEntityId;
    }

    const Vector2D& Unit::finalTargetWorld() const noexcept {
        return m_finalTargetWorld;
    }

    void Unit::enqueueOrder(const UnitOrder& order) {
        if (!takesOrders()) return;
        m_orderQueue.push_back(order);
    }

    void Unit::clearOrderQueue() {
        m_orderQueue.clear();
    }

    bool Unit::hasQueuedOrders() const noexcept {
        return !m_orderQueue.empty();
    }

    std::optional<UnitOrder> Unit::popNextOrder() {
        if (m_orderQueue.empty()) {
            return std::nullopt;
        }

        auto order = m_orderQueue.front();
        m_orderQueue.pop_front();
        return order;
    }

    Unit::RuntimeState Unit::runtimeState() const {
        return RuntimeState {
            .action = m_action,
            .animationAction = m_animationAction,
            .moveTarget = m_moveTarget,
            .finalTargetWorld = m_finalTargetWorld,
            .attackMoveTarget = m_attackMoveTarget,
            .patrolStart = m_patrolStart,
            .patrolEnd = m_patrolEnd,
            .patrolDestination = m_patrolDestination,
            .attackTargetId = m_attackTargetId,
            .buildTargetId = buildState().targetSiteId,
            .attackMoveActive = m_attackMoveActive,
            .patrolActive = m_patrolActive,
            .patrolHeadingToEnd = m_patrolHeadingToEnd,
            .attackRetargetRequested = m_attackRetargetRequested,
            .orderQueue = std::vector<UnitOrder>(m_orderQueue.begin(), m_orderQueue.end()),
            .carryingType = gatherState().carryingType,
            .carryingAmount = gatherState().carryingAmount,
            .maxCarryAmount = gatherState().maxCarryAmount,
            .gatherProgressSeconds = gatherState().gatherProgressSeconds,
            .gatherPhase = gatherState().phase,
            .deliveryReady = gatherState().deliveryReady,
            .targetResourceId = gatherState().targetResourceId,
            .targetDropOffId = gatherState().targetDropOffId,
            .attackPhase = m_attackPhase,
            .attackTimer = attackTimer,
            .progressAnchor = m_progressAnchor,
            .blockedTicks = m_blockedTicks,
            .lingerAnchor = m_lingerAnchor,
            .lingerTicks = m_lingerTicks,
            .aside = m_aside,
            .gridPath = std::vector<path::GridPos>(m_gridPath.begin(), m_gridPath.end()),
            .conversion = m_conversion,
            .skills = m_skills,
            .afflictions = m_afflictions,
            .reshaping = m_reshaping,
            .reshapeRest = m_reshapeRest,
            .grave = m_grave,
            .arrival = m_arrival,
            .cast = m_cast,
            .effects = m_effects
        };
    }

    void Unit::restoreRuntimeState(const RuntimeState& state) {
        m_action = state.action;
        m_animationAction = state.animationAction;
        m_moveTarget = state.moveTarget;
        m_finalTargetWorld = state.finalTargetWorld;
        m_attackMoveTarget = state.attackMoveTarget;
        m_patrolStart = state.patrolStart;
        m_patrolEnd = state.patrolEnd;
        m_patrolDestination = state.patrolDestination;
        m_attackTargetId = state.attackTargetId;
        // 건설할 수 없는 유닛의 저장값은 항상 InvalidEntityId 이므로
        // 건너뛰어도 복원 결과가 같다.
        if (canBuild()) {
            mutableBuild().targetSiteId = state.buildTargetId;
        }
        m_attackMoveActive = state.attackMoveActive;
        m_patrolActive = state.patrolActive;
        m_patrolHeadingToEnd = state.patrolHeadingToEnd;
        m_attackRetargetRequested = state.attackRetargetRequested;
        m_orderQueue = std::deque<UnitOrder>(state.orderQueue.begin(), state.orderQueue.end());
        // 채집할 수 없는 유닛은 채집 상태를 가질 수 없다. 그런 유닛의 저장값은
        // 항상 기본값이므로 건너뛰어도 복원 결과가 같다.
        if (canGather()) {
            mutableGather() = GatherComponent {
                .targetResourceId = state.targetResourceId,
                .targetDropOffId = state.targetDropOffId,
                .carryingType = state.carryingType,
                .carryingAmount = state.carryingAmount,
                .maxCarryAmount = state.maxCarryAmount,
                .gatherProgressSeconds = state.gatherProgressSeconds,
                .phase = state.gatherPhase,
                .deliveryReady = state.deliveryReady
            };
        }
        m_attackPhase = state.attackPhase;
        attackTimer = state.attackTimer;
        m_progressAnchor = state.progressAnchor;
        m_blockedTicks = state.blockedTicks;
        m_lingerAnchor = state.lingerAnchor;
        m_lingerTicks = state.lingerTicks;
        m_aside = state.aside;
        m_conversion = state.conversion;
        m_skills = state.skills;
        m_afflictions = state.afflictions;
        m_reshaping = state.reshaping;
        m_reshapeRest = state.reshapeRest;
        m_grave = state.grave;
        m_arrival = state.arrival;
        m_cast = state.cast;
        m_effects = state.effects;
        m_gridPath = std::deque<path::GridPos>(state.gridPath.begin(), state.gridPath.end());

        if (m_action == ActionType::Gather &&
            (gatherState().phase == GatherPhase::MoveToResource ||
             gatherState().phase == GatherPhase::Gathering)) {
            if (auto* resource = resolveResource(gatherState().targetResourceId)) {
                resource->reserveGatherSlot(*this);
            }
        }
    }


    void Unit::stop() {
        if (!takesOrders()) return;
        m_attackRetargetRequested = false;
        clearGatherState(true);
        clearAttackMoveOrder();
        clearPatrolOrder();
        m_action = ActionType::Idle;
        m_animationAction = ActionType::Idle;
        m_attackTargetId = ecs::InvalidEntityId;
        m_gridPath.clear();
        // Every fresh order goes through stop(), so time spent blocked under the
        // previous order never counts against the new one.
        resetMoveProgress();
        m_aside.reset();
    }

    const GameState& Unit::state() const {
        return m_state;
    }

    void Unit::gather(IGameElement* resource) {
        gather(dynamic_cast<ResourceNode*>(resource), nullptr);
    }

    void Unit::gather(ResourceNode* resource, Building* dropOff) {
        if (!takesOrders()) return;

        m_attackRetargetRequested = false;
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
            .deliveryReady = false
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
                mutableGather().gatherProgressSeconds += dt;
                if (gatherState().gatherProgressSeconds < resource->gatherDurationSeconds()) {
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
            *m_gather = GatherComponent {};
        }
        // The route led to the job. Callers that start a walk of their own set theirs later.
        m_gridPath.clear();
        // Every action-transition entry point clears gather state, so cancelling an
        // in-progress build order here keeps the two worker jobs mutually exclusive.
        // buildAt() reassigns the build target after its own clearGatherState() call.
        clearBuildTarget();
    }

    void Unit::clearAttackMoveOrder() {
        m_attackMoveActive = false;
        m_attackMoveTarget = {};
    }

    void Unit::clearPatrolOrder() {
        m_patrolActive = false;
        m_patrolStart = {};
        m_patrolEnd = {};
        m_patrolDestination = {};
        m_patrolHeadingToEnd = true;
    }

    void Unit::advancePatrolDestination() {
        if (!m_patrolActive) {
            return;
        }

        m_patrolHeadingToEnd = !m_patrolHeadingToEnd;
        m_patrolDestination = m_patrolHeadingToEnd ? m_patrolEnd : m_patrolStart;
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

    bool Unit::isAttackMoveActive() const noexcept {
        return m_attackMoveActive;
    }

    bool Unit::isAttackMoveSearching() const noexcept {
        return m_attackMoveActive &&
               (m_action == ActionType::Move || m_action == ActionType::Idle);
    }

    bool Unit::needsAttackMoveResume() const noexcept {
        if (!m_attackMoveActive || m_action != ActionType::Idle) {
            return false;
        }

        constexpr float kResumeEpsilonSq = 4.0f;
        return distanceSq(m_position, m_attackMoveTarget) > kResumeEpsilonSq;
    }

    bool Unit::isHoldingPosition() const noexcept {
        return m_action == ActionType::Hold;
    }

    bool Unit::isPatrolActive() const noexcept {
        return m_patrolActive;
    }

    bool Unit::isPatrolSearching() const noexcept {
        return m_patrolActive &&
               (m_action == ActionType::Patrol || m_action == ActionType::Idle);
    }

    bool Unit::needsPatrolResume() const noexcept {
        return m_patrolActive && m_action == ActionType::Idle;
    }

    bool Unit::needsAttackRetarget() const noexcept {
        return m_attackRetargetRequested &&
               m_action == ActionType::Idle &&
               !m_attackMoveActive &&
               !m_patrolActive;
    }

    void Unit::clearAttackRetarget() noexcept {
        m_attackRetargetRequested = false;
    }

    const Vector2D& Unit::attackMoveTarget() const noexcept {
        return m_attackMoveTarget;
    }

    const Vector2D& Unit::patrolDestination() const noexcept {
        return m_patrolDestination;
    }

    ResourceNode::ResourceType Unit::targetGatherType() const noexcept {
        return gatherState().carryingType;
    }

    ecs::EntityId Unit::targetResourceId() const noexcept {
        return gatherState().targetResourceId;
    }

    void Unit::setNextResource(const ResourceNode& resource) {
        if (isReturningCargo()) {
            mutableGather().targetResourceId = resource.entityId();
        }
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
