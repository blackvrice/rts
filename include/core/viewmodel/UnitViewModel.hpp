#pragma once

#include <memory>
#include <core/model/IViewModel.hpp>
#include <core/model/Vector2D.hpp>

#include "core/model/IGameElement.hpp"
#include "core/viewmodel/HitFlash.hpp"
#include "core/viewmodel/TickInterpolator.hpp"

namespace rts::core::model {
    class Unit;
}

namespace rts::core::viewmodel {

    class UnitViewModel : public IViewModel {
    public:
        explicit UnitViewModel(std::shared_ptr<model::Unit> unit);

        // ===== IViewModel 구현 =====
        bool visible() const override;
        void setVisible(bool v) override;
        const char* name() const override;
        bool expired() const override;

        // ===== 업데이트 =====
        void update(const ViewSyncContext& ctx) override;

        // ===== View 전용 데이터 =====
        // 보간된 렌더 좌표. 모델의 실제 위치가 아니다 — 게임 규칙은 이 값을 보지 않는다.
        const model::Vector2D& position() const { return m_interp.render(); }
        float hpRatio() const { return m_hpRatio; }

        const void* modelPtr() const override;

        void buildRenderCommands(render::RenderQueue &out) const override;

    private:
        std::weak_ptr<model::Unit> m_unit;

        TickInterpolator m_interp {};  // 틱 간 보간 (02-ARCHITECTURE 7.1)

        HitFlash m_flash {};
        float m_hpRatio = 1.f;
        model::ActionType m_action = model::ActionType::Idle;
        bool m_facingLeft = false;  // sprite mirrored to face left when moving left

        bool m_visible = true;
    };

}
