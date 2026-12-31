#include "game/game/systems/MatchSnapshot.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/ResearchSystem.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/data/BuildingStaticData.hpp"
#include "core/data/ResourceStaticData.hpp"
#include "core/data/TypeIdJson.hpp"
#include "core/ecs/EntityId.hpp"
#include "core/model/Building.hpp"
#include "core/model/Projectile.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"

namespace {
    // JSON <-> runtime-state helpers. Entity references are stored as the saved
    // EntityId and remapped to the newly allocated ids on load.
    std::uint64_t entityKey(const rts::core::ecs::EntityId id) {
        return (static_cast<std::uint64_t>(id.index) << 32) | id.generation;
    }

    nlohmann::json entityRef(const rts::core::ecs::EntityId id) {
        return nlohmann::json { { "index", id.index }, { "generation", id.generation } };
    }

    rts::core::ecs::EntityId entityIdFromJson(const nlohmann::json& j) {
        return rts::core::ecs::EntityId {
            j.value("index", rts::core::ecs::InvalidEntityId.index),
            j.value("generation", rts::core::ecs::InvalidEntityId.generation)
        };
    }

    rts::core::ecs::EntityId remapEntityId(
        const rts::core::ecs::EntityId oldId,
        const std::unordered_map<std::uint64_t, rts::core::ecs::EntityId>& remap) {
        if (!rts::core::ecs::isValid(oldId)) {
            return rts::core::ecs::InvalidEntityId;
        }
        if (const auto it = remap.find(entityKey(oldId)); it != remap.end()) {
            return it->second;
        }
        return rts::core::ecs::InvalidEntityId;
    }

    nlohmann::json vecJson(const rts::core::model::Vector2D& v) {
        return nlohmann::json { { "x", v.x }, { "y", v.y } };
    }

    rts::core::model::Vector2D vecFromJson(const nlohmann::json& j) {
        return { j.value("x", 0.0f), j.value("y", 0.0f) };
    }

    nlohmann::json orderJson(const rts::core::model::UnitOrder& order) {
        return nlohmann::json {
            { "type", static_cast<int>(order.type) },
            { "targetEntityId", entityRef(order.targetEntityId) },
            { "targetPosition", vecJson(order.targetPosition) },
            { "abilityId", order.abilityId },
            { "buildingTypeId", order.buildingTypeId }
        };
    }

    rts::core::model::UnitOrder orderFromJson(
        const nlohmann::json& j,
        const std::unordered_map<std::uint64_t, rts::core::ecs::EntityId>& remap) {
        rts::core::model::UnitOrder order {};
        order.type = static_cast<rts::core::model::OrderType>(j.value("type", 0));
        order.targetEntityId = remapEntityId(entityIdFromJson(j.value("targetEntityId", nlohmann::json::object())), remap);
        order.targetPosition = vecFromJson(j.value("targetPosition", nlohmann::json::object()));
        order.abilityId = j.value("abilityId", -1);
        order.buildingTypeId = j.value("buildingTypeId", -1);
        return order;
    }

    nlohmann::json asideJson(const std::optional<rts::core::model::Unit::SteppedAside>& aside) {
        if (!aside) {
            return nullptr;
        }
        return nlohmann::json {
            { "postRaw", { aside->post.x.raw(), aside->post.y.raw() } },
            { "ticks", aside->ticks }
        };
    }

    nlohmann::json conversionJson(const std::optional<rts::core::model::Unit::Conversion>& conversion) {
        if (!conversion) {
            return nullptr;
        }
        return nlohmann::json {
            { "target", rts::core::data::typeIdJson(conversion->target) },
            { "building", entityRef(conversion->building) },
            { "progress", conversion->progress },
            { "training", conversion->training }
        };
    }

    nlohmann::json reshapingJson(const std::optional<rts::core::model::Unit::Reshaping>& reshaping) {
        if (!reshaping) {
            return nullptr;
        }
        nlohmann::json j { { "partner", entityRef(reshaping->partner) }, { "ticksLeft", reshaping->ticksLeft } };
        if (reshaping->target.valid()) j["target"] = rts::core::data::typeIdJson(reshaping->target);
        return j;
    }

    nlohmann::json skillsJson(const rts::core::model::Unit::SkillState& skills) {
        auto reveals = nlohmann::json::array();
        for (const auto& reveal : skills.reveals) reveals.push_back({ { "team", reveal.team }, { "ticks", reveal.ticks } });
        // Raw 16.16 integers, as for the anchors below.
        return nlohmann::json {
            { "stillTicks", skills.stillTicks },
            { "cooldownTicks", skills.cooldownTicks },
            { "lastSpotRaw", { skills.lastSpot.x.raw(), skills.lastSpot.y.raw() } },
            { "runFromRaw", { skills.runFrom.x.raw(), skills.runFrom.y.raw() } },
            { "runRaw", skills.run.raw() },
            { "facingRaw", { skills.facing.x.raw(), skills.facing.y.raw() } },
            { "reveals", std::move(reveals) },
            { "calmTicks", skills.calmTicks },
            { "recoveryTicks", skills.recoveryTicks },
            { "struckBuilding", entityRef(skills.struckBuilding) },
            { "hits", skills.hits },
            { "hasteTicks", skills.hasteTicks },
            { "settling", skills.settling },
            { "foldTicks", skills.foldTicks },
            { "repairedHp", skills.repairedHp },
            { "healTicks", skills.healTicks }
        };
    }

