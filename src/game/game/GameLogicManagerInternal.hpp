#pragma once
//
// GameLogicManager 구현 파일들이 공유하는 내부 헤더.
//
// GameLogicManager.cpp 가 105 KB 였을 때 한 파일에 있던 인클루드와 파일 로컬
// 헬퍼를 모아둔 것이다. 클래스 구조는 바뀌지 않았고 멤버 함수 정의만 여러 번역
// 단위에 나눠 담았다 (docs/12-ROADMAP.md Phase 1.3).
//
// GameLogicManager*.cpp 에서만 포함한다. 공개 API 가 아니라서 include/ 가 아닌
// src/ 에 둔다. 같은 디렉터리이므로 #include "GameLogicManagerInternal.hpp" 로
// 참조한다 (src/ 는 인클루드 경로에 없다).
//
// 원래 익명 네임스페이스에 있던 헬퍼는 여러 TU 에서 쓰이므로 named namespace 로
// 옮기고 inline 을 붙였다. 상수는 constexpr 이라 TU 마다 내부 링키지 사본을
// 가지며 ODR 문제가 없다.

#include "game/game/GameLogicManager.hpp"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/app/SessionContext.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/sim/SimVersion.hpp"
#include "core/type/TypeId.hpp"

#include <nlohmann/json.hpp>

#include <core/model/Unit.hpp>
#include <core/model/UnitType.hpp>
#include <core/model/Building.hpp>
#include <core/model/PlayerResourceState.hpp>
#include <core/model/ResourceNode.hpp>
#include <core/data/UnitStaticData.hpp>
#include <core/data/BuildingStaticData.hpp>
#include <core/data/ResourceStaticData.hpp>
#include <core/data/DataRegistry.hpp>
#include <core/data/DataPaths.hpp>
#include <core/map/MapData.hpp>
#include <core/tech/TechTreeValidator.hpp>
#include <core/world/GameWorld.hpp>
#include <core/world/WorldRuntimeServices.hpp>

namespace rts::core::manager::glm_detail {
    // ── 타입 식별자 직렬화 (Phase 1.6c) ─────────────────────────────────────
    //
    // 세이브·리플레이에는 enum 인덱스가 아니라 문자열 id 를 쓴다. enum 순서를
    // 바꾸면 옛 세이브가 **조용히** 다른 유닛으로 복원되던 문제를 없앤다.
    //
    // 읽기는 둘 다 받는다: 문자열이면 새 포맷, 숫자면 v2 이전 포맷이다.
    // 옛 세이브를 못 읽게 만들 이유는 없다.
    template <typename EnumT>
    nlohmann::json typeIdJson(const EnumT value) {
        const auto tid = rts::core::data::DataRegistry::global().typeIdFor(value);
        if (tid.valid()) {
            return std::string { tid.str() };
        }
        return static_cast<int>(value);  // 레지스트리에 없는 값 — 옛 방식으로 남긴다
    }

    // 문자열 id 또는 숫자 인덱스를 enum 으로. resolve 는 TypeId -> enum 변환기다.
    template <typename EnumT, typename ResolveFn>
    EnumT typeFromJson(const nlohmann::json& node, const EnumT fallback, ResolveFn resolve) {
        if (node.is_string()) {
            if (const auto tid = rts::core::type::TypeId::find(node.get<std::string>())) {
                if (const auto e = resolve(*tid)) {
                    return *e;
                }
            }
            return fallback;  // 모르는 id — 폴백으로 복원하고 계속 간다
        }
        if (node.is_number_integer()) {
            return static_cast<EnumT>(node.get<int>());  // v2 이전 세이브
        }
        return fallback;
    }

    inline ::rts::UnitType unitTypeFromJson(const nlohmann::json& node) {
        return typeFromJson(node, ::rts::UnitType::Warrior,
                            [](const rts::core::type::TypeId t) {
                                return rts::core::data::DataRegistry::global().unitEnumFor(t);
                            });
    }

    inline rts::core::model::BuildingType buildingTypeFromJson(const nlohmann::json& node) {
        return typeFromJson(node, rts::core::model::BuildingType::Barracks,
                            [](const rts::core::type::TypeId t) {
                                return rts::core::data::DataRegistry::global().buildingEnumFor(t);
                            });
    }

    inline rts::core::model::ResourceNode::ResourceType resourceTypeFromJson(
        const nlohmann::json& node) {
        return typeFromJson(node, rts::core::model::ResourceNode::ResourceType::Gold,
                            [](const rts::core::type::TypeId t) {
                                return rts::core::data::DataRegistry::global().resourceEnumFor(t);
                            });
    }

    constexpr float kAttackTargetPickRadius = 64.0f;
    constexpr float kAttackTargetPickRadiusSq = kAttackTargetPickRadius * kAttackTargetPickRadius;
    constexpr float kAttackMoveAcquireRadius = 220.0f;
    // Upper bound on a target's body radius (largest building footprint half-
    // diagonal) used to widen acquisition queries before per-target edge gating.
    constexpr float kMaxTargetHitRadius = 200.0f;

    // Portfolio mode: keep the enemy passive (no waves, no defensive sorties, no
    // idle auto-acquire) so it never marches on the player. The economy (workers/
    // production) still runs. Set false to restore the aggressive AI.
    constexpr bool kAiPassive = true;

    inline float distanceSq(
        const rts::core::model::Vector2D& a,
        const rts::core::model::Vector2D& b) {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        return dx * dx + dy * dy;
    }

    inline bool selectionContains(
        const rts::core::manager::SelectionSystem::SelectedList& selected,
        const rts::core::model::IGameElement* candidate) {
        for (const auto& weak : selected) {
            if (auto element = weak.lock(); element.get() == candidate) {
                return true;
            }
        }

        return false;
    }

