#pragma once

#include <string>

#include "core/data/CombatTypes.hpp"
#include "core/type/TypeId.hpp"
#include "core/data/TechTree.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/UnitType.hpp"

namespace rts::core::data {
    // Makes the friends around a unit stronger, itself included.
    struct AuraData {
        float radius { 0.0f };       // world units, from center to center
        float attackBonus { 0.0f };  // damage added to every hit, before the armor type counts

        constexpr bool any() const noexcept { return radius > 0.0f; }
    };

    struct UnitStaticData {
        std::string displayName { "Unit" };
        // HUD selection portrait (Tiny Swords-relative path); empty = generic fallback.
        std::string portrait {};
        float maxHp { 100.0f };
        float attackDamage { 10.0f };
        float attackRange { 80.0f };
        float attackCooldown { 0.8f };
        float moveSpeed { 120.0f };
        float armor { 0.0f };
        // Reveal radius in 64px picture tiles, whatever the tileSize of the map.
        float sightRange { 8.0f };
        // How far away (world units) the unit notices an enemy it may fight without an order.
        // A longer attackRange counts instead.
        float acquisitionRange { 320.0f };
        float collisionRadius { 28.0f };
        float buildTimeSeconds { 8.0f };
        WeaponType weaponType { WeaponType::Normal };
        ArmorType armorType { ArmorType::Light };
        SplashRadii splash {};  // ranged attacks splash when outer > 0
        MovementDomain domain { MovementDomain::Ground };  // layer this unit occupies
        bool attacksGround { true };   // can target Ground-domain enemies
        bool attacksAir { true };      // can target Air-domain enemies
        // HP given back to a wounded friend with each swing, at the range and the speed of an
        // attack. 0: the unit cannot heal.
        float healAmount { 0.0f };
        AuraData aura {};

        // ── 능력 (capability) ──────────────────────────────────────────────
        // "일꾼인가"가 아니라 "무엇을 할 수 있는가"를 묻기 위한 플래그.
        // 일꾼도 공격력이 있어 명령하면 싸우므로, "공격 가능"과 "스스로 교전"과
        // "병력 집계"는 서로 다른 질문이다. docs/13-ROLE-SURVEY.md 2.1
        bool canGather { false };           // 자원을 채집할 수 있다
        bool canBuild { false };            // 건물을 짓고 수리할 수 있다
        bool autoAcquiresTargets { true };  // idle 상태에서 스스로 적을 찾아 교전한다
        bool countsAsArmy { true };         // 병력 수(army) 집계에 포함된다

        // 이 데이터의 문자열 id 핸들. DataRegistry 가 시드·로드 시에 채운다.
        // 유닛의 종류를 말하는 값은 이것뿐이다. 데이터에만 있는 유닛에는 enum 이 없다.
        ::rts::core::type::TypeId typeId {};
        Requirement requirement {};    // tech gate to produce this unit
        int goldCost { 0 };
        int woodCost { 0 };
        int foodCost { 0 };

        ::rts::core::model::Cost cost() const {
            return { goldCost, woodCost, foodCost };
        }
    };

    inline UnitStaticData warriorUnitStaticData() {
        return UnitStaticData {
            .displayName = "Warrior",
            .portrait = "UI Elements/UI Elements/Human Avatars/Avatars_02.png",
            .maxHp = 120.0f,
            .attackDamage = 12.0f,
            .attackRange = 80.0f,
            .attackCooldown = 0.75f,
            .moveSpeed = 120.0f,
            .armor = 1.0f,
            .sightRange = 8.0f,
            .collisionRadius = 28.0f,
            .buildTimeSeconds = 8.0f,
            .weaponType = WeaponType::Normal,
            .armorType = ArmorType::Heavy,
            .goldCost = 75,
            .woodCost = 0,
            .foodCost = 1
        };
    }

    inline UnitStaticData archerUnitStaticData() {
        return UnitStaticData {
            .displayName = "Archer",
            .portrait = "UI Elements/UI Elements/Human Avatars/Avatars_03.png",
            .maxHp = 80.0f,
            .attackDamage = 9.0f,
            .attackRange = 180.0f,
            .attackCooldown = 0.9f,
            .moveSpeed = 115.0f,
            .armor = 0.0f,
            .sightRange = 9.0f,
            .collisionRadius = 26.0f,
            .buildTimeSeconds = 9.0f,
            .weaponType = WeaponType::Pierce,
            .armorType = ArmorType::Light,
            .goldCost = 60,
            .woodCost = 35,
            .foodCost = 1
        };
    }

    inline UnitStaticData workerUnitStaticData() {
        return UnitStaticData {
            .displayName = "Worker",
            .portrait = "UI Elements/UI Elements/Human Avatars/Avatars_01.png",
            .maxHp = 70.0f,
            .attackDamage = 4.0f,
            .attackRange = 48.0f,
            .attackCooldown = 1.0f,
            .moveSpeed = 110.0f,
            .armor = 0.0f,
            .sightRange = 7.0f,
            .collisionRadius = 26.0f,
            .buildTimeSeconds = 12.0f,
            .weaponType = WeaponType::Normal,
            .armorType = ArmorType::Light,
            .canGather = true,
            .canBuild = true,
            .autoAcquiresTargets = false,
            .countsAsArmy = false,
            .goldCost = 50,
            .woodCost = 0,
            .foodCost = 1
        };
    }

    inline UnitStaticData marineUnitStaticData() {
        auto data = archerUnitStaticData();
        data.displayName = "Marine";
        data.portrait = "UI Elements/UI Elements/Human Avatars/Avatars_04.png";
        data.attackDamage = 8.0f;
        data.attackRange = 150.0f;
        data.buildTimeSeconds = 8.0f;
        data.goldCost = 50;
        data.woodCost = 0;
        data.splash = { 24.0f, 40.0f, 56.0f };  // marine shots splash on impact
        return data;
    }

    // Built-in fallback table used to seed the DataRegistry and as a safety net
    // when no JSON override exists for a type.
    inline UnitStaticData defaultUnitStaticDataFor(const ::rts::UnitType type) {
        switch (type) {
            case ::rts::UnitType::Marine:
                return marineUnitStaticData();
            case ::rts::UnitType::Warrior:
                return warriorUnitStaticData();
            case ::rts::UnitType::Archer:
                return archerUnitStaticData();
            case ::rts::UnitType::Worker:
                return workerUnitStaticData();
        }

        return warriorUnitStaticData();
    }

    // Registry-backed lookup (data/units.json overrides the defaults). Defined
    // in DataRegistry.cpp.
    UnitStaticData unitStaticDataFor(::rts::UnitType type);
}

namespace rts::data {
    using ::rts::core::data::UnitStaticData;
}

namespace rts::unit {
    using ::rts::core::data::UnitStaticData;
}
