#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/model/Building.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "core/model/PlayerSlot.hpp"

namespace {
    // Shares of the health at which the bar changes its colour: there the building starts to burn,
    // and there it burns badly.
    constexpr float kDamaged = 0.5f;
    constexpr float kCritical = 0.25f;

    // Where a fire starts, in shares of the box of the building's picture. The pictures stand at the
    // bottom of it and differ in height, so every place is low enough to be on all of them.
    struct Fire {
        float x, y;
        const char* clip;
    };
    constexpr Fire kFires[] {
        { 0.33f, 0.76f, "effect.fire.2" },
        { 0.65f, 0.66f, "effect.fire.1" },
        // The rest only when it is about to fall.
        { 0.45f, 0.62f, "effect.fire.3" },
        { 0.72f, 0.80f, "effect.fire.3" },
    };
    constexpr std::size_t kFiresOfDamaged = 2;

    std::span<const Fire> firesOf(const rts::core::model::Building& building, const float health) {
        // A building site has little health because it is new.
        if (!building.isComplete() || health > kDamaged) return {};
        return std::span(kFires).first(health > kCritical ? kFiresOfDamaged : std::size(kFires));
    }
}

namespace rts::core::viewmodel {

    std::string buildingSpriteKey(const model::Building& building) {
        // Placeholder colors until per-player sprite sets exist (roadmap M2-E6).
        const std::string team = model::usesBlueSprites(building.getTeamId()) ? "blue" : "red";
        const auto id = building.typeId().str();
        return "building." + std::string { id.empty() ? std::string_view { "barracks" } : id } + "." + team;
    }

    const data::SpriteClip* buildingStageSprite(const std::string_view stage, const type::TypeId building,
                                                const int teamId) {
        const auto& registry = data::DataRegistry::global();
        return registry.sprite(std::string(stage) + "." + std::string(building.str()) + "." +
            (model::usesBlueSprites(teamId) ? "blue" : "red"));
    }

    render::DrawSprite pictureOf(const data::SpriteClip& clip, const model::Vector2D position) {
        return render::DrawSprite {
            .x = position.x - clip.anchorX, .y = position.y - clip.anchorY,
            .w = clip.displayW, .h = clip.displayH,
            .texturePath = clip.texture,
            .sourceX = clip.sourceX, .sourceY = clip.sourceY, .sourceW = clip.sourceW, .sourceH = clip.sourceH,
            .frameCount = clip.frameCount, .framesPerSecond = clip.fps,
            .trimTransparent = clip.trim, .role = render::SpriteRole::Structure
        };
    }

    render::DrawSprite partOfBuilding(const data::SpriteClip& clip, const model::Vector2D position,
                                      const float share, const bool top) {
        // Buildings with these stages have dots of two pixels before they are enlarged.
        const float kDot = 2.f * clip.visualScale;
        const int rows = static_cast<int>(std::lround(clip.displayH / kDot));
        // Whole rows, or the dots would change their size.
        const int shown = std::clamp(static_cast<int>(static_cast<float>(rows) * share), 1, rows);
        const int hidden = rows - shown;
        return render::DrawSprite {
            .x = position.x - clip.anchorX,
            .y = position.y - clip.anchorY + static_cast<float>(hidden) * kDot,
            .w = clip.displayW, .h = static_cast<float>(shown) * kDot,
            .texturePath = clip.texture,
            .sourceX = clip.sourceX, .sourceY = clip.sourceY + (top ? 0 : hidden),
            .sourceW = static_cast<int>(std::lround(clip.displayW / kDot)), .sourceH = shown,
            .role = render::SpriteRole::Structure
        };
    }

    BuildingViewModel::BuildingViewModel(std::shared_ptr<model::Building> building)
        : m_building(std::move(building)) {}

    void BuildingViewModel::update(const ViewSyncContext& ctx) {
        if (m_building) m_flash.update(ctx, m_building->getHp(), m_building->getMaxHp());
    }

    bool BuildingViewModel::expired() const {
        return !m_building || m_building->getAction() == model::ActionType::Dead;
    }

    const void* BuildingViewModel::modelPtr() const {
        return m_building.get();
    }

