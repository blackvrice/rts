#pragma once
//
// Unit 에서 떼어낸 첫 번째 컴포넌트 (docs/12-ROADMAP.md Phase 1.5).
//
// 목표는 "이 묶음을 들고 있다 = 채집할 수 있다" 입니다. 이번 단계(1.5a)는 타입을
// 옮기기만 하고 Unit 은 여전히 값으로 들고 있습니다. 다음 단계(1.5b)에서
// std::optional 로 바꾸며, 그때 바뀌는 것은 Unit::gatherState() 두 줄뿐입니다.
//
// 중요: 기본값을 바꾸지 마십시오. worldHash 는 채집 능력이 없는 유닛에 대해서도
// 이 필드들을 먹입니다 (GameWorld::worldHash 의 maxCarryAmount 등). 기본값이
// 달라지면 전사 한 명도 채집하지 않은 상태에서 해시가 바뀝니다.
//

#include "core/ecs/EntityId.hpp"
#include "core/model/ResourceNode.hpp"

namespace rts::core::model {
    // 채집 작업의 진행 단계. NeedNew* 는 "스스로 해결할 수 없으니 상위 계층이
    // 새 대상을 지정해 달라"는 요청 상태입니다 (GameLogicManager 의 재지정 패스).
    enum class GatherPhase {
        None,
        MoveToResource,
        Gathering,
        MoveToDropOff,
        DropResource,
        NeedNewResource,
        NeedNewDropOff,
        WaitForSlot  // goes to the resource like MoveToResource, but others have its slots
    };

    // 자원 채집에 필요한 런타임 상태 전부.
    struct GatherComponent {
        ecs::EntityId targetResourceId { ecs::InvalidEntityId };
        ecs::EntityId targetDropOffId { ecs::InvalidEntityId };
        ResourceNode::ResourceType carryingType {};
        int carryingAmount { 0 };
        int maxCarryAmount { 10 };
        float gatherProgressSeconds { 0.0f };
        GatherPhase phase { GatherPhase::None };
        bool deliveryReady { false };
        // At work at this resource, trips not counted. Only for those it makes a difference to
        // (GatheringData::keepsTime).
        int workedTicks { 0 };
    };
}
