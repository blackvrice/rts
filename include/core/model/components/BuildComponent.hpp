#pragma once
//
// 건설 능력의 런타임 상태. Unit 에서 떼어낸 두 번째 컴포넌트
// (docs/12-ROADMAP.md Phase 1.5).
//
// GatherComponent 와 같은 규칙입니다.
//   - 이 묶음을 들고 있다 = 건물을 지을 수 있다
//   - 수명은 Unit::applyStaticData 가 쥔다 (units.json 의 canBuild)
//   - 기본값을 바꾸지 마십시오. GameWorld::worldHash() 는 건설 능력이 없는
//     유닛에 대해서도 buildTargetId 를 먹습니다. 없을 때 돌려주는 값이
//     InvalidEntityId 가 아니면 아무도 건설하지 않은 상태에서 해시가 바뀝니다.
//

#include "core/ecs/EntityId.hpp"

namespace rts::core::model {
    struct BuildComponent {
        // 이 유닛이 짓고 있는(또는 지으러 가는) 건설 현장. 핸들이므로 대상이
        // 죽거나 슬롯이 재사용되면 resolve 가 실패한다.
        ecs::EntityId targetSiteId { ecs::InvalidEntityId };
    };
}
