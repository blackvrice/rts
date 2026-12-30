#include "game/game/WorldEffects.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "core/data/DataRegistry.hpp"
#include "core/model/Flight.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/SimClock.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::manager {
    namespace {
        // The picture of an effect in data/animations.json, or nothing for those that are drawn as circles.
        // Its size is fixed so that every dot stays two pixels wide; a larger reach takes a larger picture.
        const char* effectKey(const core::world::ActiveEffect& effect) {
            using core::world::EffectType;
            constexpr float kBig = 60.0f;
            const bool big = effect.radius >= kBig;
            switch (effect.type) {
                case EffectType::AttackFlash:      return "effect.flash";
                case EffectType::HitSpark:         return big ? "effect.hit.big" : "effect.hit";
                case EffectType::DeathBurst:       return "effect.dust";
                case EffectType::Explosion:        return big ? "effect.blast.big" : "effect.blast";
                case EffectType::ConstructionDust: return big ? "effect.dust.big" : "effect.dust";
                case EffectType::ResourceGather:   return "effect.gather";
                case EffectType::Heal:             return "effect.heal";
                case EffectType::Fusion:           return "effect.magic.cyan";
                case EffectType::Raising:          return "effect.magic.violet";
                case EffectType::Reveal:           return "effect.magic.gold";
                case EffectType::Descent:          return "effect.descend";
                case EffectType::ScorchDecal:
                case EffectType::AbilityRing:
                case EffectType::BloodDecal:
                case EffectType::Ruin:
                case EffectType::Fallen:
                    break;
            }
            return nullptr;
        }

        void emitFallen(core::render::RenderQueue& queue, const core::world::ActiveEffect& effect) {
            const auto* clip = core::viewmodel::fallenSprite(effect.kind, effect.ownerId);
            if (!clip || clip->frameCount <= 0) return;
            const auto& at = effect.position;
            const float toGround = core::viewmodel::secondsToGround(*clip);
            const bool down = effect.age >= toGround;
            // Faster and faster, as things fall.
            const float fallen = down ? 1.0f : effect.age / toGround;
            const float height = effect.falls ? core::model::kFlyingAltitude * (1.0f - fallen * fallen) : 0.0f;
            if (!down && clip->shadowW > 0.0f) {
                queue.emplace(core::render::RenderLayer::World, 7,
                    core::render::DrawShadow { .feet = at, .width = clip->shadowW });
            }
            // At the end it sinks into the ground: the picture goes down row by row, and what is below
            // the ground is cut off. Those who lie there are lower than kLying rows.
            constexpr float kSinks = 1.5f, kDot = 2.0f;
            constexpr int kLying = 44, kBelowFeet = 6;
            const float sunk = std::clamp((effect.age - effect.duration + kSinks) / kSinks, 0.0f, 1.0f);
            const int hidden = static_cast<int>(sunk * static_cast<float>(kLying));
            const int ground = std::min(clip->sourceH, static_cast<int>(clip->anchorY / kDot) + kBelowFeet);
            const int rows = std::max(1, (hidden > 0 ? ground : clip->sourceH) - hidden);
            // Whoever still stands walks over those who lie. Remains stay on top of them: they are to be found.
            constexpr int kFlyer = 21, kStanding = 9, kLies = -6;
            queue.emplace(core::render::RenderLayer::World, down ? kLies : effect.falls ? kFlyer : kStanding,
                core::render::DrawSprite {
                    .x = at.x - clip->anchorX,
                    .y = at.y - clip->anchorY - height + static_cast<float>(hidden) * kDot,
                    .w = clip->displayW, .h = static_cast<float>(rows) * kDot,
                    .texturePath = clip->texture,
                    .sourceX = clip->sourceX, .sourceY = clip->sourceY, .sourceW = clip->sourceW, .sourceH = rows,
                    .frameCount = clip->frameCount, .framesPerSecond = clip->fps,
                    .frame = std::min(static_cast<int>(effect.age * clip->fps), clip->frameCount - 1),
                    .flipX = effect.facesLeft });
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

        if (effect.type == core::world::EffectType::Ruin) {
            const auto* ruin = core::viewmodel::buildingStageSprite("ruin", effect.kind, effect.ownerId);
            if (!ruin) return;
            // At the end it sinks into the ground.
            constexpr float kSinks = 3.0f;
            const float left = std::clamp((duration - effect.age) / kSinks, 0.0f, 1.0f);
            queue.emplace(core::render::RenderLayer::World, -2,
                core::viewmodel::partOfBuilding(*ruin, effect.position, left, true));
            return;
        }

        if (effect.type == core::world::EffectType::Fallen) {
            emitFallen(queue, effect);
            return;
        }

        const char* key = effectKey(effect);
        const auto* clip = key ? core::data::DataRegistry::global().sprite(key) : nullptr;
        if (!clip || clip->frameCount <= 0) return;
        // The strip plays once within the duration, whatever its fps says.
        const float progress = std::clamp(effect.age / duration, 0.0f, 1.0f);
        const int frame = std::min(static_cast<int>(progress * static_cast<float>(clip->frameCount)), clip->frameCount - 1);
        // Blows and shots are at the height of the chest; everything else stands on the ground.
        const bool raised = effect.type == core::world::EffectType::AttackFlash ||
            effect.type == core::world::EffectType::HitSpark;
        const float lift = raised ? core::viewmodel::ProjectileViewModel::kFlightHeight : 0.0f;
        // Dust stays behind the blast that raised it.
        const bool dust = effect.type == core::world::EffectType::ConstructionDust ||
            effect.type == core::world::EffectType::DeathBurst;
        queue.emplace(core::render::RenderLayer::World, dust ? 84 : 85, core::render::DrawSprite {
            .x = effect.position.x - clip->anchorX, .y = effect.position.y - lift - clip->anchorY,
            .w = clip->displayW, .h = clip->displayH,
            .texturePath = clip->texture,
            .sourceX = clip->sourceX + frame * clip->sourceW, .sourceY = clip->sourceY,
            .sourceW = clip->sourceW, .sourceH = clip->sourceH,
            .frameCount = 1, .framesPerSecond = 0.0f, .trimTransparent = false, .rotation = effect.rotation });
    }
}
