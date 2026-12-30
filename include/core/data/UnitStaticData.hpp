#pragma once

#include <array>
#include <string>

#include "core/data/CombatTypes.hpp"
#include "core/sim/Fixed.hpp"
#include "core/type/TypeId.hpp"
#include "core/data/TechTree.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/UnitType.hpp"

namespace rts::core::data {
    // Makes the friends around a unit stronger, itself included.
    struct AuraData {
        float radius { 0.0f };       // world units, from center to center
        float attackBonus { 0.0f };  // damage added to every hit, before the armor type counts
        float pierceCut { 0.0f };    // part of pierce damage it keeps off
        float stillSeconds { 0.0f }; // it works only while its bearer has stood that long

        constexpr bool any() const noexcept { return radius > 0.0f; }
    };

    // A run straight ahead that ends in a harder blow.
    struct ChargeData {
        float distance { 0.0f };      // run-up in world units
        float bonus { 0.0f };         // damage added to the blow at its end
        float reuseSeconds { 0.0f };  // until it can charge again
        float stunSeconds { 0.0f };   // the one it hits stands still that long; not a machine

        constexpr bool any() const noexcept { return distance > 0.0f; }
    };

    // Soldiers with shields that stand together take less damage from arrows in front of them.
    struct ShieldWallData {
        float radius { 0.0f };        // to the next one of the wall; 0: it needs nobody beside it
        float stillSeconds { 0.0f };  // how long both have to stand first
        float reduction { 0.0f };     // part of pierce damage it keeps off

        constexpr bool any() const noexcept { return reduction > 0.0f; }
    };

    // The first enemy it hits stays in sight of its player for a while.
    struct RevealData {
        float seconds { 0.0f };
        float reuseSeconds { 0.0f };
        bool onlyMarked { false };  // only those with a hunting mark of its player

        constexpr bool any() const noexcept { return seconds > 0.0f; }
    };

    // Soldiers of different kinds that go for the same enemy: the second kind to hit it within the
    // time of the mark does more damage. The same for everybody who hunts, so it stands once in units.json.
    struct HuntRule {
        float markSeconds { 0.0f };
        float bonus { 0.0f };          // damage added to the blow of the second kind, whatever it hits
        float immuneSeconds { 0.0f };  // until the same player can mark that enemy again
    };

    // How a worker gets resources home. Without any of these it walks there and back at the usual speed.
    struct GatheringData {
        // Stays beside the resource and sends what it takes from there. It keeps its place all the time.
        float transmitSeconds { 0.0f };  // 0: it carries
        int takes { 0 };                 // from the resource
        int gives { 0 };                 // to its player; the rest is lost
        // Speed at the resource with one, two, and three or more of its side at work there. Where all
        // the places are taken the last one counts, as no more can come.
        std::array<int, 3> crewPercent { 100, 100, 100 };
        // Speed once it has worked so long at the same resource. Trips home do not cool it down.
        float warmUpSeconds { 0.0f };
        int warmPercent { 100 };
        // Calls a worker for a while (RemainsSystem).
        type::TypeId laborer {};
        int laborerRemains { 0 };
        int mostLaborers { 0 };          // of one player

        constexpr bool transmits() const noexcept { return transmitSeconds > 0.0f; }
        constexpr bool worksInCrew() const noexcept { return crewPercent != std::array { 100, 100, 100 }; }
        constexpr bool keepsTime() const noexcept { return worksInCrew() || warmUpSeconds > 0.0f; }
    };

    // Goes on hurting whoever it hits: poison only the living, fire everybody. Another hit begins it
    // anew and adds nothing.
    struct PoisonData {
        float perSecond { 0.0f };
        float seconds { 0.0f };

        constexpr bool any() const noexcept { return perSecond > 0.0f; }
    };

    // Whoever it hits walks more slowly.
    struct SlowData {
        float share { 0.0f };         // of the speed, taken away
        float seconds { 0.0f };
        float reuseSeconds { 0.0f };  // 0: with every hit
        bool onlyAir { false };
        bool onlyMarked { false };    // only those with a hunting mark of its player
        int everyHits { 0 };          // above 0: only each of that many hits, in place of reuseSeconds

        constexpr bool any() const noexcept { return share > 0.0f; }
    };

    // Lights up the nearest enemy unit by itself, whatever it does. That does not show it in the
    // fog; UnitStaticData::rangeVsLit says who makes something of it.
    struct LightData {
        float radius { 0.0f };
        float seconds { 0.0f };
        float everySeconds { 0.0f };

        constexpr bool any() const noexcept { return radius > 0.0f; }
    };

