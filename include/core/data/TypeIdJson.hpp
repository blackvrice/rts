#pragma once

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

    // 문자열 id 또는 숫자 인덱스를 enum 으로. resolve 는 TypeId -> enum 변환기다.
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

    inline ::rts::UnitType unitTypeFromJson(const nlohmann::json& node) {
        return typeFromJson(node, ::rts::UnitType::Warrior, [](const type::TypeId t) {
            return DataRegistry::global().unitEnumFor(t);
        });
    }

    inline model::BuildingType buildingTypeFromJson(const nlohmann::json& node) {
        return typeFromJson(node, model::BuildingType::Barracks, [](const type::TypeId t) {
            return DataRegistry::global().buildingEnumFor(t);
        });
    }

    inline model::ResourceNode::ResourceType resourceTypeFromJson(const nlohmann::json& node) {
        return typeFromJson(node, model::ResourceNode::ResourceType::Gold, [](const type::TypeId t) {
            return DataRegistry::global().resourceEnumFor(t);
        });
    }
}
