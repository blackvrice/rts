//
// Created by black on 26. 2. 1..
//

#pragma once

#include <memory>
#include <cstdint>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/data/CombatTypes.hpp"
#include "core/ecs/EntityManager.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/map/Scenery.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/sim/Fixed.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GridTransform.hpp"
#include "core/world/MatchRecord.hpp"
#include "core/world/Research.hpp"

namespace rts::core::map {
    struct TileMapSoA;
}

namespace rts::core::manager {
    class PathManager;
}

namespace rts::core::model {
    class IElement;
    class IGameElement;
    class Projectile;
    class Unit;
}

namespace rts::core::path {
    class IGridQuery;
}

namespace rts::core::world {
    class GameWorldGridQuery;

    enum class GameResult {
        InProgress,
        Victory,
        Defeat
    };

    // What a living soldier left where it fell. Everybody can use them, the first one to come does.
    struct Remains {
        std::uint32_t id { 0 };
        model::Vector2D position {};
        int ticksLeft { 0 };
    };

    // Soldiers a player has paid for that wait to be let out (RiftSystem), and take up their food all
    // the while. They are no units yet: nobody can hit them, and they keep nobody in the match.
    struct Pacts {
        std::vector<type::TypeId> waiting;  // the one that is ready longest comes first
        bool held { false };                // the throne does not let them out one by one
        int throneTicks { 0 };              // it has worked on the first one for so long
        // The descent that is under way: who comes, through which gate, and where.
        std::vector<type::TypeId> coming;
        ecs::EntityId gate { ecs::InvalidEntityId };
        model::Vector2D spot {};
        int omenTicks { 0 };
        int gateRest { 0 };                 // until the next one can begin

        bool any() const noexcept {
            return held || throneTicks != 0 || gateRest != 0 || !waiting.empty() || !coming.empty();
        }
    };

    // A place on the ground where an ability is at work, or will be in a moment (AbilitySystem).
    struct Zone {
        type::TypeId ability {};
        int team { 0 };
        ecs::EntityId caster { ecs::InvalidEntityId };  // may be dead by now
        model::Vector2D spot {};
        int ticksLeft { 0 };
        float radius { 0.0f };  // as it was when it was cast: research changes nothing that is there
    };

    class GameWorld {
    public:
        using ReadLock = std::shared_lock<std::shared_mutex>;
        using WriteLock = std::unique_lock<std::shared_mutex>;

        GameWorld();
        ~GameWorld();

        [[nodiscard]] ReadLock acquireReadLock() const;
        [[nodiscard]] WriteLock acquireWriteLock();

        void addElement(const std::shared_ptr<model::IElement>& element);

        // Save/load support: restore the entity allocator first, then re-add each
        // saved element (dead ones included, in saved order) with its exact saved
        // EntityId, so handles, hash order and future allocations match the
        // saved match. Caller holds the write lock.
        ecs::EntityManager::State entityState() const { return m_entities.state(); }
        void restoreEntityState(ecs::EntityManager::State state);
        void restoreElement(const std::shared_ptr<model::IElement>& element, ecs::EntityId id);
        // Re-creates an in-flight projectile without the firing sound/effect.
        void restoreProjectile(model::Vector2D position, model::IGameElement* target,
                               model::Vector2D lastKnownTargetPosition,
                               data::MovementDomain targetLayer, float angleDeg,
                               float damage, int ownerTeam, ecs::EntityId shooter, float speed,
                               data::WeaponType weapon, data::SplashRadii splash,
                               const std::string& spriteKey, model::Vector2D origin, const data::Blow& blow = {},
                               float fuseLeft = 0.0f);
        // Clears all dynamic state (elements, entity handles, tick, result) so the
        // caller can repopulate a fresh match. Keeps the tile map. Caller holds the
        // write lock.
        void resetForNewMatch();

