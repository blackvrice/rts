#include "core/viewmodel/UnitViewModel.hpp"
#include "core/model/Unit.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/sim/SimClock.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "core/model/PlayerSlot.hpp"

namespace {
    const char* actionKey(const rts::core::model::ActionType action) {
        using A = rts::core::model::ActionType;
        switch (action) {
            case A::Move:   return "move";
            case A::Attack: return "attack";
            case A::Hold:   return "hold";
            default:        return "idle";
        }
    }

    const rts::core::data::SpriteClip* findClipWithFallback(
        const rts::core::data::DataRegistry& registry,
        const std::string& base,
        const std::string& spriteKey,
        const rts::core::model::ActionType fallbackAction) {
        if (const auto* clip = registry.sprite(base + spriteKey)) {
            return clip;
        }

        if (const auto dot = spriteKey.find('.'); dot != std::string::npos) {
            if (const auto* clip = registry.sprite(base + spriteKey.substr(0, dot))) {
                return clip;
            }
        }

        if (spriteKey.starts_with("gather.")) {
            if (const auto* clip = registry.sprite(base + "attack")) {
                return clip;
            }
        }

        if (const auto* clip = registry.sprite(base + actionKey(fallbackAction))) {
            return clip;
        }
        return registry.sprite(base + "idle");
    }

    // The frames up to hitFrame share the wind-up, the others the recovery, so the hit shows
    // when the damage is dealt at any attack speed.
    int swingFrame(const rts::core::data::SpriteClip& clip, const bool landed, const float progress) {
        const auto pick = [progress](const int frames) {
            return std::clamp(static_cast<int>(progress * static_cast<float>(frames)), 0, frames - 1);
        };
        if (landed) {
            return clip.hitFrame + pick(clip.frameCount - clip.hitFrame);
        }
        // A sheet that opens with the hit has its wind-up at the end.
        return clip.hitFrame > 0 ? pick(clip.hitFrame) : clip.frameCount - 1;
    }
}

namespace rts::core::viewmodel {
    UnitViewModel::UnitViewModel(std::shared_ptr<model::Unit> unit)
        : m_unit(unit) {
        if (auto u = m_unit.lock()) {
            // 새 ViewModel 은 보간할 과거가 없다.
            m_interp.reseedTo(u->getPosition());
            m_action = u->getAnimationAction();
            m_hpRatio = u->getHp() / u->getMaxHp();
        }
    }

    void UnitViewModel::update(const ViewSyncContext& ctx) {
        auto unit = m_unit.lock();
        if (!unit)
            return;

        m_interp.sample(ctx, unit->getPosition(), unit->getMoveSpeed());

        // Face the horizontal travel direction (sprites default to facing right);
        // keep the last facing while idle / moving purely vertically.
        // 프레임 간 차이가 아니라 **틱 간 차이**로 판정한다 — 보간 좌표로 판정하면
        // 낮은 프레임레이트에서 방향이 흔들린다.
        const float stepX = m_interp.deltaX();
        if (stepX < -0.05f) {
            m_facingLeft = true;
        } else if (stepX > 0.05f) {
            m_facingLeft = false;
        }

        m_action = unit->getAnimationAction();
        m_hpRatio = unit->getHp() / unit->getMaxHp();
        followSwing(*unit, ctx);
    }

    void UnitViewModel::followSwing(const model::Unit& unit, const ViewSyncContext& ctx) {
        if (const auto swing = unit.swing()) {
            m_swing = swing;
            m_swingKey = unit.spriteActionKey();
            m_swingTick = ctx.tick;
            // Straight above or below, the unit keeps the side it already faces.
            if (const auto* target = unit.attackTarget()) {
                const float side = target->getPosition().x - unit.getPosition().x;
                if (std::abs(side) > 1.0f) m_facingLeft = side < 0.0f;
            }
        } else if (!m_swing || !m_swing->landed ||
                   (m_action != model::ActionType::Idle && m_action != model::ActionType::Hold)) {
            m_swing.reset();
            return;
        }

        // Losing its target ends the attack at once, and a killing blow would vanish the moment
        // it lands. So a unit that then stands still plays the rest of it by the view's own time.
        const float ticks = static_cast<float>(ctx.tick - m_swingTick) + std::clamp(ctx.tickAlpha, 0.0f, 1.0f);
        m_swingSeconds = m_swing->elapsed + ticks * sim::kFixedDeltaSeconds;
        if (ctx.tick != m_swingTick && m_swingSeconds >= m_swing->length) {
            m_swing.reset();
        }
    }