    nlohmann::json afflictionsJson(const rts::core::model::Unit::Afflictions& suffers) {
        nlohmann::json marks = nlohmann::json::array();
        for (const auto& mark : suffers.marks) {
            nlohmann::json entry { { "team", mark.team }, { "ticks", mark.ticks } };
            if (mark.huntsAs.valid()) entry["huntsAs"] = rts::core::data::typeIdJson(mark.huntsAs);
            marks.push_back(std::move(entry));
        }
        nlohmann::json lights = nlohmann::json::array();
        for (const auto& light : suffers.lights) {
            lights.push_back({ { "team", light.team }, { "ticks", light.ticks } });
        }
        return nlohmann::json {
            { "marks", marks },
            { "lights", lights },
            { "cutTicks", suffers.cutTicks },
            { "cutShare", suffers.cutShare },
            { "poisonTicks", suffers.poisonTicks },
            { "poisonBeat", suffers.poisonBeat },
            { "poisonPerSecond", suffers.poisonPerSecond },
            { "burnTicks", suffers.burnTicks },
            { "burnBeat", suffers.burnBeat },
            { "burnPerSecond", suffers.burnPerSecond },
            { "slowTicks", suffers.slowTicks },
            { "slowShare", suffers.slowShare },
            { "stunTicks", suffers.stunTicks }
        };
    }

    // A name of the data that belongs to no unit or building, such as what a hunter hunts as.
    rts::core::type::TypeId nameFromJson(const nlohmann::json& j, const char* key) {
        const auto name = j.value(key, std::string {});
        return name.empty() ? rts::core::type::TypeId {} : rts::core::type::TypeId::intern(name);
    }

    rts::core::model::Unit::Afflictions afflictionsFromJson(const nlohmann::json& j) {
        rts::core::model::Unit::Afflictions suffers;
        for (const auto& mark : j.value("marks", nlohmann::json::array())) {
            suffers.marks.push_back({ .team = mark.value("team", 0), .huntsAs = nameFromJson(mark, "huntsAs"),
                                      .ticks = mark.value("ticks", 0) });
        }
        suffers.poisonTicks = j.value("poisonTicks", 0);
        suffers.poisonBeat = j.value("poisonBeat", 0);
        suffers.poisonPerSecond = j.value("poisonPerSecond", 0.0f);
        suffers.burnTicks = j.value("burnTicks", 0);
        suffers.burnBeat = j.value("burnBeat", 0);
        suffers.burnPerSecond = j.value("burnPerSecond", 0.0f);
        suffers.slowTicks = j.value("slowTicks", 0);
        suffers.slowShare = j.value("slowShare", 0.0f);
        suffers.stunTicks = j.value("stunTicks", 0);
        for (const auto& light : j.value("lights", nlohmann::json::array())) {
            suffers.lights.push_back({ .team = light.value("team", 0), .ticks = light.value("ticks", 0) });
        }
        suffers.cutTicks = j.value("cutTicks", 0);
        suffers.cutShare = j.value("cutShare", 0.0f);
        return suffers;
    }

    nlohmann::json unitRuntimeJson(const rts::core::model::Unit::RuntimeState& state) {
        nlohmann::json queue = nlohmann::json::array();
        for (const auto& order : state.orderQueue) {
            queue.push_back(orderJson(order));
        }

        return nlohmann::json {
            { "action", static_cast<int>(state.action) },
            { "animationAction", static_cast<int>(state.animationAction) },
            { "moveTarget", vecJson(state.moveTarget) },
            { "finalTargetWorld", vecJson(state.finalTargetWorld) },
            { "attackMoveTarget", vecJson(state.attackMoveTarget) },
            { "patrolStart", vecJson(state.patrolStart) },
            { "patrolEnd", vecJson(state.patrolEnd) },
            { "patrolDestination", vecJson(state.patrolDestination) },
            { "attackTargetId", entityRef(state.attackTargetId) },
            { "buildTargetId", entityRef(state.buildTargetId) },
            { "attackMoveActive", state.attackMoveActive },
            { "patrolActive", state.patrolActive },
            { "patrolHeadingToEnd", state.patrolHeadingToEnd },
            { "attackRetargetRequested", state.attackRetargetRequested },
            { "orderQueue", queue },
            { "carryingType", rts::core::data::typeIdJson(state.carryingType) },
            { "carryingAmount", state.carryingAmount },
            { "maxCarryAmount", state.maxCarryAmount },
            { "gatherProgressSeconds", state.gatherProgressSeconds },
            { "gatherPhase", static_cast<int>(state.gatherPhase) },
            { "deliveryReady", state.deliveryReady },
            { "workedTicks", state.workedTicks },
            { "targetResourceId", entityRef(state.targetResourceId) },
            { "targetDropOffId", entityRef(state.targetDropOffId) },
            { "attackPhase", static_cast<int>(state.attackPhase) },
            { "attackTimer", state.attackTimer },
            // Raw 16.16 integers, so the anchors survive the round trip exactly.
            { "progressAnchorRaw", { state.progressAnchor.x.raw(), state.progressAnchor.y.raw() } },
            { "blockedTicks", state.blockedTicks },
            { "lingerAnchorRaw", { state.lingerAnchor.x.raw(), state.lingerAnchor.y.raw() } },
            { "lingerTicks", state.lingerTicks },
            { "aside", asideJson(state.aside) },
            { "conversion", conversionJson(state.conversion) },
            { "skills", skillsJson(state.skills) },
            { "afflictions", afflictionsJson(state.afflictions) },
            { "reshaping", reshapingJson(state.reshaping) },
            { "reshapeRest", state.reshapeRest },
            { "grave", { { "remains", state.grave.remains }, { "claim", state.grave.claim },
                         { "summoner", entityRef(state.grave.summoner) }, { "ticksLeft", state.grave.ticksLeft } } },
            { "arrival", { { "ticksLeft", state.arrival.ticksLeft }, { "omenTicks", state.arrival.omenTicks },
                           { "spot", vecJson(state.arrival.spot) }, { "fresh", state.arrival.fresh },
                           { "dashLeft", state.arrival.dashLeft } } },
            { "cast", { { "mpParts", state.cast.mpParts }, { "restTicks", state.cast.restTicks },
                        { "windupTicks", state.cast.windupTicks }, { "spot", vecJson(state.cast.spot) },
                        { "target", entityRef(state.cast.target) }, { "byItself", state.cast.byItself },
                        { "runsItself", state.cast.runsItself } } },
            { "effects", [&state] {
                nlohmann::json effects = nlohmann::json::array();
                for (const auto& effect : state.effects) {
                    effects.push_back({ { "ability", rts::core::data::typeIdJson(effect.ability) }, { "ticks", effect.ticks },
                                        { "shield", effect.shield }, { "idle", effect.idle } });
                }
                return effects;
            }() },
            { "gridPath", [&state] {
                nlohmann::json path = nlohmann::json::array();
                for (const auto& cell : state.gridPath) {
                    path.push_back({ cell.x, cell.y });
                }
                return path;
            }() }
        };
    }

