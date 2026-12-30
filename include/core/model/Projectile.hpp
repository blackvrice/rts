#pragma once
#include <functional>
#include <string>
#include "core/data/CombatTypes.hpp"
#include "core/ecs/EntityId.hpp"
#include "core/model/Vector2D.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::model {
    class IGameElement;

    // A traveling shot fired by a ranged attack. Homes toward its target's last
    // known position and applies weapon/armor-scaled damage on arrival. Shots
    // with a splash radius hand off to a GameWorld-injected area-damage callback.
    class Projectile {
    public:
        // Area-of-effect resolver: (impact center, base damage, weapon, owner team, shooter,
        // radii, layer the blast is in, the one hit already or null, where the shot came from, who struck).
        // Returns the HP that it took from fighters.
        using SplashApplier = std::function<sim::Fixed(
            const Vector2D&, float, data::WeaponType, int, ecs::EntityId, data::SplashRadii,
            data::MovementDomain, const IGameElement*, const Vector2D&, const data::Blow&)>;

        Projectile(Vector2D origin, IGameElement* target, float damage,
                   int ownerTeamId, ecs::EntityId shooter, float speed, data::WeaponType weaponType,
                   data::SplashRadii splash = {}, SplashApplier applySplash = {},
                   std::string spriteKey = {}, data::Blow blow = {});

        void reset(Vector2D origin, IGameElement* target, float damage,
                   int ownerTeamId, ecs::EntityId shooter, float speed, data::WeaponType weaponType,
                   data::SplashRadii splash = {}, SplashApplier applySplash = {},
                   std::string spriteKey = {}, data::Blow blow = {});
        void tick(float dt);

        // Save/load: reset() aims at the target's current position; a restored shot
        // needs the saved aim point, heading, layer and starting point instead.
        void restoreFlight(Vector2D lastKnownTargetPosition, float angleDeg,
                           data::MovementDomain targetLayer, Vector2D origin) noexcept {
            m_origin = origin;
            m_lastKnownTargetPos = lastKnownTargetPosition;
            m_angleDeg = angleDeg;
            m_targetLayer = targetLayer;
        }
        // The same for a bomb that lies there already.
        void restoreFuse(const float secondsLeft) noexcept {
            m_position = m_lastKnownTargetPos;
            m_fuseLeft = secondsLeft;
        }
        // Only for drawing the way up to a flyer or down from one.
        void setLaunchLayer(const data::MovementDomain layer) noexcept { m_launchLayer = layer; }

        bool     expired()   const noexcept { return m_expired; }
        // HP a living soldier lost to it, for a shooter that gets some of them back. The world gives
        // them in the tick of the hit, so this is no part of a save.
        sim::Fixed bloodDrawn() const noexcept { return m_bloodDrawn; }
        // Lies where it is and goes off by itself (SplashRadii::fuseSeconds).
        bool     isBomb()    const noexcept { return m_splash.fuseSeconds > 0.f; }
        float    fuseLeft()  const noexcept { return m_fuseLeft; }
        Vector2D position()  const noexcept { return m_position; }
        Vector2D lastKnownTargetPosition() const noexcept { return m_lastKnownTargetPos; }
        // Where the target is, or was when it died: a blast stays in that layer.
        data::MovementDomain targetLayer() const noexcept { return m_targetLayer; }
        Vector2D origin() const noexcept { return m_origin; }
        data::MovementDomain launchLayer() const noexcept { return m_launchLayer; }
        float    angleDeg()  const noexcept { return m_angleDeg; }
        float    damage() const noexcept { return m_damage; }
        float    speed() const noexcept { return m_speed; }
        int      ownerTeamId() const noexcept { return m_ownerTeamId; }
        // A handle, since the shooter may die while its shot is still in the air.
        ecs::EntityId shooter() const noexcept { return m_shooter; }
        const IGameElement* target() const noexcept { return m_target; }
        data::WeaponType weaponType() const noexcept { return m_weaponType; }
        const data::Blow& blow() const noexcept { return m_blow; }
        data::SplashRadii splash() const noexcept { return m_splash; }
        // Key of its picture in data/animations.json. Only for drawing; empty means a plain bolt.
        const std::string& spriteKey() const noexcept { return m_spriteKey; }

    private:
        Vector2D      m_position;
        IGameElement* m_target;
        Vector2D      m_lastKnownTargetPos;
        data::MovementDomain m_targetLayer { data::MovementDomain::Ground };
        Vector2D      m_origin;
        data::MovementDomain m_launchLayer { data::MovementDomain::Ground };
        float         m_damage;
        int           m_ownerTeamId;
        ecs::EntityId m_shooter;
        float         m_speed;
        data::WeaponType m_weaponType;
        data::SplashRadii m_splash;
        SplashApplier m_applySplash;
        std::string   m_spriteKey;
        data::Blow    m_blow;
        float         m_angleDeg { 0.f };
        float         m_fuseLeft { 0.f };
        sim::Fixed    m_bloodDrawn {};
        bool          m_expired  { false };
    };
}