    // Runs faster for a moment after each shot.
    struct HasteData {
        float seconds { 0.0f };
        float speed { 0.0f };  // added share of its own speed

        constexpr bool any() const noexcept { return speed > 0.0f; }
    };

    // Takes blows better while it stands.
    struct BraceData {
        float stillSeconds { 0.0f };
        float armor { 0.0f };
        bool steady { false };  // nothing stuns it or pushes it aside

        constexpr bool any() const noexcept { return armor > 0.0f || steady; }
    };

    // Sees farther while it stands.
    struct FarSightData {
        float stillSeconds { 0.0f };
        float sightRange { 0.0f };  // in place of its own, in the same tiles

        constexpr bool any() const noexcept { return sightRange > 0.0f; }
    };

    // Gives HP back to a machine with each swing, at the range and the speed of an attack.
    struct RepairData {
        float amount { 0.0f };
        bool flyers { false };  // those at a dock too (BuildingStaticData::dockRadius)

        constexpr bool any() const noexcept { return amount > 0.0f; }
    };

    // What repairing costs and how many can work on the same machine. The same for everybody who
    // repairs, so it stands once in units.json.
    struct RepairRule {
        int hpPerGold { 1 };
        int hpPerMana { 1 };
        int maxHelpers { 1 };
    };

    // From time to time something bursts where its target stands, and all enemies around that it
    // could attack suffer from it.
    struct BurstData {
        float radius { 0.0f };
        float seconds { 0.0f };
        float everySeconds { 0.0f };
        float slowShare { 0.0f };
        float rangeCut { 0.0f };  // share of the range of shooters it takes away, siege weapons aside

        constexpr bool any() const noexcept { return radius > 0.0f; }
    };

    // Each `everyHits`th blow on buildings does more damage, whatever the armor.
    struct BreachData {
        int everyHits { 0 };
        float bonus { 0.0f };

        constexpr bool any() const noexcept { return everyHits > 0; }
    };

    // Two spirits that stand together become one and part again (UnitStaticData::fusedFrom). The
    // same for all of them, so it stands once in units.json. How long it takes to become one is
    // the buildTimeSeconds of what comes of it.
    struct FusionRule {
        float reach { 0.0f };         // between the two, from center to center
        float splitSeconds { 0.0f };
        float restSeconds { 0.0f };   // after either, until the next one
    };

    // Runs faster after an enemy that has little HP left.
    struct PursuitData {
        float hpShare { 0.0f };
        float speed { 0.0f };  // added share of its own speed

        constexpr bool any() const noexcept { return speed > 0.0f; }
    };

    // Gets HP back as long as nothing hurts it.
    struct RecoveryData {
        float amount { 0.0f };
        float everySeconds { 0.0f };
        float afterSeconds { 0.0f };  // since it was hurt last
        sim::Fixed percent {};        // of its highest HP, on top of `amount`

        constexpr sim::Fixed of(const sim::Fixed maxHp) const noexcept {
            return sim::Fixed::fromFloat(amount) + sim::percentOf(maxHp, percent);
        }
        constexpr bool any() const noexcept { return amount > 0.0f || percent > sim::Fixed {}; }
    };

    // What those who fell leave on the ground (world::Remains). The same for everybody, so it stands
    // once in units.json.
    struct RemainsRule {
        float seconds { 0.0f };  // until they are gone
        int mostStored { 0 };    // that a player can keep at home
    };

    // Raises remains near it as soldiers that last for a while, by itself and only in a fight.
    struct SummonData {
        ::rts::core::type::TypeId kind {};
        float radius { 0.0f };
        float everySeconds { 0.0f };
        int mostEach { 0 };   // of one that summons, at the same time
        int mostInAll { 0 };  // of one player

        constexpr bool any() const noexcept { return radius > 0.0f; }
    };

    // Gets back a part of the HP that its own blows and shots really take from enemy soldiers.
    struct DrainData {
        float share { 0.0f };
        float most { 0.0f };  // with one blow, however many it hits

        constexpr bool any() const noexcept { return share > 0.0f; }
    };

    // Runs faster near remains, whoever left them.
    struct ScentData {
        float radius { 0.0f };
        float speed { 0.0f };  // added share of its own speed

        constexpr bool any() const noexcept { return speed > 0.0f; }
    };

    // Takes blows better once it has little HP left.
    struct LastStandData {
        float hpShare { 0.0f };
        float armor { 0.0f };

        constexpr bool any() const noexcept { return armor > 0.0f; }
    };

