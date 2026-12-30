#pragma once

#include <string>

#include "core/data/ClickBox.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::data {
    using ResourceType = ::rts::core::model::ResourceNode::ResourceType;

    // Static (design-time) definition for a harvestable resource node. Field
    // names mirror the ResourceNode constructor so values flow straight through.
    struct ResourceStaticData {
        ResourceType resourceType { ResourceType::Gold };
        std::string displayName { "Resource" };
        int initialAmount { 1000 };
        int gatherAmountPerTrip { 10 };
        float gatherDurationSeconds { 1.5f };
        int maxGatherers { 3 };
        // What a trip still brings once the node is empty. 0: the node is gone then.
        int gatherAmountWhenDepleted { 0 };
        // Workers need a building of their team on it (BuildingStaticData::extracts).
        bool needsExtractor { false };
        // Footprint in grid tiles; pathfinding blocks this whole region so units
        // route around the node instead of through it.
        int footprintWidth { 1 };
        int footprintHeight { 1 };
        ClickBox clickBox { .halfWidth = 32.0f, .above = 48.0f, .below = 30.0f };

        // 이 데이터의 문자열 id 핸들. DataRegistry 가 시드·로드 시에 채운다.
        // 모델이 enum 대신 이것을 들게 되는 것이 Phase 1.6c 다.
        ::rts::core::type::TypeId typeId {};
    };

    inline ResourceStaticData goldResourceStaticData() {
        return ResourceStaticData {
            .resourceType = ResourceType::Gold,
            .displayName = "Gold Mine",
            .initialAmount = 5000,
            .gatherAmountPerTrip = 10,
            .gatherDurationSeconds = 1.5f,
            .maxGatherers = 3,
            .footprintWidth = 2,
            .footprintHeight = 2
        };
    }

    inline ResourceStaticData manaResourceStaticData() {
        return ResourceStaticData {
            .resourceType = ResourceType::Mana,
            .displayName = "Mana Vein",
            .initialAmount = 2500,
            .gatherAmountPerTrip = 8,
            .gatherDurationSeconds = 1.5f,
            .maxGatherers = 3,
            .gatherAmountWhenDepleted = 2,
            .needsExtractor = true,
            .footprintWidth = 2,
            .footprintHeight = 2
        };
    }

    // Built-in fallback table used to seed the DataRegistry and as a safety net
    // when no JSON override exists for a type.
    inline ResourceStaticData defaultResourceStaticDataFor(const ResourceType type) {
        switch (type) {
            case ResourceType::Gold:
                return goldResourceStaticData();
            case ResourceType::Mana:
                return manaResourceStaticData();
        }
        return goldResourceStaticData();
    }

    // Registry-backed lookup (data/resources.json overrides the defaults).
    // Defined in DataRegistry.cpp.
    ResourceStaticData resourceStaticDataFor(ResourceType type);
}

namespace rts::data {
    using ::rts::core::data::ResourceStaticData;
}
