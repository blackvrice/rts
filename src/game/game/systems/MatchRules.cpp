#include "game/game/systems/MatchRules.hpp"

#include "core/model/Building.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/GameplayQueries.hpp"

namespace rts::core::manager {
    void MatchRules::checkVictoryDefeat(world::GameWorld& world) {
        if (world.gameResult() != world::GameResult::InProgress) {
            return;
        }

        // Elimination is permanent: a rebuilt Town Hall does not bring a player back.
        for (const auto& slot : world.players()) {
            if (!slot.eliminated &&
                queries::countMainBuildings(world, slot.id) == 0) {
                world.player(slot.id)->eliminated = true;
            }
        }

        const int local = world.localPlayerId();
        bool localAllianceAlive = false;
        bool enemyAlive = false;
        for (const auto& slot : world.players()) {
            if (slot.eliminated) continue;
            if (world.areAllies(local, slot.id)) localAllianceAlive = true;
            if (world.areEnemies(local, slot.id)) enemyAlive = true;
        }

        // Defeat wins ties (both sides losing their last hall on the same tick),
        // matching the original 1v1 rule.
        if (!localAllianceAlive) {
            world.setGameResult(world::GameResult::Defeat, true);
            world::emitSound(world, world::SoundCue::Defeat, {}, 80.0f);
            return;
        }
        if (!enemyAlive) {
            world.setGameResult(world::GameResult::Victory, true);
            world::emitSound(world, world::SoundCue::Victory, {}, 80.0f);
        }
    }

    void MatchRules::surrender(world::GameWorld& world) {
        if (world.gameResult() != world::GameResult::InProgress) {
            return;
        }
        world.setGameResult(world::GameResult::Defeat);
        world::emitSound(world, world::SoundCue::Defeat, {}, 80.0f);
    }

    bool MatchRules::isResultShown(const world::GameWorld& world) {
        if (world.gameResult() == world::GameResult::InProgress) return false;
        // Not told by who is eliminated: a player whose hall fell long ago can still surrender
        // while an ally plays on.
        const auto& record = world.record();
        return !record.endedByFall || world.currentTick() >= record.endTick + kResultDelayTicks;
    }
}