    rts::core::model::Unit::RuntimeState unitRuntimeFromJson(
        const nlohmann::json& j,
        const std::unordered_map<std::uint64_t, rts::core::ecs::EntityId>& remap) {
        rts::core::model::Unit::RuntimeState state {};
        state.action = static_cast<rts::core::model::ActionType>(j.value("action", 0));
        state.animationAction = static_cast<rts::core::model::ActionType>(j.value("animationAction", 0));
        state.moveTarget = vecFromJson(j.value("moveTarget", nlohmann::json::object()));
        state.finalTargetWorld = vecFromJson(j.value("finalTargetWorld", nlohmann::json::object()));
        state.attackMoveTarget = vecFromJson(j.value("attackMoveTarget", nlohmann::json::object()));
        state.patrolStart = vecFromJson(j.value("patrolStart", nlohmann::json::object()));
        state.patrolEnd = vecFromJson(j.value("patrolEnd", nlohmann::json::object()));
        state.patrolDestination = vecFromJson(j.value("patrolDestination", nlohmann::json::object()));
        state.attackTargetId = remapEntityId(entityIdFromJson(j.value("attackTargetId", nlohmann::json::object())), remap);
        state.buildTargetId = remapEntityId(entityIdFromJson(j.value("buildTargetId", nlohmann::json::object())), remap);
        state.attackMoveActive = j.value("attackMoveActive", false);
        state.patrolActive = j.value("patrolActive", false);
        state.patrolHeadingToEnd = j.value("patrolHeadingToEnd", true);
        state.attackRetargetRequested = j.value("attackRetargetRequested", false);
        for (const auto& order : j.value("orderQueue", nlohmann::json::array())) {
            state.orderQueue.push_back(orderFromJson(order, remap));
        }
        state.carryingType = rts::core::data::resourceTypeFromJson(j.value("carryingType", nlohmann::json(0)));
        state.carryingAmount = j.value("carryingAmount", 0);
        state.maxCarryAmount = j.value("maxCarryAmount", 10);
        state.gatherProgressSeconds = j.value("gatherProgressSeconds", 0.0f);
        state.gatherPhase = static_cast<rts::core::model::Unit::GatherPhase>(j.value("gatherPhase", 0));
        state.deliveryReady = j.value("deliveryReady", false);
        state.workedTicks = j.value("workedTicks", 0);
        state.targetResourceId = remapEntityId(entityIdFromJson(j.value("targetResourceId", nlohmann::json::object())), remap);
        state.targetDropOffId = remapEntityId(entityIdFromJson(j.value("targetDropOffId", nlohmann::json::object())), remap);
        state.attackPhase = static_cast<rts::core::model::Unit::AttackPhase>(j.value("attackPhase", 0));
        state.attackTimer = j.value("attackTimer", 0.0f);
        const auto readAnchor = [](const nlohmann::json& from, const char* key,
                                   rts::core::sim::FixedVec2& anchor) {
            if (const auto raw = from.value(key, nlohmann::json::array()); raw.is_array() && raw.size() == 2) {
                anchor = { rts::core::sim::Fixed::fromRaw(raw[0].get<std::int32_t>()),
                           rts::core::sim::Fixed::fromRaw(raw[1].get<std::int32_t>()) };
            }
        };
        readAnchor(j, "progressAnchorRaw", state.progressAnchor);
        state.blockedTicks = j.value("blockedTicks", 0);
        readAnchor(j, "lingerAnchorRaw", state.lingerAnchor);
        state.lingerTicks = j.value("lingerTicks", 0);
        if (const auto aside = j.find("aside"); aside != j.end() && aside->is_object()) {
            readAnchor(*aside, "postRaw", state.aside.emplace().post);
            state.aside->ticks = aside->value("ticks", 0);
        }
        if (const auto conversion = j.find("conversion"); conversion != j.end() && conversion->is_object()) {
            state.conversion = rts::core::model::Unit::Conversion {
                .target = rts::core::data::unitIdFromJson(conversion->value("target", nlohmann::json {})),
                .building = remapEntityId(
                    entityIdFromJson(conversion->value("building", nlohmann::json::object())), remap),
                .progress = conversion->value("progress", 0.0f),
                .training = conversion->value("training", false)
            };
        }
        state.reshapeRest = j.value("reshapeRest", 0);
        if (const auto grave = j.find("grave"); grave != j.end() && grave->is_object()) {
            state.grave = { .remains = grave->value("remains", 0), .claim = grave->value("claim", 0u),
                            .summoner = remapEntityId(
                                entityIdFromJson(grave->value("summoner", nlohmann::json::object())), remap),
                            .ticksLeft = grave->value("ticksLeft", 0) };
        }
        if (const auto arrival = j.find("arrival"); arrival != j.end() && arrival->is_object()) {
            state.arrival = { .ticksLeft = arrival->value("ticksLeft", 0), .omenTicks = arrival->value("omenTicks", 0),
                              .spot = vecFromJson(arrival->value("spot", nlohmann::json::object())),
                              .fresh = arrival->value("fresh", false), .dashLeft = arrival->value("dashLeft", 0.0f) };
        }
        if (const auto cast = j.find("cast"); cast != j.end() && cast->is_object()) {
            state.cast = { .mpParts = cast->value("mpParts", 0), .restTicks = cast->value("restTicks", 0),
                           .windupTicks = cast->value("windupTicks", 0),
                           .spot = vecFromJson(cast->value("spot", nlohmann::json::object())),
                           .target = remapEntityId(entityIdFromJson(cast->value("target", nlohmann::json::object())), remap),
                           .byItself = cast->value("byItself", false), .runsItself = cast->value("runsItself", false) };
        }
        for (const auto& effect : j.value("effects", nlohmann::json::array())) {
            state.effects.push_back({ .ability = nameFromJson(effect, "ability"), .ticks = effect.value("ticks", 0),
                                      .shield = effect.value("shield", 0.0f),
                                      .idle = effect.value("idle", 0) });
        }
        if (const auto reshaping = j.find("reshaping"); reshaping != j.end() && reshaping->is_object()) {
            state.reshaping = rts::core::model::Unit::Reshaping {
                .target = nameFromJson(*reshaping, "target"),
                .partner = remapEntityId(
                    entityIdFromJson(reshaping->value("partner", nlohmann::json::object())), remap),
                .ticksLeft = reshaping->value("ticksLeft", 0)
            };
        }
        state.afflictions = afflictionsFromJson(j.value("afflictions", nlohmann::json::object()));
        if (const auto skills = j.find("skills"); skills != j.end() && skills->is_object()) {
            auto& to = state.skills;
            to.stillTicks = skills->value("stillTicks", 0);
            to.cooldownTicks = skills->value("cooldownTicks", 0);
            readAnchor(*skills, "lastSpotRaw", to.lastSpot);
            readAnchor(*skills, "runFromRaw", to.runFrom);
            to.run = rts::core::sim::Fixed::fromRaw(skills->value("runRaw", 0));
            readAnchor(*skills, "facingRaw", to.facing);
            for (const auto& reveal : skills->value("reveals", nlohmann::json::array())) {
                to.reveals.push_back({ reveal.value("team", 0), reveal.value("ticks", 0) });
            }
            // Up to v21 a unit was shown to one player only.
            if (const int ticks = skills->value("revealTicks", 0); ticks > 0) {
                to.reveals.push_back({ skills->value("revealedTo", 0), ticks });
            }
            to.calmTicks = skills->value("calmTicks", 0);
            to.recoveryTicks = skills->value("recoveryTicks", 0);
            to.struckBuilding = remapEntityId(
                entityIdFromJson(skills->value("struckBuilding", nlohmann::json::object())), remap);
            to.hits = skills->value("hits", 0);
            to.hasteTicks = skills->value("hasteTicks", 0);
            to.settling = skills->value("settling", false);
            to.foldTicks = skills->value("foldTicks", 0);
            to.repairedHp = skills->value("repairedHp", 0);
            to.healTicks = skills->value("healTicks", 0);
        }
        for (const auto& cell : j.value("gridPath", nlohmann::json::array())) {
            if (cell.is_array() && cell.size() == 2) {
                state.gridPath.push_back({ cell[0].get<int>(), cell[1].get<int>() });
            }
        }
        return state;
    }

