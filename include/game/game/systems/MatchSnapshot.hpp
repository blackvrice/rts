#pragma once

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

namespace rts::core::model {
    class Building;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager::snapshot {
    // Save-file format version written by capture().
    // v3: player slots ("slots", "localPlayer"), every slot's economy, and one AI
    //     state per AI player ("ais"). v2 had a fixed 1v1 and a single "ai".
    // v4: exact round-trip: dead elements too, the EntityId allocator
    //     ("entityManager"), in-flight "projectiles", unit path waypoints.
    //     GameLogicManager adds "movement" (queued path requests) and
    //     "production" (spawns waiting for room).
    // v5: unit/building/resource types are string ids ("warrior") instead of enum
    //     indices. Integer types from v4 and older still load.
    // v6: units carry their jam-detection state ("progressAnchorRaw", "blockedTicks"),
    //     which is part of the WorldHash. Older saves start with a fresh timer.
    // v7: the second half of that state ("lingerAnchorRaw", "lingerTicks").
    // v8: where an idle unit that made room for a friend goes back to ("aside").
    // v9: projectiles know who shot them ("shooter"). In older saves nobody goes after the
    //     shooter of an arrow that was in the air.
    // v10: what new workers gather at a rally point ("rallyGather"), on buildings and on
    //      units still waiting for room.
    // v11: mana instead of wood, and what an empty vein still yields ("depletedGatherAmount").
    // v12: conversions ("conversion"), what skills remember ("skills"), and where a shot came from
    //      ("origin").
    // v13: what enemies did to a unit ("afflictions"), who struck a shot ("kind", "special"),
    //      and how long a unit has been left alone.
    // v14: spirits that fuse or part ("reshaping"), the light on a unit, its shorter range.
    // v15: the "record" of the match, with mana, and what a worker does after it brought its cargo
    //      home. The two lines of versions up to v14 met here.
    // v16: burns, repairs that are paid for in part, machines that set themselves up, bombs with a
    //      fuse, and buildings that send workers to repair ("autoRepair").
    // v17: "remains" on the ground, at home and with units, who raised a soldier and for how long,
    //      and training that they made faster ("hurried"). A v16 save has none of these.
    // v18: the "pacts" of the demons and what is left of the first moments of those who came through
    //      a rift ("arrival"). Older saves have none of these.
    // v19: the MP, the cast and the "effects" of units, and the "zones" on the ground. The units of older
    //      saves begin with the MP that a new one has.
    // v20: the "research" that players have finished, and what was cast before it ("radius" of zones,
    //      "idle" of effects). Nobody has researched anything in older saves.
    // v21: how far the repair of a building has got ("mend"), the time a worker has worked at its resource
    //      ("workedTicks"), when a zone last healed ("healTicks" in place of "beat" of the effects) and
    //      what was wasted in the record. Older saves have none of these, and all of it begins at 0.
    // v22: a unit can be shown to several players at once ("reveals" in place of "revealTicks" and "revealedTo",
    //      which are still read).
    inline constexpr int kSaveVersion = 22;
    // Older saves are refused instead of guessed at: the orcs in them are gone from the data
    // (ADR-0022, ADR-0025), and v15 meant two different things before the lines met.
    inline constexpr int kOldestSaveVersion = 16;

    // Serializes the live match: header (map, AI mode, tick, result, hash), the
    // player slots, the AI states (opaque array from the AI controllers), each
    // player's economy, and every live entity with its runtime state. Entity
    // references are written as the saved EntityIds and remapped on load. Caller
    // holds at least a world read lock.
    nlohmann::json capture(const world::GameWorld& world,
                           const std::string& mapPath,
                           bool enemyAiPassive,
                           const nlohmann::json& aiStates);

    // Restores player slots (v2 saves: the classic human 1 vs AI 2), economies,
    // entities (v4: with their exact EntityIds) and projectiles from a snapshot
    // into a world that was already cleared and given its terrain. onBuilding runs for every building right after it is
    // constructed (before it joins the world), so the caller can hook production
    // spawns. Also reads pre-v2 saves (flat buildings/units/resources lists).
    // Caller holds the world write lock.
    void restore(world::GameWorld& world,
                 const nlohmann::json& doc,
                 const std::function<void(model::Building&)>& onBuilding);

    // Restores the numbers of the result screen. Call it after the tick and the result are set.
    void restoreRecord(world::GameWorld& world, const nlohmann::json& doc);
}
