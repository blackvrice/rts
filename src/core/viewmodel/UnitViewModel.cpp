#include "core/viewmodel/UnitViewModel.hpp"
#include "core/model/Unit.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/sim/SimClock.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

#include "core/model/Flight.hpp"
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

    // Flyers next to each other hover and beat their wings out of step.
    float turnsAhead(const rts::core::model::Unit& unit) {
        return static_cast<float>(unit.entityId().index) * 0.37f;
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
    bool facesLeft(const model::Unit& unit, const float stepX, const bool before) {
        // Straight above or below, the unit keeps the side it already faces.
        if (const auto* target = unit.swing() ? unit.attackTarget() : nullptr) {
            const float side = target->getPosition().x - unit.getPosition().x;
            if (std::abs(side) > 1.0f) return side < 0.0f;
        }
        return std::abs(stepX) > 0.05f ? stepX < 0.0f : before;
    }

    const data::SpriteClip* fallenSprite(const type::TypeId unit, const int teamId) {
        const auto& registry = core::data::DataRegistry::global();
        return registry.sprite("unit." + registry.unitSpriteSet(std::string { unit.str() }) +
                               (model::usesBlueSprites(teamId) ? ".blue.death" : ".red.death"));
    }

    float secondsToGround(const data::SpriteClip& fall) {
        return fall.hitFrame > 0 && fall.fps > 0.0f ? static_cast<float>(fall.hitFrame) / fall.fps : 0.0f;
    }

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
        m_facingLeft = facesLeft(*unit, m_interp.deltaX(), m_facingLeft);

        m_action = unit->getAnimationAction();
        m_hpRatio = unit->getHp() / unit->getMaxHp();
        m_flash.update(ctx, unit->getHp(), unit->getMaxHp());
        // Kept small, or the sine would lose its precision in a long match.
        m_seconds = static_cast<float>(ctx.tick % (60 * sim::kLogicTickHz)) * sim::kFixedDeltaSeconds +
                    std::clamp(ctx.tickAlpha, 0.0f, 1.0f) * sim::kFixedDeltaSeconds;
        followSwing(*unit, ctx);
    }

    model::Vector2D UnitViewModel::pictureFoot(const model::Unit& unit) const {
        const model::Vector2D pos = m_interp.render();
        if (!unit.isFlying()) {
            return pos;
        }
        // Whole swings in the minute after which m_seconds starts over.
        constexpr float kSwing = 4.0f, kSwingsPerSecond = 0.75f;
        const float turns = m_seconds * kSwingsPerSecond + turnsAhead(unit);
        const auto lifted = model::liftedTo(unit.movementDomain(), pos);
        return { lifted.x, lifted.y + kSwing * std::sin(turns * 2.0f * std::numbers::pi_v<float>) };
    }

    void UnitViewModel::followSwing(const model::Unit& unit, const ViewSyncContext& ctx) {
        const bool stands = m_action == model::ActionType::Idle || m_action == model::ActionType::Hold;
        const bool chases = unit.getAction() == model::ActionType::Attack && m_action == model::ActionType::Move;
        if (const auto swing = unit.swing()) {
            m_swing = swing;
            m_swingKey = unit.spriteActionKey();
            m_swingTick = ctx.tick;
        } else if (!m_swing || !m_swing->landed || !(stands || chases)) {
            m_swing.reset();
            return;
        }

        // Losing its target ends the attack at once, and a killing blow would vanish the moment
        // it lands. So a unit that then stands still plays the rest of it by the view's own time.
        // One that runs after its target shows only the blow itself, or its feet would slide.
        constexpr float kShownOnTheRun = 0.2f;
        const float shown = chases ? std::min(kShownOnTheRun, m_swing->length) : m_swing->length;
        const float ticks = static_cast<float>(ctx.tick - m_swingTick) + std::clamp(ctx.tickAlpha, 0.0f, 1.0f);
        m_swingSeconds = m_swing->elapsed + ticks * sim::kFixedDeltaSeconds;
        if (ctx.tick != m_swingTick && m_swingSeconds >= shown) {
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
        // Flyers pass above everything that stands on the ground, building bars included.
        const model::Vector2D foot = pictureFoot(*unit);
        const int zPicture = unit->isFlying() ? 21 : 10;
        if (unit->state().selected) {
            out.emplace(
                core::render::RenderLayer::World,
                zPicture - 1,
                render::DrawCircle{
                    .cx = foot.x,
                    .cy = foot.y,
                    .radius = 34.0f,
                    .border_color = 0xFF45F6B2,
                    .color = 0x3045F6B2
                });
        }

        if (!unit->lights().empty()) {
            // A fairy's light: whoever carries it is hit from farther away.
            out.emplace(
                core::render::RenderLayer::World,
                zPicture - 1,
                render::DrawCircle{
                    .cx = foot.x,
                    .cy = foot.y,
                    .radius = 27.0f,
                    .border_color = 0xFFFFE680,
                    .color = 0x40FFE680
                });
        }

        if (unit->isBurning()) {
            out.emplace(
                core::render::RenderLayer::World,
                zPicture - 1,
                render::DrawCircle{
                    .cx = foot.x,
                    .cy = foot.y,
                    .radius = 25.0f,
                    .border_color = 0xFFFF6A1Eu,
                    .color = 0x50FF6A1Eu
                });
        }

        if (unit->aura().any()) {
            const bool shelters = unit->aura().pierceCut > 0.0f;
            // How far it reaches, under every unit so that a crowd does not hide who stands in it.
            out.emplace(
                core::render::RenderLayer::World,
                6,
                render::DrawCircle{
                    .cx = pos.x,
                    .cy = pos.y,
                    .radius = unit->aura().radius,
                    .border_color = shelters ? 0xE0D8B26Au : 0xE0FF7A2Au,
                    .color = shelters ? 0x24D8B26Au : 0x24FF7A2Au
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
                zPicture,
                render::DrawCircle{
                    .cx = foot.x,
                    .cy = foot.y - unit->getCollisionRadius(),
                    .radius = unit->getCollisionRadius(),
                    .border_color = 0xFF1A1A1Au,
                    .color = model::usesBlueSprites(unit->getTeamId()) ? 0xFF4A7FD0u : 0xFFD04A4Au
                });
            return;
        }
        const int frame = m_swing && clip->hitFrame >= 0 && m_swing->length > 0.0f
            ? swingFrame(*clip, m_swing->landed, m_swingSeconds / m_swing->length)
            : -1;

        const float beats = unit->isFlying() && clip->fps > 0.0f ? std::fmod(turnsAhead(*unit), 1.0f) : 0.0f;

        // The shade of a flyer lies on the ground, which tells how high it is and what is below it.
        constexpr float kFlyerShadowW = 52.0f;
        const float shadowW = clip->shadowW > 0.0f ? clip->shadowW : unit->isFlying() ? kFlyerShadowW : 0.0f;
        if (shadowW > 0.0f) {
            // Below every unit and selection ring, so it never darkens a neighbor.
            out.emplace(core::render::RenderLayer::World, 7, render::DrawShadow{ .feet = pos, .width = shadowW });
        }

        // Trimmed unit sprites are bottom-centered so the model position stays at the feet.
        out.emplace(
            core::render::RenderLayer::World,
            zPicture,
            render::DrawSprite{
                .x = foot.x - clip->anchorX,
                .y = foot.y - clip->anchorY,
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
                .clockOffset = beats > 0.0f ? beats * static_cast<float>(clip->frameCount) / clip->fps : 0.0f,
                .trimTransparent = clip->trim,
                .showInHud = unit->state().selected,
                .flipX = m_facingLeft,
                .whiteness = m_flash.strength() * 0.85f,
                // A flyer is above every roof.
                .role = unit->isFlying() ? render::SpriteRole::Other : render::SpriteRole::Unit
            },
            foot.y);  // who stands nearer to the player covers who is behind
    }
}