    // What one that comes out of a rift can do at first (RiftSystem). One that the throne calls in
    // has none of it.
    struct ArrivalData {
        float seconds { 0.0f };         // how long the first four last
        float armor { 0.0f };
        float pierceCut { 0.0f };       // part of pierce damage it keeps off
        float firstShotRange { 0.0f };  // added to its range until its first shot
        float dash { 0.0f };            // way it runs at an enemy much faster, once
        // The first blow on the ground spreads like that, in place of what its blows do.
        SplashRadii firstBlast {};
        // So long after it came something happens to the enemies on the ground around the place
        // where it came out, if it still lives.
        float omenSeconds { 0.0f };
        float radius { 0.0f };
        float slowShare { 0.0f };
        float slowSeconds { 0.0f };
        float damage { 0.0f };          // of its weapon type
        float buildingShare { 1.0f };   // of that damage, for buildings
    };

    // Takes blows better near a rift gate of its own or of an ally. A second gate adds nothing.
    struct NearGateData {
        float radius { 0.0f };  // world units, from center to center
        float armor { 0.0f };

        constexpr bool any() const noexcept { return armor > 0.0f; }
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
        GatheringData gathering {};
        // False for one that never gets HP back, whoever tries: not by healers, zones, repairs or itself.
        bool canBeHealed { true };
        RepairData repair {};
        AuraData aura {};
        unsigned char tags { static_cast<unsigned char>(UnitTag::Living) };  // UnitTag bits
        // Has to stand this long before it strikes: a machine sets itself up, a crossbow aims.
        float settleSeconds { 0.0f };
        // Above 0 it cannot break that off, and it takes this long to pack up before it moves again.
        float foldSeconds { 0.0f };
        float minRange { 0.0f };      // to the edge of the target's body; nothing closer can be hit
        float bonusVsAir { 0.0f };    // damage added against flyers, before the armor type counts
        bool prefersAir { false };    // looks for flyers first
        ChargeData charge {};
        bool stopsCharges { false };  // its blow ends the charge of the one it hits
        ShieldWallData shieldWall {};
        RevealData reveal {};
        // What it hunts as; soldiers of the same one do not add to each other. Empty: it does not hunt.
        // What it does for MP (DataRegistry::ability); invalid for a unit without any.
        ::rts::core::type::TypeId ability {};
        AttackLine attackLine { AttackLine::None };
        ::rts::core::type::TypeId huntsAs {};
        PoisonData poison {};
        PoisonData burn {};
        SlowData slow {};
        PursuitData pursuit {};
        RecoveryData recovery {};
        LightData light {};
        float rangeVsLit { 0.0f };    // added against those a friend's light is on
        HasteData haste {};
        BraceData brace {};
        FarSightData farSight {};
        BurstData burst {};
        BreachData breach {};
        float wreckingHaste { 0.0f };  // part of the cooldown it saves from the second blow on a building on
        int hauls { 0 };               // remains it collects by itself and has room for
        SummonData summons {};
        float lifeSeconds { 0.0f };    // above 0 it is gone after that
        DrainData drain {};
        ScentData scent {};
        LastStandData lastStand {};
        // It waits as a pact of its player when its training is done, until a throne or a rift gate
        // lets it out (world::Pacts).
        bool isPact { false };
        ArrivalData arrival {};
        NearGateData nearGate {};
        int unitsPerOrder { 1 };       // come out together; goldCost and manaCost are for all of them, foodCost for one
        // The kind this one is made of. A building that produces it turns one of those into it;
        // goldCost and manaCost come on top of theirs, foodCost is the whole of it.
        ::rts::core::type::TypeId convertsFrom {};
        // It is that kind with other equipment, so any kind with this flag that is made of the same
        // one can become it as well.
        bool isRefit { false };
        // The two kinds that become this one when they join in the field. No building makes it;
        // goldCost and manaCost come on top of theirs.
        std::array<::rts::core::type::TypeId, 2> fusedFrom {};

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
        int manaCost { 0 };
        int foodCost { 0 };

        ::rts::core::model::Cost cost() const {
            return { goldCost, manaCost, foodCost * unitsPerOrder };
        }
        bool isFusion() const noexcept { return fusedFrom[0].valid(); }
        // Soldiers without a weapon help the others and stay behind them.
        bool isUnarmed() const noexcept { return attackDamage <= 0.0f; }
        bool has(const UnitTag tag) const noexcept { return (tags & static_cast<unsigned char>(tag)) != 0; }
        bool usesRemains() const noexcept { return hauls > 0 || summons.any(); }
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
            .manaCost = 0,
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
            .manaCost = 35,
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
            .manaCost = 0,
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
        data.manaCost = 0;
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
