#include "core/viewmodel/UnitViewModel.hpp"
#include "core/model/Unit.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/sim/SimClock.hpp"

#include <algorithm>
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
        m_flash.update(ctx, unit->getHp());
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

        // Resolve the sprite clip from data (data/animations.json), falling back
        // to the unit's idle clip when the action-specific one is missing.
        auto& registry = core::data::DataRegistry::global();
        // 스프라이트셋은 유닛의 문자열 id 에서 나온다. enum switch 가 있던 자리다.
        // id -> 셋 매핑은 data/animations.json 의 unitSpriteSets 가 정한다.
        const std::string unitId { unit->typeId().str() };
        const std::string set = registry.unitSpriteSet(unitId.empty() ? "warrior" : unitId);
        // Placeholder colors until per-player sprite sets exist (roadmap M2-E6).
        const std::string team = model::usesBlueSprites(unit->getTeamId()) ? "blue" : "red";
        const std::string base = "unit." + set + "." + team + ".";
        const core::data::SpriteClip* clip = findClipWithFallback(
            registry, base, unit->spriteActionKey(), m_action);
        if (!clip) return;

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
                .trimTransparent = clip->trim,
                .showInHud = unit->state().selected,
                .flipX = m_facingLeft,
                .whiteness = m_flash.strength() * 0.85f
            });
    }
}
