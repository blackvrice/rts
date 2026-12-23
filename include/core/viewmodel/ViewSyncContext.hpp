#pragma once
//
// ViewModel 이 한 프레임을 갱신할 때 필요한 표현 계층 정보.
//
// 시뮬레이션은 30Hz 고정 틱이고 화면은 60~144Hz 입니다. 틱 상태를 그대로 그리면
// 초당 30번만 위치가 갱신되어 미세한 끊김으로 보입니다. 렌더가 이전 틱과 현재 틱
// 사이를 보간해야 합니다 (docs/02-ARCHITECTURE.md 7.1).
//
// ★ 철칙: 여기 담긴 값은 **시뮬레이션으로 되돌아가지 않습니다.**
//   보간된 위치를 게임 규칙이 읽는 순간 프레임레이트가 게임 결과를 바꿉니다.
//   그래서 이 구조체는 core/viewmodel 에만 있고, core/rules 나 model 의 tick 경로는
//   이것을 포함하지 않습니다. 벽시계 측정도 표현 계층(GameUIManager)에서만 합니다.
//

#include "core/sim/SimClock.hpp"

namespace rts::core::viewmodel {
    struct ViewSyncContext {
        // 지금 화면에 반영되고 있는 시뮬레이션 틱. 이 값이 바뀌었을 때만
        // ViewModel 이 위치 스냅샷을 밀어 넣는다 (prev <- curr).
        sim::TickCount tick { 0 };

        // 그 틱이 끝난 뒤 흐른 시간의 비율. 0 이면 이전 틱 위치, 1 이면 현재 틱 위치.
        // 렌더는 한 틱 뒤를 따라간다 — 보간의 정상 동작이다.
        float tickAlpha { 1.0f };
    };
}