        // (Re)sizes the terrain grid and sets the world tile size, e.g. when a map
        // is loaded. Resets all tiles to walkable. Caller holds the write lock.
        void initTileMap(int width, int height, float tileSize);
        // Forces a tile walkable/blocked (blocked tiles have move cost 0).
        void setTileBlocked(int x, int y, bool blocked = true);
        // Blocks many tiles at once; setTileBlocked rebuilds the lookup grids every time.
        void blockTiles(const std::vector<path::GridPos>& tiles);
        // One level for every cell, or none at all for a flat map. The cliffs are among the blocked tiles.
        void setLevels(std::vector<map::Level> levels);
        const std::vector<map::Level>& levels() const noexcept { return m_levels; }
        map::Level levelAt(const model::Vector2D& position) const;
        // Whether `target` is on high ground, `viewer` below it, and nobody on the viewer's side sees that place.
        // Always false on a flat map.
        bool isOutOfSightAbove(const model::Unit& viewer, const model::IGameElement& target) const;
        // For the view alone: how the land looks and what stands on it. initTileMap forgets it.
        void setScenery(map::Scenery scenery);
        const map::Scenery& scenery() const noexcept { return m_scenery; }

        // Ranged attacks spawn projectiles here; the logic tick advances them and
        // drops the ones that hit/expire. Caller holds the write lock.
        void spawnProjectile(const std::shared_ptr<model::Projectile>& projectile);
        void spawnProjectile(model::Vector2D origin, model::IGameElement* target,
                             float damage, data::WeaponType weapon, int ownerTeam,
                             ecs::EntityId shooter,
                             data::SplashRadii splash, const std::string& spriteKey = {},
                             const data::Blow& blow = {});
        const std::vector<std::shared_ptr<model::Projectile>>& projectiles() const;
        void updateProjectiles(float dt);

        int gridWidth() const noexcept;
        int gridHeight() const noexcept;

        bool isTileBlocked(int x, int y) const noexcept;
        float tileMoveCost(int x, int y) const noexcept;
        // Walkable tiles with the same number are connected over land; 0 for blocked
        // tiles. Structures do not count, since they come and go.
        int terrainRegion(int x, int y) const noexcept;
        bool isStructureCellOccupied(int x, int y) const noexcept;
        bool isStructurePathBlocked(int x, int y) const noexcept;
        bool isUnitCellOccupied(int x, int y) const noexcept;
        bool isCellOccupied(int x, int y) const noexcept;
        uint64_t collisionVersion() const noexcept;
        // Moves only when blocked tiles or the scenery may have changed (initTileMap, setTileBlocked,
        // blockTiles, setScenery), while collisionVersion() also moves with every building. Lets the view
        // keep one terrain copy. No game rule reads it, so it stays out of worldHash and saves.
        uint64_t terrainRevision() const noexcept { return m_terrainRevision; }
        const path::IGridQuery& gridQuery() const noexcept;
        const GridTransform& gridTransform() const noexcept;

        const std::vector<std::shared_ptr<model::IElement>>& getElements() const;

        // EntityId handle layer. Callers must already hold a world lock (these do
        // not lock, matching getElements()).
        // True only while the handle's current occupant is live (generation match)
        // and not Dead.
        bool isAlive(ecs::EntityId id) const;
        // Resolves a handle to its live element, or nullptr if stale/dead.
        std::shared_ptr<model::IGameElement> resolve(ecs::EntityId id) const;
        // Destroys EntityIds whose elements have died, so reused slots bump
        // generation and stale handles stop validating. Call once per logic tick.
        void pruneDeadEntities();

        // Remains on the ground, the oldest first. There are none in a match in which no race has
        // a use for them. Caller holds a lock.
        const std::vector<Remains>& remains() const noexcept { return m_remains; }
        const Remains* findRemains(std::uint32_t id) const;
        // False when somebody else had them first.
        bool takeRemains(std::uint32_t id);
        void ageRemains();
        std::uint32_t nextRemainsId() const noexcept { return m_nextRemainsId; }
        void restoreRemains(std::vector<Remains> remains, std::uint32_t nextId);

