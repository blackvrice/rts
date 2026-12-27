#include "core/viewmodel/ProjectileViewModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "core/model/Flight.hpp"
#include "core/model/Projectile.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"

namespace rts::core::viewmodel {
    namespace {
        float altitudeOf(const data::MovementDomain layer) {
            return layer == data::MovementDomain::Air ? model::kFlyingAltitude : 0.0f;
        }
    }

    ProjectileViewModel::ProjectileViewModel(std::shared_ptr<model::Projectile> proj)
        : m_proj(std::move(proj)) {}

    bool ProjectileViewModel::expired() const {
        return !m_proj || m_proj->expired();
    }

    const void* ProjectileViewModel::modelPtr() const {
        return m_proj.get();
    }

    void ProjectileViewModel::update(const ViewSyncContext& ctx) {
        if (!m_proj || m_proj->expired()) return;
        m_interp.sample(ctx, m_proj->position(), m_proj->speed());
    }

    float ProjectileViewModel::heightAt(const model::Vector2D& pos) const {
        const float left = pos.distanceTo(m_proj->lastKnownTargetPosition());
        const float way = left + pos.distanceTo(m_proj->origin());
        const float done = way > 0.0f ? 1.0f - left / way : 1.0f;
        const float from = altitudeOf(m_proj->launchLayer());
        return kFlightHeight + from + (altitudeOf(m_proj->targetLayer()) - from) * done;
    }

    void ProjectileViewModel::buildRenderCommands(render::RenderQueue& out) const {
        if (!m_proj || m_proj->expired()) return;

        // 보간된 좌표로 그린다 (docs/02-ARCHITECTURE.md 7.1).
        auto pos = m_interp.render();
        pos.y -= heightAt(pos);
        float angle = m_proj->angleDeg();
        if (m_proj->launchLayer() != m_proj->targetLayer()) {
            const auto from = model::liftedTo(m_proj->launchLayer(), m_proj->origin());
            const auto to = model::liftedTo(m_proj->targetLayer(), m_proj->lastKnownTargetPosition());
            angle = std::atan2(to.y - from.y, to.x - from.x) * (180.0f / std::numbers::pi_v<float>);
        }
        const bool aboveFlyers = m_proj->launchLayer() == data::MovementDomain::Air ||
                                 m_proj->targetLayer() == data::MovementDomain::Air;
        const int zOrder = aboveFlyers ? 22 : 11;
        if (!m_proj->texturePath().empty()) {
            constexpr float kProjectileSpriteSize = 42.0f;
            out.emplace(
                core::render::RenderLayer::World,
                zOrder,
                core::render::DrawSprite{
                    .x = pos.x - kProjectileSpriteSize * 0.5f,
                    .y = pos.y - kProjectileSpriteSize * 0.5f,
                    .w = kProjectileSpriteSize,
                    .h = kProjectileSpriteSize,
                    .texturePath = m_proj->texturePath(),
                    .frameCount = 1,
                    .framesPerSecond = 0.0f,
                    .trimTransparent = true,
                    .centered = true,
                    .rotation = angle
                });
            return;
        }

        // Fallback for ranged units that do not have authored projectile art yet.
        out.emplace(
            core::render::RenderLayer::World,
            zOrder,
            core::render::DrawCircle{
                .cx = pos.x,
                .cy = pos.y,
                .radius = 5.0f,
                .border_color = 0xFF1A1A1Au,
                .color = 0xFFFFE066u  // warm bolt
            });
    }
}