    inline bool isOpposingTeam(const int attackerTeamId, const int targetTeamId) {
        return attackerTeamId != rts::core::model::TeamId::Neutral &&
               targetTeamId != rts::core::model::TeamId::Neutral &&
               attackerTeamId != targetTeamId;
    }

    inline std::uint64_t entityKey(const rts::core::ecs::EntityId id) {
        return (static_cast<std::uint64_t>(id.index) << 32) | id.generation;
    }

    inline nlohmann::json entityRef(const rts::core::ecs::EntityId id) {
        return nlohmann::json { { "index", id.index }, { "generation", id.generation } };
    }

    inline rts::core::ecs::EntityId entityIdFromJson(const nlohmann::json& j) {
        return rts::core::ecs::EntityId {
            j.value("index", rts::core::ecs::InvalidEntityId.index),
            j.value("generation", rts::core::ecs::InvalidEntityId.generation)
        };
    }

    inline rts::core::ecs::EntityId remapEntityId(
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

    inline nlohmann::json vecJson(const rts::core::model::Vector2D& v) {
        return nlohmann::json { { "x", v.x }, { "y", v.y } };
    }

    inline rts::core::model::Vector2D vecFromJson(const nlohmann::json& j) {
        return { j.value("x", 0.0f), j.value("y", 0.0f) };
    }

    inline nlohmann::json orderJson(const rts::core::model::UnitOrder& order) {
        return nlohmann::json {
            { "type", static_cast<int>(order.type) },
            { "targetEntityId", entityRef(order.targetEntityId) },
            { "targetPosition", vecJson(order.targetPosition) },
            { "abilityId", order.abilityId },
            { "buildingTypeId", order.buildingTypeId }
        };
    }

    inline rts::core::model::UnitOrder orderFromJson(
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

    inline nlohmann::json unitRuntimeJson(const rts::core::model::Unit::RuntimeState& state) {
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
            { "carryingType", typeIdJson(state.carryingType) },
            { "carryingAmount", state.carryingAmount },
            { "maxCarryAmount", state.maxCarryAmount },
            { "gatherProgressSeconds", state.gatherProgressSeconds },
            { "gatherPhase", static_cast<int>(state.gatherPhase) },
            { "deliveryReady", state.deliveryReady },
            { "targetResourceId", entityRef(state.targetResourceId) },
            { "targetDropOffId", entityRef(state.targetDropOffId) },
            { "attackPhase", static_cast<int>(state.attackPhase) },
            { "attackTimer", state.attackTimer }
        };
    }

    inline rts::core::model::Unit::RuntimeState unitRuntimeFromJson(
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
        state.carryingType = resourceTypeFromJson(j.value("carryingType", nlohmann::json(0)));
        state.carryingAmount = j.value("carryingAmount", 0);
        state.maxCarryAmount = j.value("maxCarryAmount", 10);
        state.gatherProgressSeconds = j.value("gatherProgressSeconds", 0.0f);
        state.gatherPhase = static_cast<rts::core::model::Unit::GatherPhase>(j.value("gatherPhase", 0));
        state.deliveryReady = j.value("deliveryReady", false);
        state.targetResourceId = remapEntityId(entityIdFromJson(j.value("targetResourceId", nlohmann::json::object())), remap);
        state.targetDropOffId = remapEntityId(entityIdFromJson(j.value("targetDropOffId", nlohmann::json::object())), remap);
        state.attackPhase = static_cast<rts::core::model::Unit::AttackPhase>(j.value("attackPhase", 0));
        state.attackTimer = j.value("attackTimer", 0.0f);
        return state;
    }

    inline nlohmann::json buildingRuntimeJson(const rts::core::model::Building::RuntimeState& state) {
        nlohmann::json queue = nlohmann::json::array();
        for (const auto type : state.trainQueue) {
            queue.push_back(typeIdJson(type));
        }
        return nlohmann::json {
            { "queue", queue },
            { "trainTimer", state.trainTimer },
            { "rallyPoint", vecJson(state.rallyPoint) },
            { "hasRallyPoint", state.hasRallyPoint },
            { "completed", state.completed },
            { "buildTime", state.buildTime },
            { "buildProgress", state.buildProgress }
        };
    }

    inline rts::core::model::Building::RuntimeState buildingRuntimeFromJson(const nlohmann::json& j) {
        rts::core::model::Building::RuntimeState state {};
        for (const auto& type : j.value("queue", nlohmann::json::array())) {
            state.trainQueue.push_back(unitTypeFromJson(type));
        }
        state.trainTimer = j.value("trainTimer", 0.0f);
        state.rallyPoint = vecFromJson(j.value("rallyPoint", nlohmann::json::object()));
        state.hasRallyPoint = j.value("hasRallyPoint", false);
        state.completed = j.value("completed", true);
        state.buildTime = j.value("buildTime", 0.0f);
        state.buildProgress = j.value("buildProgress", 0.0f);
        return state;
    }

    inline void applyMapTerrain(
        rts::core::world::GameWorld& world,
        const rts::core::map::MapData& map) {
        world.initTileMap(map.width, map.height, map.tileSize);
        for (const auto& tile : map.blockedTiles) {
            world.setTileBlocked(tile.x, tile.y, true);
        }
    }

    inline const char* resultName(const rts::core::world::GameResult result) {
        using rts::core::world::GameResult;
        switch (result) {
            case GameResult::Victory: return "victory";
            case GameResult::Defeat: return "defeat";
            case GameResult::InProgress: return "in_progress";
        }
        return "unknown";
    }
}
