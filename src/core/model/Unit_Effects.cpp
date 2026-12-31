// Unit: what is on it (stun, slow, poison, marks, the effects of abilities) and the ability it casts.
#include <algorithm>
#include <cmath>
#include <utility>

#include <core/data/AbilityData.hpp>
#include <core/data/DataRegistry.hpp>
#include <core/model/Building.hpp>
#include <core/model/Unit.hpp>
#include <core/sim/Fixed.hpp>
#include <core/sim/SimClock.hpp>
#include <core/world/GridTransform.hpp>

#include "UnitParts.hpp"

namespace rts::core::model {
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
        const auto& own = m_improvements.ability;
        return own && own->typeId == m_ability ? own.get() : core::data::DataRegistry::global().ability(m_ability);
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
            m_effects.push_back({ .ability = ability.typeId, .ticks = ticks, .shield = ability.effect.shield,
                                  .idle = ticksOf(ability.idleSeconds) });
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
            using sim::Fixed;
            attackTimer = (Fixed::fromFloat(attackTimer) * Fixed::fromFloat(now) / Fixed::fromFloat(secondsBefore)).toFloat();
        }
    }

    const core::data::EffectData* Unit::partOf(const Effect& effect) {
        const auto* data = core::data::DataRegistry::global().ability(effect.ability);
        if (!data || effect.ticks <= effect.idle) return nullptr;
        return data->locks() && effect.ticks <= ticksOf(data->afterSeconds) ? &data->after : &data->effect;
    }

    std::pair<float, float> Unit::strongestEffects(float core::data::EffectData::* of) const {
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
        return { up, down };
    }

    float Unit::effectSum(float core::data::EffectData::* of) const {
        const auto [up, down] = strongestEffects(of);
        return up + down;
    }

    bool Unit::anyEffect(bool core::data::EffectData::* of) const {
        return std::ranges::any_of(m_effects, [of](const Effect& effect) {
            const auto* part = partOf(effect);
            return part && part->*of;
        });
    }

    bool Unit::Effect::isHarmful() const {
        const auto* data = core::data::DataRegistry::global().ability(ability);
        return data && data->isHarmful();
    }

    bool Unit::needsCleansing() const {
        return isSlowed() || isStunned() || std::ranges::any_of(m_effects, &Effect::isHarmful);
    }

    void Unit::cleanse() {
        const float before = swingSeconds();
        std::erase_if(m_effects, &Effect::isHarmful);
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
        // Zones too, as long as it stands in them: it has been told in this tick (AbilitySystem).
        if (const float given = strongestEffects(&core::data::EffectData::healPerSecond).first; given <= 0.0f) {
            m_skills.healTicks = 0;
        } else if (++m_skills.healTicks >= sim::kLogicTickHz) {
            m_skills.healTicks = 0;
            heal(given);
        }
        if (m_effects.empty()) return;
        const float before = swingSeconds();
        for (auto& effect : m_effects) --effect.ticks;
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
        for (const auto& theirReveal : other.m_skills.reveals) {
            const auto known = std::ranges::find(m_skills.reveals, theirReveal.team, &Reveal::team);
            if (known == m_skills.reveals.end()) m_skills.reveals.push_back(theirReveal);
            else known->ticks = std::max(known->ticks, theirReveal.ticks);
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
        // A place to rest and its own nature never add up: the better one of those that have begun counts.
        const auto perSecond = [this](const core::data::RecoveryData& one) {
            return one.any() && m_skills.calmTicks >= ticksOf(one.afterSeconds)
                ? one.of(sim::Fixed::fromFloat(m_maxHp)) / sim::Fixed::fromFloat(one.everySeconds) : sim::Fixed {};
        };
        const auto& recovery = perSecond(m_rest) > perSecond(m_recovery) ? m_rest : m_recovery;
        // Burns do not close while they burn.
        if (!recovery.any() || isBurning() || m_hp >= m_maxHp || m_skills.calmTicks < ticksOf(recovery.afterSeconds)) {
            m_skills.recoveryTicks = 0;
        } else if (++m_skills.recoveryTicks >= ticksOf(recovery.everySeconds)) {
            m_skills.recoveryTicks = 0;
            heal(recovery.of(sim::Fixed::fromFloat(m_maxHp)).toFloat());
        }
    }
}
