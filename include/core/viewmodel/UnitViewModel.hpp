#pragma once

#include <memory>
#include <optional>
#include <string>
#include <core/model/AttackSwing.hpp>
#include <core/model/IViewModel.hpp>
#include <core/model/Vector2D.hpp>

#include "core/model/IGameElement.hpp"
#include "core/viewmodel/HitFlash.hpp"
#include "core/viewmodel/TickInterpolator.hpp"

namespace rts::core::data {
    struct SpriteClip;
}

namespace rts::core::model {
    class Unit;
}

namespace rts::core::viewmodel {

    // Whether the unit looks to the left after a tick that moved it by stepX: to its target while it
    // strikes, else where it goes, else as before.
    bool facesLeft(const model::Unit& unit, float stepX, bool before);

    // The clip of a unit that falls and lies there, in the colour of its owner. Null when there is none.
    const data::SpriteClip* fallenSprite(type::TypeId unit, int teamId);
    // How long after its death it reaches the ground: its hitFrame.
    float secondsToGround(const data::SpriteClip& fall);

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
        // Keeps the blow on screen in step with the unit's, and the unit turned to its target.
        void followSwing(const model::Unit& unit, const ViewSyncContext& ctx);

        // Where the picture stands: above the position for a flyer, which bobs up and down.
        model::Vector2D pictureFoot(const model::Unit& unit) const;

        std::weak_ptr<model::Unit> m_unit;

        TickInterpolator m_interp {};  // 틱 간 보간 (02-ARCHITECTURE 7.1)

        HitFlash m_flash {};
        float m_hpRatio = 1.f;
        model::ActionType m_action = model::ActionType::Idle;
        bool m_facingLeft = false;  // sprite mirrored to face left

        std::optional<model::AttackSwing> m_swing;  // empty while no blow is shown
        std::string m_swingKey;                     // the unit's sprite key during that blow
        sim::TickCount m_swingTick { 0 };           // tick m_swing was read at
        float m_swingSeconds { 0.0f };              // elapsed, carried on to this frame

        float m_seconds { 0.0f };                   // of match time, for the bobbing

        bool m_visible = true;
    };

}
