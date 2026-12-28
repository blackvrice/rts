#pragma once

#include <algorithm>
#include <optional>

#include "core/sim/SimClock.hpp"
#include "core/viewmodel/ViewSyncContext.hpp"

namespace rts::core::viewmodel {
    // How white something is because it was just hit: at once, then fading. Counted in ticks, so it
    // stands still in a pause and follows the speed of the match. Only for the screen.
    class HitFlash {
    public:
        static constexpr float kLengthTicks = 4.0f;       // 0.13 s
        // Under many blows a second it would otherwise stay white.
        static constexpr sim::TickCount kPauseTicks = 12;  // from one flash to the next, 0.4 s

        // Every frame, with the health of now. A unit that becomes another kind, or splits in two, has
        // another maximum: less health is no hit then.
        void update(const ViewSyncContext& ctx, const float hp, const float maxHp) {
            if (maxHp != m_maxHp) m_hp.reset();
            m_maxHp = maxHp;
            if (m_hp && hp < *m_hp && (!m_since || ctx.tick - *m_since >= kPauseTicks)) {
                m_since = ctx.tick;
            }
            m_hp = hp;
            const float age = m_since ? static_cast<float>(ctx.tick - *m_since) + ctx.tickAlpha : kLengthTicks;
            m_strength = std::clamp(1.0f - age / kLengthTicks, 0.0f, 1.0f);
        }

        float strength() const noexcept { return m_strength; }  // 1 at the blow, then down to 0

    private:
        std::optional<float> m_hp;  // nothing before the first frame: being hurt already is no hit
        float m_maxHp { 0.0f };
        std::optional<sim::TickCount> m_since;
        float m_strength { 0.0f };
    };
}
