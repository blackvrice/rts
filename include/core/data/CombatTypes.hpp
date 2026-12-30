#pragma once

#include "core/type/TypeId.hpp"

namespace rts::core::data {
    // Who struck, for what a hit does besides its damage. A shot carries it along, since the one
    // that sent it may be dead by the time it lands.
    struct Blow {
        ::rts::core::type::TypeId kind {};  // the kind of unit; invalid: nothing but damage
        bool special { false };             // the skill that has to rest between two uses was ready
    };

    // The research that makes the blows of a unit stronger. Named for every kind in the data, since neither
    // its range nor what it can hit tells.
    enum class AttackLine : unsigned char { None, Melee, Ranged, Air };

    // How damage reached somebody, for what makes only some of it stronger or weaker.
    struct HitKind {
        bool aimed { false };  // at this one: neither a blast nor something that goes on hurting
        bool shot { false };   // from afar, but not by a siege weapon
        bool skill { false };  // an ability or a descent, which no research keeps off
    };

    // What a unit is made of, one bit each. Skills ask for these instead of the armor type
    // (ADR-0022): only machines are repaired, only the living leave remains, and so on.
    enum class UnitTag : unsigned char {
        Living = 1, Machine = 2, Undead = 4, Spirit = 8, Summoned = 16, Fairy = 32,
        Construct = 64  // neither flesh nor machine: only the building that makes it mends it
    };

    // Damage class of an attack.
    enum class WeaponType { Normal, Pierce, Siege, Magic };
    // Defensive class of a target (units and buildings).
    enum class ArmorType { Unarmored, Light, Heavy, Fortified };
    // Layer an element occupies; an attack can be restricted to one layer.
    // Ground covers units, buildings and resources; Air is reserved for future
    // flying units (all current content is Ground).
    enum class MovementDomain { Ground, Air };

    // Area-of-effect zones (world units) around an impact: full damage within
    // inner, half within mid, quarter within outer. outer == 0 means no splash.
    struct SplashRadii {
        float inner { 0.0f };
        float mid { 0.0f };
        float outer { 0.0f };
        // Above 0 the shot hits its target in full, and the closest `maxOthers` (0: all) of the
        // other enemies within `outer` of it take this share. The zones above do not count then.
        float share { 0.0f };
        int maxOthers { 0 };
        float buildingShare { 1.0f };  // of that share, for buildings among the others
        // Above 0 the others are not around the target but behind it: in a strip this wide that
        // goes on for `outer` in the direction of the shot.
        float width { 0.0f };
        // Above 0 it is a bomb: it falls on the ground where the target stood and goes off this much
        // later, so that whoever sees it can get away.
        float fuseSeconds { 0.0f };

        bool any() const noexcept { return outer > 0.0f; }
        bool sharesTheHit() const noexcept { return any() && share > 0.0f; }
    };

    // Damage fraction at a given distance from the splash center.
    constexpr float splashFalloff(const float distance, const SplashRadii& s) noexcept {
        if (distance <= s.inner) return 1.00f;
        if (distance <= s.mid)   return 0.50f;
        if (distance <= s.outer) return 0.25f;
        return 0.0f;
    }

    // WeaponType x ArmorType effectiveness multiplier applied to attack damage.
    // Warcraft-style: pierce shreds light, siege batters fortified (buildings and
    // machines) and is weak against everybody else, normal is weak into fortified,
    // magic favors heavy.
    constexpr float damageMultiplier(const WeaponType weapon, const ArmorType armor) noexcept {
        switch (weapon) {
            case WeaponType::Normal:
                switch (armor) {
                    case ArmorType::Unarmored: return 1.00f;
                    case ArmorType::Light:     return 1.00f;
                    case ArmorType::Heavy:     return 1.00f;
                    case ArmorType::Fortified: return 0.70f;
                }
                break;
            case WeaponType::Pierce:
                switch (armor) {
                    case ArmorType::Unarmored: return 1.00f;
                    case ArmorType::Light:     return 1.50f;  // strong vs light
                    case ArmorType::Heavy:     return 0.75f;
                    case ArmorType::Fortified: return 0.35f;
                }
                break;
            case WeaponType::Siege:
                switch (armor) {
                    case ArmorType::Unarmored: return 0.70f;
                    case ArmorType::Light:     return 0.70f;
                    case ArmorType::Heavy:     return 0.70f;
                    case ArmorType::Fortified: return 2.00f;  // strong vs buildings and machines
                }
                break;
            case WeaponType::Magic:
                switch (armor) {
                    case ArmorType::Unarmored: return 1.00f;
                    case ArmorType::Light:     return 1.25f;
                    case ArmorType::Heavy:     return 1.50f;  // strong vs heavy
                    case ArmorType::Fortified: return 0.50f;
                }
                break;
        }
        return 1.00f;
    }
}
