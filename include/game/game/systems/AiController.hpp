#pragma once

#include <memory>

#include <nlohmann/json.hpp>

#include "core/model/PlayerResourceState.hpp"
#include "core/model/Vector2D.hpp"

namespace rts::core::data {
    struct BuildingStaticData;
}

namespace rts::core::model {
    class Building;
    class ResourceNode;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    class EconomySystem;
    class MovementSystem;
    class ProductionSystem;

    // Scripted opponent for one AI player slot: puts up the buildings of its race one after
    // another and houses before the supply runs out, trains workers to a cap and a mix of
    // soldiers for waves, sends idle workers to gather, answers enemy threats near its
    // buildings, and launches attack waves at the nearest enemy Town Hall. One instance per AI
    // slot (roadmap M3 replaces the script with real strategy/difficulty).
    class AiController {
    public:
        explicit AiController(int playerId) : m_playerId(playerId) {}

        int playerId() const noexcept { return m_playerId; }

        // One AI step. Does nothing once the match is decided or this player is
        // eliminated. passive keeps the economy running but skips the defense and
        // wave passes.
        void update(world::GameWorld& world, MovementSystem& movement,
                    ProductionSystem& production, const EconomySystem& economy,
                    float dt, bool passive);

        // Back to the opening state with all cadence timers cleared.
        void reset();

        // Save/load of the build-order state and cadence timers.
        nlohmann::json toJson() const;
        void fromJson(const nlohmann::json& ai);

    private:
        enum class BuildOrderState {
            Opening,
            Gather,
            BuildBarracks,
            ProduceArmy,
            Attack,
            Rebuild
        };

        void updateBuildOrder(world::GameWorld& world);
        // Economy: puts up the next building, then trains workers (to a cap) and soldiers,
        // paying from this player's resource pool (no free units).
        void updateProduction(world::GameWorld& world, MovementSystem& movement,
                              ProductionSystem& production, float dt);
        // Trains from every idle building. `reserved` is what the next building costs.
        // Joins spirits that stand about together, the kind there is least of first.
        // Sends workers to damaged machines and damaged units to the building that mends them.
        void mendUnits(world::GameWorld& world) const;
        void fuseSpirits(world::GameWorld& world, const model::Cost& reserved) const;
        void trainUnits(world::GameWorld& world, const model::Cost& reserved) const;
        // Begins the research that helps its army most, once there is money left over from the soldiers.
        void research(world::GameWorld& world, const model::Cost& reserved) const;
        // Sends this player's idle workers to gather, two on gold for each one on mana, and moves
        // some of them over when one of the two piles up and the other runs out.
        // They stay around their base for as long as there is gold.
        void updateWorkers(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy, float dt);
        // The worst hurt building, the hall first, in the way of its race: nobody is sent to one that heals
        // by itself, and the button of the others is pressed only for what is really there.
        void repairBuildings(world::GameWorld& world, MovementSystem& movement) const;
        // With remains to spare and nobody at the gates.
        void callLaborers(world::GameWorld& world, const EconomySystem& economy) const;
        // Single soldiers in a fight: those who heal by themselves leave it in time and come back, and
        // those who drink turn to somebody who has blood.
        void minorTactics(world::GameWorld& world, MovementSystem& movement) const;
        void updateDefense(world::GameWorld& world, MovementSystem& movement, float dt);
        // Saves up pacts for its gate at the front and opens it, at once when an enemy is there.
        // With an attack elsewhere, or while the gate rests, the throne calls them in.
        void openRifts(world::GameWorld& world, bool threatened) const;
        // Launches an attack wave once enough idle soldiers have massed, or after a
        // timeout, whichever comes first.
        void updateWaves(world::GameWorld& world, MovementSystem& movement, float dt);
        void emitStateFeedback(world::GameWorld& world);

        // What to put up next: something that trains an army, then houses in time, then a
        // mine, then the buildings of the higher units one by one. Null when nothing is needed now.
        const data::BuildingStaticData* nextBuilding(const world::GameWorld& world) const;
        // Where its next mine belongs: the nearest vein on its side of the map that is free and that
        // no soldiers of the enemy hold. Null while it has a mine that is not used up.
        std::shared_ptr<model::ResourceNode> nextVein(const world::GameWorld& world,
                                                      const data::BuildingStaticData& mine) const;
        void startBuilding(world::GameWorld& world, MovementSystem& movement,
                           ProductionSystem& production, const data::BuildingStaticData& data) const;
        // Sends a worker to every site whose builder died or was called away.
        void resumeSites(world::GameWorld& world, MovementSystem& movement) const;
        // The enemy hall nearest to ours: where the waves go and what our base faces.
        std::shared_ptr<model::Building> targetHall(const world::GameWorld& world) const;
        // Staging point 35% of the way from our hall toward that one.
        model::Vector2D rallyPoint(const world::GameWorld& world) const;
        // A worker that can be spared for building: an idle one first, one with cargo last.
        static std::shared_ptr<model::Unit> findBuilder(const world::GameWorld& world, int teamId);
        // What the soldiers of a player cost together, in gold and mana.
        static int armyValue(const world::GameWorld& world, int teamId, bool idleOnly);

        int m_playerId;
        BuildOrderState m_state { BuildOrderState::Opening };
        BuildOrderState m_lastFeedbackState { BuildOrderState::Opening };
        float m_produceTimer { 0.f };
        float m_gatherTimer { 0.f };
        float m_waveTimer { 0.f };
        float m_defenseTimer { 0.f };
    };
}
