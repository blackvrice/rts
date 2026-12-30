#pragma once

#include <cstdint>
#include <string>

#include "core/type/TypeId.hpp"

// Abilities that cost MP (docs/19 chapter 4, ADR-0030). An ability is only data: units, what lasts on
// them, zones on the ground, saves and orders name it by its id and look the rest up in DataRegistry.
namespace rts::core::data {
    enum class AbilityTarget { Self, Point, Unit };
    // Whom it is for. Enemies and friends are always soldiers: never workers or buildings.
    enum class AbilitySide { Self, Friends, Enemies };

    // What is different about a unit for as long as something is on it, or it stands in it.
    // Shares are of the usual value: 0.2 is a fifth more, -0.5 half of it.
    struct EffectData {
        float attackSpeed { 0.0f };
        float moveSpeed { 0.0f };
        float armor { 0.0f };
        float damageTaken { 0.0f };  // of hits aimed at it
        float rangedTaken { 0.0f };  // of shots, those of siege weapons aside
        float healPerSecond { 0.0f };
        float shield { 0.0f };       // HP that are lost before its own
        float drink { 0.0f };        // of what its own hits take from the living
        bool silences { false };
        bool roots { false };
        bool disarms { false };
    };

    struct AbilityData {
        ::rts::core::type::TypeId typeId {};
        // MP are counted in 300ths, so that every grade regains a whole number of them per tick.
        static constexpr int kPartsPerMp = 300;
        int mpMost { 0 };
        int mpAtStart { 0 };
        int mpPartsPerTick { 0 };
        int mpCost { 0 };
        float reuseSeconds { 0.0f };
        float windupSeconds { 0.3f };

        AbilityTarget target { AbilityTarget::Self };
        AbilitySide side { AbilitySide::Friends };
        float reach { 0.0f };        // to the point or the unit; unused for Self
        float radius { 0.0f };       // 0: only the caster or the one target
        int most { 0 };              // the nearest so many; 0: all
        unsigned char onlyTags { 0 };    // one of these, when there are any
        unsigned char exceptTags { 0 };
        bool onlyGround { false };

        // On those it reaches for `seconds`, or with isZone on whoever stands there meanwhile.
        float seconds { 0.0f };
        EffectData effect {};
        bool isZone { false };
        float omenSeconds { 0.0f };  // everybody sees where it will happen for this long first
        // After `seconds` this one takes over. All that time it cannot be given again or refitted.
        float afterSeconds { 0.0f };
        EffectData after {};
        float idleSeconds { 0.0f };  // the last part of `afterSeconds`, in which it only locks

        float stunSeconds { 0.0f };
        bool cleanses { false };
        float damage { 0.0f };       // magic
        bool drains { false };       // the caster gets the HP that this really took
        float pull { 0.0f };         // toward the middle, at most this far

        float restAfterArrival { 0.0f };  // for one that comes through a rift
        bool canRunItself { false };      // the player may leave it to the unit
        int worthFrom { 1 };              // the AI uses it for no fewer than so many
        std::string hotkey {};
        std::uint32_t color { 0xFFFFFFFFu };  // 0xAARRGGBB, of its zone and its effect

        bool lasts() const noexcept { return seconds > 0.0f; }
        bool locks() const noexcept { return afterSeconds > 0.0f; }
        bool isHarmful() const noexcept { return side == AbilitySide::Enemies; }
    };
}
