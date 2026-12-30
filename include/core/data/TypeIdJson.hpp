#pragma once

#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/UnitType.hpp"
#include "core/type/TypeId.hpp"

// ── 세이브용 타입 식별자 직렬화 (Phase 1.6c) ────────────────────────────────
//
// 세이브에는 enum 인덱스가 아니라 문자열 id 를 쓴다. enum 순서를 바꾸면 옛
// 세이브가 **조용히** 다른 유닛으로 복원되던 문제를 없앤다.
//
// 읽기는 둘 다 받는다: 문자열이면 새 포맷(v5), 숫자면 v4 이전 포맷이다.
namespace rts::core::data {
    template <typename EnumT>
    nlohmann::json typeIdJson(const EnumT value) {
        const auto tid = DataRegistry::global().typeIdFor(value);
        if (tid.valid()) {
            return std::string { tid.str() };
        }
        return static_cast<int>(value);  // 레지스트리에 없는 값 — 옛 방식으로 남긴다
    }

    inline nlohmann::json typeIdJson(const type::TypeId id) {
        return std::string { id.str() };
    }

    // 문자열 id 또는 숫자 인덱스를 enum 으로(자원만 쓴다). resolve 는 TypeId -> enum 변환기다.
    template <typename EnumT, typename ResolveFn>
    EnumT typeFromJson(const nlohmann::json& node, const EnumT fallback, ResolveFn resolve) {
        if (node.is_string()) {
            if (const auto tid = type::TypeId::find(node.get<std::string>())) {
                if (const auto e = resolve(*tid)) {
                    return *e;
                }
            }
            return fallback;  // 모르는 id — 폴백으로 복원하고 계속 간다
        }
        if (node.is_number_integer()) {
            return static_cast<EnumT>(node.get<int>());
        }
        return fallback;
    }

    // 유닛은 데이터에만 있을 수도 있으므로 enum 을 거치지 않는다. 숫자는 옛 파일의 enum
    // 인덱스다. 모르는 유닛이면 로그를 남기고 무효한 id 를 돌려준다 — 부르는 쪽이 그 항목을
    // 건너뛴다. 다른 유닛으로 바꿔 넣으면 게임이 조용히 달라진다.
    inline type::TypeId unitIdFromJson(const nlohmann::json& node) {
        const auto& registry = DataRegistry::global();
        const UnitStaticData* d = nullptr;
        if (node.is_string()) {
            d = registry.unitById(node.get<std::string>());
        } else if (node.is_number_integer()) {
            d = registry.unit(registry.typeIdFor(static_cast<::rts::UnitType>(node.get<int>())));
        }
        if (!d) {
            std::cerr << "[TypeIdJson] unknown unit " << node.dump() << ", skipped\n";
            return {};
        }
        return d->typeId;
    }

    // 건물의 대기열에 있는 것: 유닛이거나 연구의 한 단계다.
    inline type::TypeId queuedIdFromJson(const nlohmann::json& node) {
        const auto id = node.is_string() ? type::TypeId::intern(node.get<std::string>()) : type::TypeId {};
        return DataRegistry::global().researchStep(id) ? id : unitIdFromJson(node);
    }

    // 건물도 같다.
    inline type::TypeId buildingIdFromJson(const nlohmann::json& node) {
        const auto& registry = DataRegistry::global();
        const BuildingStaticData* d = nullptr;
        if (node.is_string()) {
            d = registry.buildingById(node.get<std::string>());
        } else if (node.is_number_integer()) {
            d = registry.building(registry.typeIdFor(static_cast<model::BuildingType>(node.get<int>())));
        }
        if (!d) {
            std::cerr << "[TypeIdJson] unknown building " << node.dump() << ", skipped\n";
            return {};
        }
        return d->typeId;
    }

    // 종족은 빠져 있어도 된다 — 종족이 생기기 전의 파일이고, 그때는 모두 첫 종족이었다. 모르는
    // 종족도 첫 종족으로 본다. 이미 서 있는 유닛과 건물은 파일에 적힌 대로 남는다.
    inline type::TypeId raceIdFromJson(const nlohmann::json& node) {
        const auto& registry = DataRegistry::global();
        if (node.is_string()) {
            if (const auto id = type::TypeId::find(node.get<std::string>()); id && registry.race(*id)) {
                return *id;
            }
            std::cerr << "[TypeIdJson] unknown race " << node.dump() << ", taken for '"
                      << registry.races().front().typeId.str() << "'\n";
        }
        return registry.races().front().typeId;
    }

    inline model::ResourceNode::ResourceType resourceTypeFromJson(const nlohmann::json& node) {
        return typeFromJson(node, model::ResourceNode::ResourceType::Gold, [](const type::TypeId t) {
            return DataRegistry::global().resourceEnumFor(t);
        });
    }
}