        // Caller holds a lock.
        const Pacts& pacts(int playerId) const;
        Pacts& pacts(const int playerId) { return m_pacts[playerId]; }
        const Research& research(int playerId) const;
        Research& research(const int playerId) { return m_research[playerId]; }

        // The oldest first. Caller holds a lock.
        const std::vector<Zone>& zones() const noexcept { return m_zones; }
        std::vector<Zone>& zones() noexcept { return m_zones; }

        // Match participants. Every element's getTeamId() is its owner's slot id
        // (0 = neutral). The local player is whose view the UI shows (HUD, fog,
        // victory/defeat); it may be AI-controlled when spectating. Setting the
        // players resets every player's fog. Caller holds the write lock.
        void setPlayers(std::vector<model::PlayerSlot> players, int localPlayerId);
        const std::vector<model::PlayerSlot>& players() const noexcept { return m_players; }
        const model::PlayerSlot* player(int playerId) const;
        model::PlayerSlot* player(int playerId);
        int localPlayerId() const noexcept { return m_localPlayerId; }
        // Different non-neutral owners in different alliances. Unknown ids count
        // as their own alliance, so two unknown players are enemies.
        bool areEnemies(int a, int b) const;
        // Same owner or same alliance (never neutral).
        bool areAllies(int a, int b) const;
        bool isAiControlled(int playerId) const;

        const model::PlayerResourceState& playerResources(int playerId) const;
        void setPlayerResources(int playerId, const model::PlayerResourceState& resources);

        GameResult gameResult() const noexcept { return m_gameResult; }
        // buildingFell: a Town Hall that fell in this tick decided it, not a surrender.
        void setGameResult(GameResult result, bool buildingFell = false);

        // What the players did until the match was decided. The simulation goes on after that,
        // and these calls then change nothing. Lost units are counted by pruneDeadEntities.
        const MatchRecord& record() const noexcept { return m_record; }
        void setRecord(MatchRecord record) { m_record = std::move(record); }
        void recordGathered(int playerId, int gold, int mana);
        // Taken out of a resource, but it never got home.
        void recordWasted(int playerId, int gold, int mana);
        void recordTrained(int playerId);
        // Call it every tick once the army sizes are up to date; it keeps one in kArmySampleTicks.
        void recordArmies();

        // True while a replay is being played back: the UI reads this (like
        // gameResult) to ignore live player input so the viewer can only watch.
        bool isReplayActive() const noexcept { return m_replayActive; }
        void setReplayActive(bool active) noexcept { m_replayActive = active; }

        // Monotonic logic-tick index; advanced once per fixed simulation tick.
        sim::TickCount currentTick() const noexcept { return m_currentTick; }
        void advanceTick() noexcept { ++m_currentTick; }
        void setCurrentTick(sim::TickCount tick) noexcept { m_currentTick = tick; }

        manager::PathManager& path();
        const manager::PathManager& path() const;

        void onCollisionChanged();

        // Fog of war per player. updateFog re-derives every player's current
        // vision each tick from the live units/buildings of that player and its
        // allies (shared vision); fog() is the local player's grid used for
        // rendering and minimap tinting. Caller holds the write lock for updateFog.
        void updateFog();
        const map::FogOfWar& fog() const noexcept { return fog(m_localPlayerId); }
        const map::FogOfWar& fog(int playerId) const;

        // Currently-seeing sources of the local player and its allies, in world coordinates,
        // refreshed every updateFog. The renderer uses these to draw the visible
        // area as smooth circles; the tile fog grid still drives gameplay (enemy
        // hiding) and the explored/unexplored memory.
        struct VisionSource { model::Vector2D center; float radius; bool looksUp; };  // radius in world units
        const std::vector<VisionSource>& visionSources() const noexcept { return m_visionSources; }

        // Deterministic 64-bit digest of simulation state (tick, player economy and
        // every entity's id/type/quantized position/hp/action/team), excluding
        // rendering/UI. Equal states hash equal; used by replay verification and the
        // debug overlay. Caller holds at least a read lock.
        std::uint64_t worldHash() const;