    nlohmann::json buildingRuntimeJson(const rts::core::model::Building::RuntimeState& state) {
        nlohmann::json queue = nlohmann::json::array();
        for (const auto type : state.trainQueue) {
            queue.push_back(rts::core::data::typeIdJson(type));
        }
        nlohmann::json out {
            { "queue", queue },
            { "trainTimer", state.trainTimer },
            { "hasRallyPoint", state.rally.has_value() },
            { "completed", state.completed },
            { "buildTime", state.buildTime },
            { "buildProgress", state.buildProgress },
            { "autoRepair", state.autoRepair },
            { "hurried", state.hurried }
        };
        if (const auto& m = state.mend; m != rts::core::model::Building::Mend {}) {
            out["mend"] = { { "calmTicks", m.calmTicks }, { "beat", m.beat }, { "work", m.work },
                            { "paidHp", m.paidHp }, { "restTicks", m.restTicks } };
        }
        if (state.rally) {
            out["rallyPoint"] = vecJson(state.rally->point);
            if (state.rally->gather) {
                out["rallyGather"] = rts::core::data::typeIdJson(*state.rally->gather);
            }
        }
        return out;
    }

    rts::core::model::Building::RuntimeState buildingRuntimeFromJson(const nlohmann::json& j) {
        rts::core::model::Building::RuntimeState state {};
        for (const auto& type : j.value("queue", nlohmann::json::array())) {
            if (const auto unit = rts::core::data::queuedIdFromJson(type); unit.valid()) {
                state.trainQueue.push_back(unit);
            }
        }
        state.trainTimer = j.value("trainTimer", 0.0f);
        if (j.value("hasRallyPoint", false)) {
            state.rally.emplace().point = vecFromJson(j.value("rallyPoint", nlohmann::json::object()));
            if (j.contains("rallyGather")) {
                state.rally->gather = rts::core::data::resourceTypeFromJson(j["rallyGather"]);
            }
        }
        state.completed = j.value("completed", true);
        state.autoRepair = j.value("autoRepair", false);
        state.hurried = j.value("hurried", false);
        if (const auto mend = j.find("mend"); mend != j.end() && mend->is_object()) {
            state.mend = { .calmTicks = mend->value("calmTicks", 0), .beat = mend->value("beat", 0),
                           .work = mend->value("work", 0), .paidHp = mend->value("paidHp", 0),
                           .restTicks = mend->value("restTicks", 0) };
        }
        state.buildTime = j.value("buildTime", 0.0f);
        state.buildProgress = j.value("buildProgress", 0.0f);
        return state;
    }
}

