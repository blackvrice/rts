#include "game/game/HiddenUnits.hpp"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"

namespace rts::core::manager {
    void showHiddenUnits(render::RenderQueue& queue, const model::Rect& view) {
        constexpr int kStanding = 10;      // as UnitViewModel and BuildingViewModel
        constexpr float kPale = 0.5f;
        // The body of a unit: its picture is far wider than that, for the swing of a weapon.
        constexpr float kHalfBody = 22.0f, kTall = 76.0f;
        // Whoever only has the feet behind a roof is seen well enough.
        constexpr float kHiddenShare = 0.3f;

        struct Cover {
            float left, top, right, bottom, depth;
        };
        std::vector<Cover> covers;
        for (const auto& item : queue.commands()) {
            const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
            if (!sprite || sprite->role != render::SpriteRole::Structure || item.zOrder != kStanding ||
                sprite->x > view.right() || sprite->x + sprite->w < view.left() ||
                sprite->y > view.bottom() || sprite->y + sprite->h < view.top()) {
                continue;
            }
            covers.push_back({ sprite->x, sprite->y, sprite->x + sprite->w, sprite->y + sprite->h, item.depth });
        }
        if (covers.empty()) return;

        constexpr float kRing = 34.0f;  // as UnitViewModel
        std::vector<std::pair<render::DrawSprite, float>> hidden;
        std::vector<model::Vector2D> inFront;
        for (const auto& item : queue.commands()) {
            const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
            if (!sprite || sprite->role != render::SpriteRole::Unit) continue;
            const float middle = sprite->x + sprite->w * 0.5f, feet = item.depth;
            const bool behind = std::ranges::any_of(covers, [&](const Cover& cover) {
                if (cover.depth <= feet) return false;
                const float wide = std::min(cover.right, middle + kHalfBody) - std::max(cover.left, middle - kHalfBody);
                const float tall = std::min(cover.bottom, feet) - std::max(cover.top, feet - kTall);
                return wide > 0.0f && tall > 0.0f && wide * tall >= kHiddenShare * 2.0f * kHalfBody * kTall;
            });
            if (behind) {
                hidden.emplace_back(*sprite, feet);
            } else if (sprite->showInHud && std::ranges::any_of(covers, [&](const Cover& cover) {
                return cover.left < middle + kRing && cover.right > middle - kRing && cover.top < feet + kRing &&
                       cover.bottom > feet - kRing;
            })) {
                inFront.emplace_back(middle, feet);
            }
        }
        // Rings lie on the ground, below every picture. One close before a wall would be lost behind it.
        constexpr float kUnderItsUnit = 0.25f;
        for (const auto& at : inFront) {
            queue.emplace(render::RenderLayer::World, kStanding, render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = kRing, .border_color = 0xFF45F6B2u, .color = 0x3045F6B2u }, at.y - kUnderItsUnit);
        }
        for (auto& [sprite, feet] : hidden) {
            if (sprite.showInHud) {
                queue.emplace(render::RenderLayer::World, kStanding + 1, render::DrawCircle {
                    .cx = sprite.x + sprite.w * 0.5f, .cy = feet, .radius = kRing,
                    .border_color = 0xFF45F6B2u, .color = 0u }, feet);
            }
            sprite.opacity = kPale;
            sprite.whiteness = 0.0f;
            sprite.showInHud = false;
            sprite.role = render::SpriteRole::Other;  // once is enough
            queue.emplace(render::RenderLayer::World, kStanding + 1, std::move(sprite), feet);
        }
    }
}
