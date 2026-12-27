#pragma once
#include <memory>
#include "core/model/IViewModel.hpp"
#include "core/model/Projectile.hpp"
#include "core/viewmodel/TickInterpolator.hpp"

namespace rts::core::viewmodel {

    class ProjectileViewModel : public IViewModel {
    public:
        // Shots fly between the feet of two units in the rules. On screen they leave the bow
        // and strike the chest, this far above; the flashes at both ends are drawn as high.
        static constexpr float kFlightHeight = 44.0f;

        explicit ProjectileViewModel(std::shared_ptr<model::Projectile> proj);

        // 투사체는 GameWorld 가 매 틱 전진시킨다. 유닛보다 훨씬 빠르므로 (틱당
        // 10 월드 단위 이상) 보간이 없으면 끊김이 더 잘 보인다.
        void update(const ViewSyncContext& ctx) override;
        bool visible() const override { return m_visible; }
        void setVisible(bool v) override { m_visible = v; }
        const char* name() const override { return "Projectile"; }
        bool expired() const override;
        const void* modelPtr() const override;
        void buildRenderCommands(render::RenderQueue& out) const override;

    private:
        // How high above the ground it leaves the shooter and strikes. In between it climbs or
        // drops all along.
        struct Heights { float start, end; };
        Heights heights() const;
        float heightAt(const model::Vector2D& pos) const;

        std::shared_ptr<model::Projectile> m_proj;
        // 투사체는 객체 풀에서 재사용된다 (Projectile::reset). 재사용되면 위치가
        // 한 틱에 화면 반대편으로 뛰므로, TickInterpolator 의 순간이동 스냅이
        // 여기서도 필요하다.
        TickInterpolator m_interp {};
        bool m_visible { true };
    };

}
