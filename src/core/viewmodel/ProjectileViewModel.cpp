#include "core/viewmodel/ProjectileViewModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "core/data/DataRegistry.hpp"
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

    ProjectileViewModel::Heights ProjectileViewModel::heights() const {
        const auto* clip = data::DataRegistry::global().sprite(m_proj->spriteKey());
        const float hand = clip && clip->launchHeight > 0.0f ? clip->launchHeight : kFlightHeight;
        return { altitudeOf(m_proj->launchLayer()) + hand, altitudeOf(m_proj->targetLayer()) + kFlightHeight };
    }

    float ProjectileViewModel::heightAt(const model::Vector2D& pos) const {
        const float left = pos.distanceTo(m_proj->lastKnownTargetPosition());
        const float way = left + pos.distanceTo(m_proj->origin());
        const float done = way > 0.0f ? 1.0f - left / way : 1.0f;
        const auto [start, end] = heights();
        return start + (end - start) * done;
    }

    void ProjectileViewModel::buildRenderCommands(render::RenderQueue& out) const {
        if (!m_proj || m_proj->expired()) return;

        if (m_proj->isBomb()) {
            // Where it goes off, so that those below can get away. The ring closes in until then.
            const auto spot = m_proj->position();
            const float reach = m_proj->splash().outer;
            const float left = std::clamp(m_proj->fuseLeft() / m_proj->splash().fuseSeconds, 0.0f, 1.0f);
            for (const float radius : { reach, reach * left }) {
                out.emplace(core::render::RenderLayer::World, 6,
                            core::render::DrawCircle{ .cx = spot.x, .cy = spot.y, .radius = radius,
                                                      .border_color = 0xE0FF4030u, .color = 0x30FF4030u });
            }
        }

        // 보간된 좌표로 그린다 (docs/02-ARCHITECTURE.md 7.1).
        auto pos = m_interp.render();
        pos.y -= heightAt(pos);
        float angle = m_proj->angleDeg();
        if (const auto [start, end] = heights(); start != end) {
            const auto from = m_proj->origin(), to = m_proj->lastKnownTargetPosition();
            angle = std::atan2(to.y - end - from.y + start, to.x - from.x) * (180.0f / std::numbers::pi_v<float>);
        }
        const bool aboveFlyers = m_proj->launchLayer() == data::MovementDomain::Air ||
                                 m_proj->targetLayer() == data::MovementDomain::Air;
        const int zOrder = aboveFlyers ? 22 : 11;
        if (const auto* clip = data::DataRegistry::global().sprite(m_proj->spriteKey())) {
            // The middle of the picture flies along the path, so its anchor is not used.
            out.emplace(
                core::render::RenderLayer::World,
                zOrder,
                core::render::DrawSprite{
                    .x = pos.x - clip->displayW * 0.5f,
                    .y = pos.y - clip->displayH * 0.5f,
                    .w = clip->displayW,
                    .h = clip->displayH,
                    .texturePath = clip->texture,
                    .sourceX = clip->sourceX,
                    .sourceY = clip->sourceY,
                    .sourceW = clip->sourceW,
                    .sourceH = clip->sourceH,
                    .frameCount = clip->frameCount,
                    .framesPerSecond = clip->fps,
                    .trimTransparent = clip->trim,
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