    private:
        // Injects the world services (entity resolver, projectile spawner, alliance
        // query, building hit radius) into a game element joining the world.
        void attachGameElement(const std::shared_ptr<model::IGameElement>& gameElement);

        // Area-of-effect damage around a splash impact; opposing team only, with
        // distance falloff and weapon/armor scaling. Used by splashing projectiles. A blast on
        // the ground does not reach flyers, nor one in the air those below.
        // Returns the HP that it took from fighters.
        sim::Fixed applySplashDamage(const model::Vector2D& center, float damage,
                               data::WeaponType weapon, int ownerTeam, ecs::EntityId shooter,
                               const data::SplashRadii& splash, data::MovementDomain layer,
                               const model::IGameElement* struck, const model::Vector2D& origin,
                               const data::Blow& blow);
        // The same for a shot that hit `struck` and passes a share on (SplashRadii::sharesTheHit).
        sim::Fixed shareHit(const model::Vector2D& center, float damage, data::WeaponType weapon, int ownerTeam,
                      ecs::EntityId shooter, const data::SplashRadii& splash, data::MovementDomain layer,
                      const model::IGameElement* struck, const model::Vector2D& origin, const data::Blow& blow);

        // Rebuilds the cached structure-occupancy grid (building/resource footprints)
        // so multi-tile walkability is an O(1) lookup instead of a per-query scan.
        void rebuildStructureOccupancy();
        // Rebuilds the cached unit-occupancy grid. A* asks about dynamic blocking
        // for many cells, so this must be O(1) at query time. Flyers take up no ground.
        void rebuildUnitOccupancy();
        // Call after every change to the blocked tiles: renumbers the regions and moves
        // terrainRevision.
        void rebuildTerrainRegions();

        std::unique_ptr<map::TileMapSoA> m_tileMap;
        std::vector<int> m_terrainRegions;  // see terrainRegion; only changes with the terrain
        std::vector<map::Level> m_levels;
        // gridW*gridH, row-major: 1 where a live building/resource footprint sits.
        std::vector<std::uint8_t> m_structureOccupancy;
        // Same layout, inflated by unit radius for pathfinding clearance.
        std::vector<std::uint8_t> m_structurePathBlocking;
        // gridW*gridH, row-major: 1 where a live unit's current center cell sits.
        std::vector<std::uint8_t> m_unitOccupancy;
        std::vector<Remains> m_remains;
        std::uint32_t m_nextRemainsId { 1 };
        std::map<int, Pacts> m_pacts;
        std::map<int, Research> m_research;
        std::vector<Zone> m_zones;
        bool m_remainsMatter { false };  // follows from the races of the players
        std::vector<model::PlayerSlot> m_players;
        int m_localPlayerId { 1 };  // TeamId::Player (default human slot)
        std::map<int, map::FogOfWar> m_fogs;  // per player id (explored/visible)
        map::FogOfWar m_emptyFog;             // returned for unknown players
        std::vector<VisionSource> m_visionSources;  // smooth-fog reveal circles (world coords)
        std::vector<std::shared_ptr<model::IElement>> m_elements;
        std::vector<std::shared_ptr<model::Projectile>> m_projectiles;
        std::vector<std::shared_ptr<model::Projectile>> m_projectilePool;
        ecs::EntityManager m_entities;
        std::unordered_map<std::uint32_t, std::weak_ptr<model::IGameElement>> m_entityByIndex;
        std::unordered_map<int, model::PlayerResourceState> m_playerResources;

        std::unique_ptr<GameWorldGridQuery> m_gridQuery;
        std::unique_ptr<manager::PathManager> m_pathManager;
        GridTransform m_gridTransform;
        uint64_t m_collisionVersion { 0 };
        uint64_t m_terrainRevision { 0 };
        map::Scenery m_scenery;
        sim::TickCount m_currentTick { 0 };
        GameResult m_gameResult { GameResult::InProgress };
        MatchRecord m_record;
        void sampleArmies();
        bool m_replayActive { false };
        mutable std::shared_mutex m_mutex;
    };

} // namespace rts::core::world
