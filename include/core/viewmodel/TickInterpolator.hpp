#pragma once
//
// 틱 경계 스냅샷 한 쌍과 그 사이의 보간. 움직이는 것을 그리는 ViewModel 이
// 공유합니다 (docs/02-ARCHITECTURE.md 7.1).
//
// 규칙을 한 곳에 모아 둔 이유: 유닛과 투사체가 각자 구현하면 순간이동 임계값이나
// 스냅샷 시점 같은 미묘한 규칙이 조용히 어긋납니다. 어긋나도 화면은 그럴싸하게
// 나오므로 발견이 늦습니다.
//
// ★ 여기서 나온 좌표는 시뮬레이션으로 되돌아가지 않습니다. 게임 규칙이 보간
//   좌표를 읽는 순간 프레임레이트가 게임 결과를 바꿉니다.
//

#include <algorithm>

#include "core/model/Vector2D.hpp"
#include "core/sim/SimClock.hpp"
#include "core/viewmodel/ViewSyncContext.hpp"

namespace rts::core::viewmodel {
    class TickInterpolator {
    public:
        // 매 프레임 호출한다. 스냅샷은 ctx.tick 이 바뀔 때만 밀어 넣는다 —
        // 프레임마다 밀면 prev/curr 가 같은 틱의 값이 되어 보간할 간격이 사라진다.
        //
        // unitsPerSecond: 이 대상의 최대 이동 속도. 한 틱에 갈 수 있는 거리를
        //   넘게 움직였다면 이동이 아니라 순간이동(스폰·세이브 복원·리플레이
        //   되감기·객체 풀 재사용)이므로 보간하지 않고 스냅한다. 보간하면 화면을
        //   가로질러 미끄러진다.
        void sample(const ViewSyncContext& ctx,
                    const model::Vector2D& modelPos,
                    const float unitsPerSecond) {
            if (!m_seeded) {
                m_prev = m_curr = m_render = modelPos;
                m_lastTick = ctx.tick;
                m_seeded = true;
                return;
            }

            if (ctx.tick != m_lastTick) {
                m_prev = m_curr;
                m_curr = modelPos;
                m_lastTick = ctx.tick;
            } else {
                // 같은 틱 안에서 다시 호출된 경우. 간격은 그대로 두고 끝점만 최신화한다.
                m_curr = modelPos;
            }

            const float maxStep = unitsPerSecond * sim::kFixedDeltaSeconds * 4.0f + 8.0f;
            if (deltaLengthSq() > maxStep * maxStep) {
                m_prev = m_curr;
            }

            const float alpha = std::clamp(ctx.tickAlpha, 0.0f, 1.0f);
            m_render = {
                m_prev.x + (m_curr.x - m_prev.x) * alpha,
                m_prev.y + (m_curr.y - m_prev.y) * alpha
            };
        }

        // 보간된 렌더 좌표. 모델의 틱 위치가 아니다.
        const model::Vector2D& render() const noexcept { return m_render; }

        // 지난 틱에서 이번 틱까지의 이동. 방향 판정에 쓴다 — 보간 좌표로 판정하면
        // 낮은 프레임레이트에서 방향이 흔들린다.
        float deltaX() const noexcept { return m_curr.x - m_prev.x; }
        float deltaY() const noexcept { return m_curr.y - m_prev.y; }

        void reseedTo(const model::Vector2D& p) noexcept {
            m_prev = m_curr = m_render = p;
        }

    private:
        float deltaLengthSq() const noexcept {
            const float dx = deltaX();
            const float dy = deltaY();
            return dx * dx + dy * dy;
        }

        model::Vector2D m_prev {};    // 지난 틱의 위치
        model::Vector2D m_curr {};    // 이번 틱의 위치
        model::Vector2D m_render {};  // lerp(prev, curr, alpha)
        sim::TickCount m_lastTick { 0 };
        bool m_seeded { false };      // 첫 프레임에는 보간할 과거가 없다
    };
}
