#include "game/game/PropPictures.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/world/GameWorld.hpp"

namespace rts::core::manager {
    namespace {
        constexpr int kLying = -50;     // over the ground, below bodies and marks
        constexpr int kBehind = 3;      // below buildings and gold
        constexpr int kAmongUnits = 10; // as UnitViewModel, where the depth decides
        constexpr float kSeenThrough = 0.45f;

        // Something with its foot at `foot` that reaches `half` to both sides and `tall` up.
        struct Standing {
            model::Vector2D foot;
            float half;
            float tall;
        };
    }

    void emitProps(render::RenderQueue& queue, const world::GameWorld& world, const model::Rect& view,
                   const std::unordered_set<const void*>& unseen) {
        const auto& props = world.scenery().props;
        if (props.empty()) return;

        const auto& registry = data::DataRegistry::global();
        const float tile = world.gridTransform().tileSize;
        std::vector<Standing> units, structures;
        for (const auto& element : world.getElements()) {
            const auto* one = dynamic_cast<const model::IGameElement*>(element.get());
            if (!one || one->getAction() == model::ActionType::Dead) continue;
            const auto at = one->getPosition();
            if (const auto* unit = dynamic_cast<const model::Unit*>(one)) {
                if (!unit->isFlying() && !unseen.contains(element.get())) units.push_back({ at, 0.0f, 0.0f });
            } else if (const auto* building = dynamic_cast<const model::Building*>(one)) {
                const auto& data = registry.buildingOrDefault(building->typeId());
                const float wide = static_cast<float>(data.footprintWidth) * tile, deep = static_cast<float>(data.footprintHeight) * tile;
                const auto* picture = registry.sprite(viewmodel::buildingSpriteKey(*building));
                structures.push_back({ { at.x, at.y + deep * 0.5f }, picture ? picture->displayW * 0.5f : wide * 0.5f,
                                       picture ? picture->anchorY + deep * 0.5f : deep + wide });
            } else {
                const auto* pile = registry.sprite("resource.gold.6");  // crystals are no larger
                structures.push_back({ at, pile ? pile->displayW * 0.5f : tile, pile ? pile->anchorY : tile * 3.0f });
            }
        }

        for (const auto& prop : props) {
            const auto* data = registry.propById(prop.id);
            if (!data) continue;
            const float x = std::round(prop.position.x - data->w * 0.5f), y = std::round(prop.position.y - data->h);
            if (x > view.right() || x + data->w < view.left() || y > view.bottom() || prop.position.y < view.top()) continue;

            render::DrawSprite picture { .x = x, .y = y, .w = data->w, .h = data->h, .texturePath = data->texture,
                                         .flipX = prop.flipped };
            if (!data->isSolid()) {
                queue.emplace(render::RenderLayer::World, kLying, std::move(picture), prop.position.y);
                continue;
            }
            queue.emplace(render::RenderLayer::World, kLying + 1, render::DrawShadow {
                .feet = { prop.position.x, prop.position.y - 3.0f }, .width = data->w * 0.8f });
            // `below` tells whether the foot of the other one is nearer to the player.
            const auto overlaps = [&](const Standing& other, const bool below) {
                return std::abs(other.foot.x - prop.position.x) < data->w * 0.5f + other.half &&
                       (below ? other.foot.y > prop.position.y && other.foot.y - other.tall < prop.position.y
                              : other.foot.y <= prop.position.y && other.foot.y > y);
            };
            if (std::ranges::any_of(structures, [&](const Standing& each) { return overlaps(each, true); })) {
                queue.emplace(render::RenderLayer::World, kBehind, std::move(picture), prop.position.y);
                continue;
            }
            if (std::ranges::any_of(units, [&](const Standing& each) { return overlaps(each, false); })) {
                picture.opacity = kSeenThrough;
            }
            queue.emplace(render::RenderLayer::World, kAmongUnits, std::move(picture), prop.position.y);
        }
    }
}
