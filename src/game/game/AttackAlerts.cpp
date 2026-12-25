#include "game/game/AttackAlerts.hpp"

#include <algorithm>

namespace rts::core::manager {
    bool AttackAlerts::hit(const core::model::Vector2D& position, const core::sim::TickCount now,
                           const bool inView) {
        std::erase_if(m_fights, [now](const Fight& fight) { return now >= fight.knownSince + kQuietTicks; });

        const auto known = std::ranges::find_if(m_fights, [&](const Fight& fight) {
            const float dx = fight.position.x - position.x;
            const float dy = fight.position.y - position.y;
            return dx * dx + dy * dy <= kPlaceRadius * kPlaceRadius;
        });
        if (known != m_fights.end()) {
            if (inView) {
                // Looking away from a fight must not set off the alarm at once.
                known->knownSince = now;
                known->alarm = false;
            }
            return false;
        }
        m_fights.push_back(Fight { position, now, !inView });
        if (!inView) {
            m_lastPlace = position;
        }
        return !inView;
    }

    std::vector<AttackAlerts::Ping> AttackAlerts::pings(const core::sim::TickCount now) const {
        std::vector<Ping> result;
        for (const auto& fight : m_fights) {
            if (fight.alarm && now >= fight.knownSince && now < fight.knownSince + kPingTicks) {
                result.push_back({ fight.position, static_cast<float>(now - fight.knownSince) /
                                                       static_cast<float>(kPingTicks) });
            }
        }
        return result;
    }

    void AttackAlerts::clear() {
        m_fights.clear();
        m_lastPlace.reset();
    }
}
