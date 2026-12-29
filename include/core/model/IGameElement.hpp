//
// Created by black on 26. 1. 4..
//

#pragma once
#include <functional>
#include <memory>
#include <string>
#include "IElement.hpp"
#include "State.hpp"
#include "Vector2D.hpp"
#include "core/data/CombatTypes.hpp"
#include "core/ecs/EntityId.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::model {
    enum class ActionType {
        Idle,
        Move,
        Attack,
        Stop,
        Hold,
        Patrol,
        Gather,
        Build,
        Cast,
        Dead,
        Train  // becomes another kind of unit at a building; last, so that saved numbers stay
    };

    namespace TeamId {
        constexpr int Neutral = 0;
        constexpr int Player  = 1;
        constexpr int Enemy   = 2;
    }

    class IGameElement : public IElement, public std::enable_shared_from_this<IGameElement>  {
    public:
        virtual ~IGameElement() = default;

        // ⏱ 로직
        virtual void tick(float dt) = 0;
        virtual const GameState& state() const = 0;

        // ===============================
        // 🎮 Action Interface
        // ===============================

        // 기본
        virtual void idle() = 0;
        virtual void stop() = 0;

        // 이동
        virtual void moveTo(const Vector2D& target) = 0;
        virtual void patrol(const Vector2D& a, const Vector2D& b) = 0;
        virtual void holdPosition() = 0;

        // 전투
        virtual void attack(IGameElement* target) = 0;
        virtual void attackMove(const Vector2D& target) = 0;
        virtual void takeDamage(float amount, IGameElement* attacker) = 0;
        // The same, for one that is hurt more by some hits than by others.
        virtual void sufferDamage(const float amount, IGameElement* attacker, const data::HitKind&) {
            takeDamage(amount, attacker);
        }
        // A shot landed here. Shots pass no attacker to takeDamage, which strikes back at once:
        // the shooter may be out of reach, so going after it is up to CombatSystem.
        virtual void noticeShot(ecs::EntityId /*shooter*/) {}
        // What is left of a hit that comes from `from`, before the armor takes its part.
        virtual float shieldedDamage(const float amount, data::WeaponType, const Vector2D& /*from*/) const {
            return amount;
        }


        // 작업
        virtual void gather(IGameElement* resource) = 0;
        virtual void build(int buildingType, const Vector2D& pos) = 0;

        // 스킬
        virtual void cast(int skillId, const Vector2D& target) = 0;

        // 상태
        virtual ActionType getAction() const = 0;
        virtual void setSelected(bool selected) = 0;

        // 이름 및 자원
        virtual std::string displayName() const { return "Element"; }
        virtual bool tryGather(int&) { return false; }
        virtual int resourceType() const { return -1; }

        // 팀
        virtual int getTeamId() const { return TeamId::Neutral; }
        virtual void setTeamId(int) {}

        // 전투 상성: 받는 쪽의 장갑 타입 (기본 Unarmored, Unit/Building이 오버라이드)
        virtual data::ArmorType armorType() const { return data::ArmorType::Unarmored; }

        // 점유 레이어 (지상/공중). 공격 측의 지상/공중 공격 가능 여부 판정에 쓰인다.
        // 기본 Ground (건물·자원 포함); 공중 유닛만 오버라이드.
        virtual data::MovementDomain movementDomain() const { return data::MovementDomain::Ground; }

        // 공격 사거리는 대상의 중심이 아니라 몸의 가장자리까지 잰다. 몸은 충돌 판정과
        // 같은 모양이다: 유닛은 원(attackHitRadius), 건물은 풋프린트 사각형
        // (bodyHalfExtents). 둘 다 월드 단위이고 기본값은 점(0)이다.
        // 판정은 Unit::isInWeaponRange 한 곳에서만 한다.
        virtual float attackHitRadius() const noexcept { return 0.f; }
        // 건물과 자원의 풋프린트 절반 크기. 유닛은 0 이다. 타일 크기를 알아야 하므로
        // GameWorld 가 월드에 넣을 때 정한다. 일꾼이 돌아갈 장애물이기도 하다.
        sim::FixedVec2 bodyHalfExtents() const noexcept { return m_bodyHalfExtents; }
        void setBodyHalfExtents(const sim::FixedVec2 halfExtents) noexcept { m_bodyHalfExtents = halfExtents; }

        // 엔티티 핸들 (GameWorld가 addElement 시 부여)
        ecs::EntityId entityId() const noexcept { return m_entityId; }
        void setEntityId(const ecs::EntityId id) noexcept { m_entityId = id; }
        // GameWorld가 주입하는 리졸버. 타겟 EntityId를 살아있는 요소 포인터로
        // 되돌리는 데 쓰며, 타겟을 갖지 않는 요소는 기본 no-op.
        virtual void setEntityResolver(std::function<IGameElement*(ecs::EntityId)>) {}

        // A hit straight at this one, `from` the place it came from. Blasts and whatever goes on
        // hurting call takeDamage instead: they mark nobody and set nothing off.
        void takeHit(const float damage, const data::WeaponType weapon, const Vector2D& from,
                     const int team, const data::Blow& blow, IGameElement* attacker) {
            const float extra = sufferBlow(blow, team);
            // Only a shot comes without its attacker (see noticeShot).
            sufferDamage(shieldedDamage(damage, weapon, from) * data::damageMultiplier(weapon, armorType()) + extra,
                         attacker, { .aimed = true, .shot = !attacker && weapon != data::WeaponType::Siege });
        }

        // GameWorld가 주입하는 원거리 발사 콜백 (origin, target, damage, weapon, team).
        // 원거리 유닛이 발사 시점에 호출; 그 외 요소는 기본 no-op.
        using ProjectileSpawner = std::function<void(
            const Vector2D&, IGameElement*, float, data::WeaponType, int, data::SplashRadii,
            const std::string&, const data::Blow&)>;
        virtual void setProjectileSpawner(ProjectileSpawner) {}

        // Injected by GameWorld: true when two owner ids are enemies (different
        // alliances). Elements that never fight ignore it.
        using RelationQuery = std::function<bool(int, int)>;
        virtual void setRelationQuery(RelationQuery) {}

    protected:
        // What the blow does besides its damage; returns the damage that comes on top.
        virtual float sufferBlow(const data::Blow&, int /*team*/) { return 0.0f; }

        ecs::EntityId m_entityId { ecs::InvalidEntityId };
        sim::FixedVec2 m_bodyHalfExtents {};
    };

}