    // ===== IViewModel =====

    bool UnitViewModel::visible() const {
        return m_visible;
    }

    void UnitViewModel::setVisible(bool v) {
        m_visible = v;
    }

    const char *UnitViewModel::name() const {
        return "Unit";
    }

    bool UnitViewModel::expired() const {
        return m_unit.expired();
    }

    const void *UnitViewModel::modelPtr() const {
        if (auto u = m_unit.lock()) {
            return u.get();
        }
        return nullptr;
    }

    void UnitViewModel::buildRenderCommands(render::RenderQueue &out) const {
        auto unit = m_unit.lock();
        if (!unit) return;
        if (unit->getAction() == model::ActionType::Dead) return;

        // 보간된 좌표로 그린다. 모델의 틱 위치가 아니다 (docs/02-ARCHITECTURE.md 7.1).
        const model::Vector2D pos = m_interp.render();
        if (unit->state().selected) {
            out.emplace(
                core::render::RenderLayer::World,
                9,
                render::DrawCircle{
                    .cx = pos.x,
                    .cy = pos.y,
                    .radius = 34.0f,
                    .border_color = 0xFF45F6B2,
                    .color = 0x3045F6B2
                });
        }

        if (unit->aura().any()) {
            // How far it reaches, under every unit so that a crowd does not hide who stands in it.
            out.emplace(
                core::render::RenderLayer::World,
                6,
                render::DrawCircle{
                    .cx = pos.x,
                    .cy = pos.y,
                    .radius = unit->aura().radius,
                    .border_color = 0xE0FF7A2A,
                    .color = 0x24FF7A2A
                });
        }

        // Resolve the sprite clip from data (data/animations.json), falling back
        // to the unit's idle clip when the action-specific one is missing.
        auto& registry = core::data::DataRegistry::global();
        // 스프라이트셋은 유닛의 문자열 id 에서 나온다. enum switch 가 있던 자리다.
        // id -> 셋 매핑은 data/animations.json 의 unitSpriteSets 가 정한다.
        const std::string set = registry.unitSpriteSet(std::string { unit->typeId().str() });
        // Placeholder colors until per-player sprite sets exist (roadmap M2-E6).
        const std::string team = model::usesBlueSprites(unit->getTeamId()) ? "blue" : "red";
        const std::string base = "unit." + set + "." + team + ".";
        const core::data::SpriteClip* clip = m_swing
            ? findClipWithFallback(registry, base, m_swingKey, model::ActionType::Attack)
            : findClipWithFallback(registry, base, unit->spriteActionKey(), m_action);
        if (!clip) {
            // A unit of the data without art yet. Unseen it could not even be found to select it.
            out.emplace(
                core::render::RenderLayer::World,
                10,
                render::DrawCircle{
                    .cx = pos.x,
                    .cy = pos.y - unit->getCollisionRadius(),
                    .radius = unit->getCollisionRadius(),
                    .border_color = 0xFF1A1A1Au,
                    .color = model::usesBlueSprites(unit->getTeamId()) ? 0xFF4A7FD0u : 0xFFD04A4Au
                });
            return;
        }
        const int frame = m_swing && clip->hitFrame >= 0 && m_swing->length > 0.0f
            ? swingFrame(*clip, m_swing->landed, m_swingSeconds / m_swing->length)
            : -1;

        if (clip->shadowW > 0.0f) {
            // Below every unit and selection ring, so it never darkens a neighbor.
            out.emplace(core::render::RenderLayer::World, 7, render::DrawShadow{ .feet = pos, .width = clip->shadowW });
        }

        // Trimmed unit sprites are bottom-centered so the model position stays at the feet.
        out.emplace(
            core::render::RenderLayer::World,
            10,
            render::DrawSprite{
                .x = pos.x - clip->anchorX,
                .y = pos.y - clip->anchorY,
                .w = clip->displayW,
                .h = clip->displayH,
                .texturePath = clip->texture,
                .sourceX = clip->sourceX,
                .sourceY = clip->sourceY,
                .sourceW = clip->sourceW,
                .sourceH = clip->sourceH,
                .frameCount = clip->frameCount,
                .framesPerSecond = clip->fps,
                .frame = frame,
                .trimTransparent = clip->trim,
                .showInHud = unit->state().selected,
                .flipX = m_facingLeft
            });
    }
}