    void BuildingViewModel::buildRenderCommands(render::RenderQueue& out) const {
        if (!m_building || m_building->getAction() == model::ActionType::Dead) return;

        const auto pos = m_building->getPosition();
        const float health = m_building->getMaxHp() > 0.f
            ? m_building->getHp() / m_building->getMaxHp() : 0.f;

        const auto* picture = core::data::DataRegistry::global().sprite(buildingSpriteKey(*m_building));
        // Among the units (10): who stands nearer to the player covers who is behind.
        constexpr int kStanding = 10;
        // By the near edge of the ground it takes up: whoever stands beside or behind that is behind the walls.
        const float depth = pos.y + m_building->bodyHalfExtents().y.toFloat() - kGivesWay;

        // Selection ring, below the picture: its disc would tint it.
        if (m_building->state().selected) {
            out.emplace(render::RenderLayer::World, 4,
                render::DrawCircle{
                    .cx = pos.x, .cy = pos.y, .radius = picture ? std::clamp(picture->displayW * 0.42f, 44.f, 120.f) : 60.f,
                    .border_color = 0xFF00FFFFu,
                    .color        = 0x2000FFFFu
                });
        }

        const auto* site = m_building->isComplete() ? nullptr
            : buildingStageSprite("site", m_building->typeId(), m_building->getTeamId());
        // Building sprite resolved from data (data/animations.json).
        if (const auto* clip = picture; clip && site) {
            auto ground = partOfBuilding(*site, pos, 1.f, false);
            ground.showInHud = m_building->state().selected;
            ground.whiteness = m_flash.strength() * 0.45f;
            out.emplace(render::RenderLayer::World, kStanding, std::move(ground), depth);
            // For the second half of the work the building itself grows in front of its site.
            if (const float grown = m_building->buildProgress01() * 2.f - 1.f; grown > 0.f) {
                auto wall = partOfBuilding(*clip, pos, grown, false);
                wall.whiteness = m_flash.strength() * 0.45f;
                out.emplace(render::RenderLayer::World, kStanding, std::move(wall), depth);
            }
        } else if (clip) {
            auto whole = pictureOf(*clip, pos);
            whole.showInHud = m_building->state().selected;
            whole.whiteness = m_flash.strength() * 0.45f;  // it is large: more would dazzle
            out.emplace(render::RenderLayer::World, kStanding, std::move(whole), depth);

            // Buildings next to each other must not flicker as one.
            float ahead = static_cast<float>(m_building->entityId().index % 16) * 0.23f;
            for (const auto& fire : firesOf(*m_building, health)) {
                const auto* flame = core::data::DataRegistry::global().sprite(fire.clip);
                if (!flame || flame->fps <= 0.f) continue;
                // A clip is one puff that goes out: a second one, half a clip later, keeps the fire burning.
                const float halfClip = static_cast<float>(flame->frameCount) / flame->fps * 0.5f;
                for (const float offset : { ahead, ahead + halfClip }) {
                    auto burning = pictureOf(flame->scaledTo(clip->visualScale),
                        { pos.x - clip->anchorX + clip->displayW * fire.x, pos.y - clip->anchorY + clip->displayH * fire.y });
                    burning.clockOffset = offset;
                    burning.role = render::SpriteRole::Other;
                    out.emplace(render::RenderLayer::World, kStanding, std::move(burning), depth);
                }
                ahead += 0.37f;
            }
        } else {
            // A building of the data without art yet: the ground it takes up, in the team's colour.
            // Unseen, it would only be a place where nobody can walk.
            const auto half = m_building->bodyHalfExtents();
            const model::Vector2D corner { half.x.toFloat(), half.y.toFloat() };
            out.emplace(render::RenderLayer::World, 5,
                render::DrawRect{
                    .rect = model::Rect{
                        model::Vector2D{pos.x - corner.x, pos.y - corner.y},
                        model::Vector2D{pos.x + corner.x, pos.y + corner.y}
                    },
                    .border_color = 0x1A1A1AFFu,  // 0xRRGGBBAA, unlike the disc of a unit
                    .color = model::usesBlueSprites(m_building->getTeamId()) ? 0x4A7FD0FFu : 0xD04A4AFFu
                });
        }

        // The bars stand over the roof. They lie above the units (10) and shots (11) in front of them, and below flyers (21).
        const auto bar = [&](const float x, const float y, const float width, const float height, const float share,
                             const std::uint32_t ground, const std::uint32_t fill) {
            const auto part = [&](const int z, const float w, const std::uint32_t border, const std::uint32_t color) {
                out.emplace(render::RenderLayer::World, z,
                    render::DrawRect{
                        .rect = model::Rect{ model::Vector2D{x, y}, model::Vector2D{x + w, y + height} },
                        .border_color = border, .color = color
                    });
            };
            part(12, width, 0x000000FFu, ground);
            if (share > 0.f) part(13, width * share, 0x00000000u, fill);
        };
        constexpr float kBarH = 7.f, kProgressH = 5.f, kOverRoof = 14.f;
        const float barW = picture ? std::clamp(std::round(picture->displayW * 0.6f), 84.f, 150.f) : 84.f;
        const float barX = std::round(pos.x - barW * 0.5f);
        // Of the finished building from the start: the bar must not climb with the walls.
        const float barY = std::round(pos.y - (picture ? picture->anchorY : 84.f) - kOverRoof);
        bar(barX, barY, barW, kBarH, health, 0x222222FFu,
            health > kDamaged ? 0x44EE44FFu : health > kCritical ? 0xFFAA00FFu : 0xEE2222FFu);

        // A building cannot train while it is being built, so one place does for both.
        const float progressY = barY + kBarH + 2.f;
        if (!m_building->isComplete()) {
            bar(barX, progressY, barW, kProgressH, m_building->buildProgress01(), 0x1A1A1AFFu, 0x33CCFFFFu);
        } else if (m_building->trainQueueSize() > 0) {
            bar(barX, progressY, barW, kProgressH, m_building->trainProgress(), 0x1A1A1AFFu, 0xFFD700FFu);
        }
    }

} // namespace rts::core::viewmodel