namespace rts::core::manager::snapshot {
    void restoreRecord(world::GameWorld& world, const nlohmann::json& doc) {
        const auto saved = doc.value("record", nlohmann::json::object());
        world::MatchRecord record;
        record.complete = saved.value("complete", false);
        const auto endTick = world.gameResult() == world::GameResult::InProgress
            ? 0u : static_cast<std::uint64_t>(world.currentTick());
        record.endTick = static_cast<sim::TickCount>(saved.value("endTick", endTick));
        for (const auto& p : saved.value("players", nlohmann::json::array())) {
            record.players[p.value("player", model::TeamId::Neutral)] = {
                .goldGathered = p.value("gold", 0), .manaGathered = p.value("mana", 0),
                .unitsTrained = p.value("trained", 0), .unitsLost = p.value("lost", 0),
                .goldWasted = p.value("goldWasted", 0), .manaWasted = p.value("manaWasted", 0)
            };
        }
        for (const auto& a : saved.value("army", nlohmann::json::array())) {
            record.army[a.value("player", model::TeamId::Neutral)] = a.value("counts", std::vector<int> {});
        }
        world.setRecord(std::move(record));
    }

    nlohmann::json capture(
        const world::GameWorld& world,
        const std::string& mapPath,
        const bool enemyAiPassive,
        const nlohmann::json& aiStates) {
        using json = nlohmann::json;
        json doc;
        doc["version"] = kSaveVersion;
        doc["localPlayer"] = world.localPlayerId();
        json slots = json::array();
        for (const auto& slot : world.players()) {
            slots.push_back({
                { "id", slot.id },
                { "alliance", slot.alliance },
                { "controller", static_cast<int>(slot.controller) },
                { "color", static_cast<int>(slot.color) },
                { "race", data::typeIdJson(data::DataRegistry::global().raceOrDefault(slot.race).typeId) },
                { "eliminated", slot.eliminated }
            });
        }
        doc["slots"] = slots;
        doc["map"] = mapPath;
        doc["enemyAiPassive"] = enemyAiPassive;
        doc["tick"] = static_cast<std::uint64_t>(world.currentTick());
        doc["worldHash"] = world.worldHash();
        doc["gameResult"] = static_cast<int>(world.gameResult());
        doc["ais"] = aiStates;

        json players = json::array();
        for (const auto& slot : world.players()) {
            const int team = slot.id;
            const auto& r = world.playerResources(team);
            players.push_back({
                { "team", team }, { "gold", r.gold }, { "mana", r.mana },
                { "foodUsed", r.foodUsed }, { "foodCapacity", r.foodCapacity }, { "army", r.army },
                { "remains", r.remains }, { "remainsTicks", r.remainsTicks }
            });
        }
        doc["players"] = players;

        json remains = json::array();
        for (const auto& one : world.remains()) {
            remains.push_back({ { "id", one.id }, { "position", vecJson(one.position) }, { "ticksLeft", one.ticksLeft } });
        }
        doc["remains"] = { { "nextId", world.nextRemainsId() }, { "list", remains } };

        json pacts = json::array();
        for (const auto& slot : world.players()) {
            const auto& p = world.pacts(slot.id);
            if (!p.any()) continue;
            json waiting = json::array(), coming = json::array();
            for (const auto kind : p.waiting) waiting.push_back(data::typeIdJson(kind));
            for (const auto kind : p.coming) coming.push_back(data::typeIdJson(kind));
            pacts.push_back({ { "player", slot.id }, { "waiting", waiting }, { "coming", coming }, { "held", p.held },
                              { "throneTicks", p.throneTicks }, { "gate", entityRef(p.gate) }, { "spot", vecJson(p.spot) },
                              { "omenTicks", p.omenTicks }, { "gateRest", p.gateRest } });
        }
        doc["pacts"] = pacts;

        json research = json::array();
        for (const auto& slot : world.players()) {
            const auto& done = world.research(slot.id).done;
            if (done.empty()) continue;
            json steps = json::array();
            for (const auto step : done) steps.push_back(data::typeIdJson(step));
            research.push_back({ { "player", slot.id }, { "done", steps } });
        }
        doc["research"] = research;

        json zones = json::array();
        for (const auto& zone : world.zones()) {
            zones.push_back({ { "ability", data::typeIdJson(zone.ability) }, { "team", zone.team },
                              { "caster", entityRef(zone.caster) }, { "spot", vecJson(zone.spot) },
                              { "ticksLeft", zone.ticksLeft }, { "radius", zone.radius } });
        }
        doc["zones"] = zones;

        json recorded = json::array();
        for (const auto& [player, r] : world.record().players) {
            recorded.push_back({
                { "player", player }, { "gold", r.goldGathered }, { "mana", r.manaGathered },
                { "trained", r.unitsTrained }, { "lost", r.unitsLost },
                { "goldWasted", r.goldWasted }, { "manaWasted", r.manaWasted }
            });
        }
        json armies = json::array();
        for (const auto& [player, counts] : world.record().army) {
            armies.push_back({ { "player", player }, { "counts", counts } });
        }
        doc["record"] = {
            { "players", recorded },
            { "army", armies },
            { "endTick", static_cast<std::uint64_t>(world.record().endTick) },
            { "complete", world.record().complete }
        };

        json entities = json::array();
        for (const auto& el : world.getElements()) {
            // Dead elements are saved too: they stay in the live world (hash order,
            // corpses, projectile targets), so dropping them would shift the
            // restored match.
            auto ge = std::dynamic_pointer_cast<model::IGameElement>(el);
            if (!ge) {
                continue;
            }
            const auto pos = ge->getPosition();
            json entity {
                { "saveId", entityRef(ge->entityId()) },
                { "position", vecJson(pos) },
                { "team", ge->getTeamId() }
            };
            if (auto u = std::dynamic_pointer_cast<model::Unit>(el)) {
                entity["kind"] = "unit";
                entity["type"] = data::typeIdJson(u->typeId());
                entity["hp"] = u->getHp();
                entity["runtime"] = unitRuntimeJson(u->runtimeState());
            } else if (auto b = std::dynamic_pointer_cast<model::Building>(el)) {
                entity["kind"] = "building";
                entity["type"] = data::typeIdJson(b->typeId());
                entity["hp"] = b->getHp();
                entity["runtime"] = buildingRuntimeJson(b->runtimeState());
            } else if (auto rn = std::dynamic_pointer_cast<model::ResourceNode>(el)) {
                entity["kind"] = "resource";
                entity["type"] = data::typeIdJson(rn->type());
                entity["totalAmount"] = rn->totalAmount();
                entity["remaining"] = rn->remaining();
                entity["gatherAmount"] = rn->gatherAmountPerTrip();
                entity["gatherDurationSeconds"] = rn->gatherDurationSeconds();
                entity["maxGatherers"] = rn->maxGatherers();
                entity["depletedGatherAmount"] = rn->depletedGatherAmount();
            } else {
                continue;
            }
            entities.push_back(std::move(entity));
        }
        doc["entities"] = entities;

        // EntityId allocator (generations, alive flags, free-list order), so the
        // load restores identical handles and future spawns get identical ids.
        const auto ids = world.entityState();
        json alive = json::array();
        for (const bool a : ids.alive) alive.push_back(a);
        doc["entityManager"] = {
            { "generations", ids.generations },
            { "alive", alive },
            { "free", ids.freeIndices }
        };

        // In-flight projectiles (targets by EntityId; dead targets stay resolvable
        // through the saved element list).
        json projectiles = json::array();
        for (const auto& projectile : world.projectiles()) {
            if (!projectile || projectile->expired()) continue;
            projectiles.push_back({
                { "position", vecJson(projectile->position()) },
                { "target", entityRef(projectile->target()
                                          ? projectile->target()->entityId()
                                          : ecs::InvalidEntityId) },
                { "lastKnownTarget", vecJson(projectile->lastKnownTargetPosition()) },
                { "inAir", projectile->targetLayer() == data::MovementDomain::Air },
                { "angle", projectile->angleDeg() },
                { "damage", projectile->damage() },
                { "owner", projectile->ownerTeamId() },
                { "shooter", entityRef(projectile->shooter()) },
                { "speed", projectile->speed() },
                { "weapon", static_cast<int>(projectile->weaponType()) },
                { "splash", { { "inner", projectile->splash().inner },
                              { "mid", projectile->splash().mid },
                              { "outer", projectile->splash().outer },
                              { "share", projectile->splash().share },
                              { "maxOthers", projectile->splash().maxOthers },
                              { "buildingShare", projectile->splash().buildingShare },
                              { "width", projectile->splash().width },
                              { "fuseSeconds", projectile->splash().fuseSeconds } } },
                { "fuseLeft", projectile->fuseLeft() },
                { "origin", vecJson(projectile->origin()) },
                { "kind", data::typeIdJson(projectile->blow().kind) },
                { "special", projectile->blow().special },
                { "sprite", projectile->spriteKey() }
            });
        }
        doc["projectiles"] = projectiles;
        return doc;
    }

