#pragma once

#include <optional>
#include <vector>

#include "core/model/Vector2D.hpp"
#include "core/sim/SimClock.hpp"

namespace rts::core::manager {
    // Decides which hits on the player's units and buildings are worth an alarm: those out of
    // view, and one place only now and then. Counts in ticks, so a pause does not use up time.
    class AttackAlerts {
    public:
        // Hits this near to each other are the same fight.
        static constexpr float kPlaceRadius = 800.0f;
        static constexpr core::sim::TickCount kQuietTicks = 10 * core::sim::kLogicTickHz;
        // How long the minimap points at the place.
        static constexpr core::sim::TickCount kPingTicks = 4 * core::sim::kLogicTickHz;

        struct Ping {
            core::model::Vector2D position {};
            float age { 0.0f };  // 0..1 of its time
        };

        // Something of the player's was hit. Returns true if the alarm has to sound.
        bool hit(const core::model::Vector2D& position, core::sim::TickCount now, bool inView);

        // Where the alarm sounded last.
        const std::optional<core::model::Vector2D>& lastPlace() const { return m_lastPlace; }
        std::vector<Ping> pings(core::sim::TickCount now) const;

        // For a match that begins anew or goes on from a save.
        void clear();

    private:
        struct Fight {
            core::model::Vector2D position {};
            core::sim::TickCount knownSince { 0 };  // the alarm, or the last hit the player saw
            bool alarm { false };
        };

        std::vector<Fight> m_fights;
        std::optional<core::model::Vector2D> m_lastPlace;
    };
}
