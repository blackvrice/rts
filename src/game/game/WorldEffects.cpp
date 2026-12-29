#include "game/game/WorldEffects.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/SimClock.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::manager {
    namespace {
        // Particle FX textures are horizontal strips of square frames; frame size
        // equals the sheet height and the count is width/height.
        struct EffectSprite {
            const char* path { "" };
            int frameSize { 0 };
            int frameCount { 0 };
        };

        EffectSprite effectSprite(const core::world::EffectType type) {
            using core::world::EffectType;
            switch (type) {
                case EffectType::AttackFlash:      return { "Particle FX/Fire_01.png", 64, 8 };
                case EffectType::HitSpark:         return { "Particle FX/Explosion_01.png", 192, 8 };
                case EffectType::DeathBurst:       return { "Particle FX/Dust_02.png", 64, 10 };
                case EffectType::Explosion:        return { "Particle FX/Explosion_02.png", 192, 10 };
                case EffectType::ConstructionDust: return { "Particle FX/Dust_01.png", 64, 8 };
                case EffectType::ResourceGather:   return { "Particle FX/Dust_02.png", 64, 10 };
                case EffectType::Heal:             return { "Units/Blue Units/Monk/Heal_Effect.png", 192, 11 };
                case EffectType::ScorchDecal:
                case EffectType::AbilityRing:
                case EffectType::BloodDecal:
                    return {};
            }
            return {};
        }
    }

    void emitRemains(core::render::RenderQueue& queue, const core::world::Remains& one) {
        constexpr int kBelowUnits = -4;
        const auto [x, y] = one.position;
        if (const auto* clip = core::data::DataRegistry::global().sprite("world.remains")) {
            queue.emplace(core::render::RenderLayer::World, kBelowUnits, core::render::DrawSprite {
                .x = x - clip->anchorX, .y = y - clip->anchorY, .w = clip->displayW, .h = clip->displayH,
                .texturePath = clip->texture,
                .sourceX = clip->sourceX, .sourceY = clip->sourceY, .sourceW = clip->sourceW, .sourceH = clip->sourceH,
                .frameCount = clip->frameCount, .framesPerSecond = clip->fps, .trimTransparent = clip->trim });
            return;
        }
        const float left = static_cast<float>(one.ticksLeft) / static_cast<float>(3 * core::sim::kLogicTickHz);
        const auto alpha = static_cast<std::uint32_t>(std::clamp(left, 0.0f, 1.0f) * 230.0f) << 24;
        const auto spot = [&](const float dx, const float dy, const float radius, const std::uint32_t rgb) {
            queue.emplace(core::render::RenderLayer::World, kBelowUnits, core::render::DrawCircle {
                .cx = x + dx, .cy = y + dy, .radius = radius, .border_color = 0u, .color = alpha | rgb });
        };
        spot(0.0f, 2.0f, 17.0f, 0x2A1A22u);
        for (const auto& [dx, dy] : { std::pair { -12.0f, 6.0f }, { -6.0f, 9.0f }, { 1.0f, 11.0f }, { 8.0f, 9.0f }, { 12.0f, 4.0f } }) {
            spot(dx, dy, 3.0f, 0xD9D2BCu);
        }
        spot(0.0f, -3.0f, 8.0f, 0xEDE7D3u);
        spot(-3.0f, -3.0f, 2.0f, 0x2A1A22u);
        spot(3.0f, -3.0f, 2.0f, 0x2A1A22u);
    }

    void emitRuntimeEffect(core::render::RenderQueue& queue,
                           const core::world::ActiveEffect& effect) {
        if (effect.age < 0.0f) return;
        const float duration = effect.duration > 0.0f ? effect.duration : 0.1f;
        const float fade = std::clamp(1.0f - effect.age / duration, 0.0f, 1.0f);
        const auto alpha = static_cast<std::uint32_t>(fade * 255.0f);
        if (effect.type == core::world::EffectType::ScorchDecal ||
            effect.type == core::world::EffectType::BloodDecal) {
            // A circle has its alpha in front.
            const std::uint32_t color = (effect.color >> 8) | (std::min(alpha, effect.color & 0xFFu) << 24);
            queue.emplace(
                core::render::RenderLayer::World,
                -5,
                core::render::DrawCircle {
                    .cx = effect.position.x,
                    .cy = effect.position.y,
                    .radius = effect.radius,
                    .border_color = 0x00000000u,
                    .color = color
                });
            return;
        }

        if (effect.type == core::world::EffectType::AbilityRing) {
            // It runs out from the middle and stays at its edge while it pales.
            const float reach = std::min(1.0f, 2.5f * effect.age / duration);
            const std::uint32_t rgb = effect.color >> 8;
            queue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = effect.position.x, .cy = effect.position.y, .radius = std::max(6.0f, effect.radius * reach),
                .border_color = rgb | (alpha << 24), .color = rgb | ((alpha / 3) << 24) });
            return;
        }

        const EffectSprite es = effectSprite(effect.type);
        if (!es.path || es.path[0] == '\0' || es.frameSize <= 0) {
            return;
        }
        // Pick a single frame from the strip based on how far the effect has
        // played, so one frame fills the box instead of the whole sheet.
        const float progress = std::clamp(effect.age / duration, 0.0f, 1.0f);
        const int frameIndex = es.frameCount > 0
            ? std::min(static_cast<int>(progress * es.frameCount), es.frameCount - 1)
            : 0;
        const float size = effect.radius * (1.0f + (effect.age / duration) * 0.35f);
        // Blows and shots are at the height of the chest; dust and blasts stay on the ground.
        const bool raised = effect.type == core::world::EffectType::AttackFlash ||
            effect.type == core::world::EffectType::HitSpark ||
            effect.type == core::world::EffectType::Heal;
        const float centerY = effect.position.y -
            (raised ? core::viewmodel::ProjectileViewModel::kFlightHeight : 0.0f);
        queue.emplace(
            core::render::RenderLayer::World,
            85,
            core::render::DrawSprite {
                .x = effect.position.x - size,
                .y = centerY - size,
                .w = size * 2.0f,
                .h = size * 2.0f,
                .texturePath = es.path,
                .sourceX = frameIndex * es.frameSize,
                .sourceY = 0,
                .sourceW = es.frameSize,
                .sourceH = es.frameSize,
                .frameCount = 1,
                .framesPerSecond = 0.0f,
                .trimTransparent = false,
                .rotation = effect.rotation
            });
    }
}