    void restore(
        world::GameWorld& world,
        const nlohmann::json& doc,
        const std::function<void(model::Building&)>& onBuilding) {
        using json = nlohmann::json;
        if (doc.contains("slots")) {
            std::vector<model::PlayerSlot> slots;
            for (const auto& s : doc.value("slots", json::array())) {
                model::PlayerSlot slot;
                slot.id = s.value("id", model::TeamId::Neutral);
                slot.alliance = s.value("alliance", slot.id);
                slot.controller = static_cast<model::PlayerController>(s.value("controller", 1));
                slot.color = static_cast<model::PlayerColor>(
                    s.value("color", static_cast<int>(model::defaultPlayerColor(slot.id))));
                slot.eliminated = s.value("eliminated", false);
                slot.race = data::raceIdFromJson(s.value("race", json {}));
                slots.push_back(slot);
            }
            world.setPlayers(std::move(slots), doc.value("localPlayer", model::TeamId::Player));
        } else {
            // Pre-v3 saves were always human player 1 vs AI player 2.
            world.setPlayers({
                model::PlayerSlot { model::TeamId::Player, model::TeamId::Player,
                                    model::PlayerController::Human, model::PlayerColor::Blue, false },
                model::PlayerSlot { model::TeamId::Enemy, model::TeamId::Enemy,
                                    model::PlayerController::Ai, model::PlayerColor::Red, false }
            }, model::TeamId::Player);
        }

        for (const auto& p : doc.value("players", json::array())) {
            model::PlayerResourceState r {};
            r.gold = p.value("gold", r.gold);
            r.mana = p.value("mana", r.mana);
            r.foodUsed = p.value("foodUsed", 0);
            r.foodCapacity = p.value("foodCapacity", 0);
            r.army = p.value("army", 0);
            r.remains = p.value("remains", 0);
            r.remainsTicks = p.value("remainsTicks", 0);
            world.setPlayerResources(p.value("team", model::TeamId::Neutral), r);
        }

        const auto left = doc.value("remains", json::object());
        std::vector<world::Remains> remains;
        for (const auto& one : left.value("list", json::array())) {
            remains.push_back({ one.value("id", 0u), vecFromJson(one.value("position", json::object())),
                                one.value("ticksLeft", 0) });
        }
        world.restoreRemains(std::move(remains), left.value("nextId", 1u));

        std::unordered_map<std::uint64_t, ecs::EntityId> entityRemap;
        std::vector<std::pair<std::shared_ptr<model::Unit>, json>> pendingUnitRuntime;
        std::vector<std::pair<std::shared_ptr<model::Building>, json>> pendingBuildingRuntime;

        // v4 saves carry the allocator: restore exact ids instead of remapping.
        const bool exactIds = doc.contains("entityManager");
        if (exactIds) {
            const auto& em = doc["entityManager"];
            ecs::EntityManager::State ids;
            ids.generations = em.value("generations", std::vector<std::uint32_t> {});
            for (const auto& a : em.value("alive", json::array())) ids.alive.push_back(a.get<bool>());
            ids.freeIndices = em.value("free", std::vector<std::uint32_t> {});
            world.restoreEntityState(std::move(ids));
        }
        std::unordered_map<std::uint64_t, model::IGameElement*> elementById;

        if (doc.contains("entities")) {
            for (const auto& e : doc.value("entities", json::array())) {
                const std::string kind = e.value("kind", std::string {});
                const auto oldId = entityIdFromJson(e.value("saveId", json::object()));
                const auto pos = vecFromJson(e.value("position", json::object()));
                const int team = e.value("team", model::TeamId::Neutral);

                std::shared_ptr<model::IGameElement> created;
                if (kind == "building") {
                    const auto type = data::buildingIdFromJson(e.value("type", json(0)));
                    if (!type.valid()) continue;
                    auto building = std::make_shared<model::Building>(type, pos, team);
                    onBuilding(*building);
                    building->setHp(e.value("hp", building->getMaxHp()));
                    created = building;
                    pendingBuildingRuntime.emplace_back(building, e.value("runtime", json::object()));
                } else if (kind == "unit") {
                    const auto unitId = data::unitIdFromJson(e.value("type", json(0)));
                    if (!unitId.valid()) continue;
                    auto unit = std::make_shared<model::Unit>(unitId);
                    unit->setPosition(pos);
                    unit->setTeamId(team);
                    unit->setHp(e.value("hp", unit->getMaxHp()));
                    created = unit;
                    pendingUnitRuntime.emplace_back(unit, e.value("runtime", json::object()));
                } else if (kind == "resource") {
                    const auto type = data::resourceTypeFromJson(e.value("type", json(0)));
                    const auto data = core::data::resourceStaticDataFor(type);
                    auto node = std::make_shared<model::ResourceNode>(
                        pos,
                        type,
                        e.value("totalAmount", data.initialAmount),
                        e.value("gatherAmount", data.gatherAmountPerTrip),
                        e.value("gatherDurationSeconds", data.gatherDurationSeconds),
                        e.value("maxGatherers", data.maxGatherers),
                        e.value("depletedGatherAmount", data.gatherAmountWhenDepleted),
                        data.needsExtractor);
                    node->setRemaining(e.value("remaining", data.initialAmount));
                    created = node;
                }

                if (created) {
                    if (exactIds) {
                        world.restoreElement(created, oldId);
                    } else {
                        world.addElement(created);
                    }
                    if (ecs::isValid(oldId)) {
                        entityRemap[entityKey(oldId)] = created->entityId();
                        elementById[entityKey(oldId)] = created.get();
                    }
                }
            }

            for (const auto& saved : doc.value("research", json::array())) {
                auto& research = world.research(saved.value("player", model::TeamId::Neutral));
                for (const auto& name : saved.value("done", json::array())) {
                    const auto step = type::TypeId::intern(name.get<std::string>());
                    if (data::DataRegistry::global().researchStep(step)) research.add(step);
                }
            }
            ResearchSystem::restore(world);

            // Runtime state is restored after every entity exists so references
            // (attack/gather/build targets) can be remapped to the new ids.
            for (const auto& [building, runtime] : pendingBuildingRuntime) {
                building->restoreRuntimeState(buildingRuntimeFromJson(runtime));
            }
            // Workers take their places at the veins again, which only a finished mine opens.
            EconomySystem {}.refreshExtractors(world);
            for (const auto& [unit, runtime] : pendingUnitRuntime) {
                auto state = unitRuntimeFromJson(runtime, entityRemap);
                if (!runtime.contains("cast")) state.cast = unit->cast();  // from before v19
                unit->restoreRuntimeState(state);
            }
            for (const auto& saved : doc.value("zones", json::array())) {
                const auto* ability = data::DataRegistry::global().ability(nameFromJson(saved, "ability"));
                world.zones().push_back({ .ability = nameFromJson(saved, "ability"), .team = saved.value("team", 0),
                                          .caster = remapEntityId(entityIdFromJson(saved.value("caster", json::object())), entityRemap),
                                          .spot = vecFromJson(saved.value("spot", json::object())),
                                          .ticksLeft = saved.value("ticksLeft", 0),
                                          .radius = saved.value("radius", ability ? ability->radius : 0.0f) });  // from before v20
            }
            for (const auto& saved : doc.value("pacts", json::array())) {
                auto& p = world.pacts(saved.value("player", model::TeamId::Neutral));
                for (const auto& [key, to] : { std::pair { "waiting", &p.waiting }, { "coming", &p.coming } }) {
                    for (const auto& kind : saved.value(key, json::array())) {
                        if (const auto id = data::unitIdFromJson(kind); id.valid()) to->push_back(id);
                    }
                }
                p.held = saved.value("held", false);
                p.throneTicks = saved.value("throneTicks", 0);
                p.gate = remapEntityId(entityIdFromJson(saved.value("gate", json::object())), entityRemap);
                p.spot = vecFromJson(saved.value("spot", json::object()));
                p.omenTicks = saved.value("omenTicks", 0);
                p.gateRest = saved.value("gateRest", 0);
            }

            for (const auto& p : doc.value("projectiles", json::array())) {
                const auto targetId = entityIdFromJson(p.value("target", json::object()));
                model::IGameElement* target = nullptr;
                if (ecs::isValid(targetId)) {
                    if (const auto it = elementById.find(entityKey(targetId)); it != elementById.end()) {
                        target = it->second;
                    }
                }
                const auto splash = p.value("splash", json::object());
                world.restoreProjectile(
                    vecFromJson(p.value("position", json::object())),
                    target,
                    vecFromJson(p.value("lastKnownTarget", json::object())),
                    p.value("inAir", false) ? data::MovementDomain::Air : data::MovementDomain::Ground,
                    p.value("angle", 0.0f),
                    p.value("damage", 0.0f),
                    p.value("owner", model::TeamId::Neutral),
                    entityIdFromJson(p.value("shooter", json::object())),
                    p.value("speed", 0.0f),
                    static_cast<data::WeaponType>(p.value("weapon", 0)),
                    data::SplashRadii { splash.value("inner", 0.0f),
                                        splash.value("mid", 0.0f),
                                        splash.value("outer", 0.0f),
                                        splash.value("share", 0.0f),
                                        splash.value("maxOthers", 0),
                                        splash.value("buildingShare", 1.0f),
                                        splash.value("width", 0.0f),
                                        splash.value("fuseSeconds", 0.0f) },
                    p.value("sprite", std::string {}),
                    vecFromJson(p.value("origin", json::object())),
                    { .kind = nameFromJson(p, "kind"), .special = p.value("special", false) },
                    p.value("fuseLeft", 0.0f));
            }
            return;
        }

        // Pre-v2 saves: flat lists with visible state only.
        for (const auto& b : doc.value("buildings", json::array())) {
            const auto type = data::buildingIdFromJson(b.value("type", json(0)));
            if (!type.valid()) continue;
            const model::Vector2D pos { b.value("x", 0.0f), b.value("y", 0.0f) };
            const int team = b.value("team", model::TeamId::Neutral);
            auto building = std::make_shared<model::Building>(type, pos, team);
            onBuilding(*building);
            building->setHp(b.value("hp", building->getMaxHp()));
            if (!b.value("completed", true)) {
                const auto& data = data::DataRegistry::global().buildingOrDefault(type);
                building->beginConstruction(data.buildTimeSeconds, building->getHp());
            }
            world.addElement(building);
            for (const auto& q : b.value("queue", json::array())) {
                if (const auto unit = data::unitIdFromJson(q); unit.valid()) {
                    building->trainUnit(unit);
                }
            }
        }

        for (const auto& u : doc.value("units", json::array())) {
            const auto unitId = data::unitIdFromJson(u.value("type", json(0)));
            if (!unitId.valid()) continue;
            auto unit = std::make_shared<model::Unit>(unitId);
            unit->setPosition({ u.value("x", 0.0f), u.value("y", 0.0f) });
            unit->setTeamId(u.value("team", model::TeamId::Neutral));
            unit->setHp(u.value("hp", unit->getMaxHp()));
            world.addElement(unit);
        }

        for (const auto& r : doc.value("resources", json::array())) {
            const auto data = core::data::resourceStaticDataFor(
                static_cast<model::ResourceNode::ResourceType>(r.value("type", 0)));
            const model::Vector2D pos { r.value("x", 0.0f), r.value("y", 0.0f) };
            auto node = std::make_shared<model::ResourceNode>(
                pos, data.resourceType, data.initialAmount,
                data.gatherAmountPerTrip, data.gatherDurationSeconds, data.maxGatherers,
                data.gatherAmountWhenDepleted, data.needsExtractor);
            node->setRemaining(r.value("remaining", data.initialAmount));
            world.addElement(node);
        }
    }
}
