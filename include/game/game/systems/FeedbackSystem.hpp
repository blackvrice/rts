#pragma once

#include <cstdint>
#include <unordered_map>

#include "core/model/IGameElement.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Turns per-tick state changes into transient events (sounds, effects, attacks on a
    // player): hits (HP dropped), healing, deaths, buildings falling, and completed construction. Purely presentational;
    // it never changes simulation state.
    class FeedbackSystem {
    public:
        // Compares every element against last tick's snapshot, emits feedback for
        // the changes, then stores the new snapshot.
        void capture(world::GameWorld& world);

        void clear() { m_snapshots.clear(); }

    private:
        struct ElementSnapshot {
            float hp { 0.0f };
            bool complete { false };
            type::TypeId kind {};
            model::Vector2D position {};
            bool facesLeft { false };
            int hunts { 0 };  // of how many players it was the prey just now
            model::ActionType action { model::ActionType::Idle };
        };

        // Keyed by full EntityId (index<<32 | generation) so a recycled slot never
        // mis-attributes one unit's HP change to another (which spawned phantom hits).
        std::unordered_map<std::uint64_t, ElementSnapshot> m_snapshots;
    };
}
