#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/model/Building.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"

#include <algorithm>
#include <cstddef>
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
        const auto* race = registry.raceBuilding(building);
        if (!race) return nullptr;
        return registry.sprite(std::string(stage) + "." + std::string(race->typeId.str()) + "." +
            std::to_string(registry.buildingOrDefault(building).footprintWidth) + "." +
            (model::usesBlueSprites(teamId) ? "blue" : "red"));
    }

    render::DrawSprite partOfBuilding(const data::SpriteClip& clip, const model::Vector2D position,
                                      const float share, const bool top) {
        constexpr float kDot = 2.f;  // buildings with these stages are drawn at twice their size
        const int rows = static_cast<int>(clip.displayH / kDot);
        // Whole rows, or the dots would change their size.
        const int shown = std::clamp(static_cast<int>(static_cast<float>(rows) * share), 1, rows);
        const int hidden = rows - shown;
        return render::DrawSprite {
            .x = position.x - clip.anchorX,
            .y = position.y - clip.anchorY + static_cast<float>(hidden) * kDot,
            .w = clip.displayW, .h = static_cast<float>(shown) * kDot,
            .texturePath = clip.texture,
            .sourceX = clip.sourceX, .sourceY = clip.sourceY + (top ? 0 : hidden),
            .sourceW = static_cast<int>(clip.displayW / kDot), .sourceH = shown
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

        // Selection ring, below the picture (5): its disc would tint it.
        if (m_building->state().selected) {
            out.emplace(render::RenderLayer::World, 4,
                render::DrawCircle{
                    .cx = pos.x, .cy = pos.y, .radius = 60.f,
                    .border_color = 0xFF00FFFFu,
                    .color        = 0x2000FFFFu
                });
        }

        const auto* site = m_building->isComplete() ? nullptr
            : buildingStageSprite("site", m_building->typeId(), m_building->getTeamId());
        // Building sprite resolved from data (data/animations.json).
        if (const auto* clip = core::data::DataRegistry::global().sprite(buildingSpriteKey(*m_building)); clip && site) {
            auto ground = partOfBuilding(*site, pos, 1.f, false);
            ground.showInHud = m_building->state().selected;
            ground.whiteness = m_flash.strength() * 0.45f;
            out.emplace(render::RenderLayer::World, 5, std::move(ground));
            // For the second half of the work the building itself grows in front of its site.
            if (const float grown = m_building->buildProgress01() * 2.f - 1.f; grown > 0.f) {
                auto wall = partOfBuilding(*clip, pos, grown, false);
                wall.whiteness = m_flash.strength() * 0.45f;
                out.emplace(render::RenderLayer::World, 5, std::move(wall));
            }
        } else if (clip) {
            out.emplace(render::RenderLayer::World, 5,
                render::DrawSprite{
                    .x = pos.x - clip->anchorX, .y = pos.y - clip->anchorY,
                    .w = clip->displayW,         .h = clip->displayH,
                    .texturePath  = clip->texture,
                    .sourceX = clip->sourceX, .sourceY = clip->sourceY,
                    .sourceW = clip->sourceW, .sourceH = clip->sourceH,
                    .frameCount   = clip->frameCount,
                    .framesPerSecond = clip->fps,
                    .trimTransparent = clip->trim,
                    .showInHud = m_building->state().selected,
                    .whiteness = m_flash.strength() * 0.45f  // it is large: more would dazzle
                });

            // Buildings next to each other must not flicker as one.
            float ahead = static_cast<float>(m_building->entityId().index % 16) * 0.23f;
            for (const auto& fire : firesOf(*m_building, health)) {
                const auto* flame = core::data::DataRegistry::global().sprite(fire.clip);
                if (!flame || flame->fps <= 0.f) continue;
                // A clip is one puff that goes out: a second one, half a clip later, keeps the fire burning.
                const float halfClip = static_cast<float>(flame->frameCount) / flame->fps * 0.5f;
                for (const float offset : { ahead, ahead + halfClip }) {
                    out.emplace(render::RenderLayer::World, 6,
                        render::DrawSprite{
                            .x = pos.x - clip->anchorX + clip->displayW * fire.x - flame->anchorX,
                            .y = pos.y - clip->anchorY + clip->displayH * fire.y - flame->anchorY,
                            .w = flame->displayW, .h = flame->displayH,
                            .texturePath = flame->texture,
                            .sourceX = flame->sourceX, .sourceY = flame->sourceY,
                            .sourceW = flame->sourceW, .sourceH = flame->sourceH,
                            .frameCount = flame->frameCount,
                            .framesPerSecond = flame->fps,
                            .clockOffset = offset,
                            .trimTransparent = flame->trim
                        });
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

        // HP bar background. The bars lie above the units (10) and shots (11) in front of them, and below flyers (21).
        const float barW = 84.f;
        const float barH = 7.f;
        const float barX = pos.x - barW * 0.5f;
        const float barY = pos.y - 98.f;
        out.emplace(render::RenderLayer::World, 12,
            render::DrawRect{
                .rect = model::Rect{
                    model::Vector2D{barX, barY},
                    model::Vector2D{barX + barW, barY + barH}
                },
                .border_color = 0x000000FFu,
                .color        = 0x222222FFu
            });

        // HP bar fill
        const uint32_t fillColor = health > kDamaged ? 0x44EE44FFu
                                 : health > kCritical ? 0xFFAA00FFu
                                 :                      0xEE2222FFu;
        if (health > 0.f) {
            out.emplace(render::RenderLayer::World, 13,
                render::DrawRect{
                    .rect = model::Rect{
                        model::Vector2D{barX, barY},
                        model::Vector2D{barX + barW * health, barY + barH}
                    },
                    .border_color = 0x00000000u,
                    .color        = fillColor
                });
        }

        // Construction progress bar (shown while the building is being built).
        if (!m_building->isComplete()) {
            const float progY = barY + barH + 2.f;
            out.emplace(render::RenderLayer::World, 12,
                render::DrawRect{
                    .rect = model::Rect{
                        model::Vector2D{barX, progY},
                        model::Vector2D{barX + barW, progY + 4.f}
                    },
                    .border_color = 0x000000FFu,
                    .color        = 0x1A1A1AFFu
                });
            const float buildW = barW * m_building->buildProgress01();
            if (buildW > 0.f) {
                out.emplace(render::RenderLayer::World, 13,
                    render::DrawRect{
                        .rect = model::Rect{
                            model::Vector2D{barX, progY},
                            model::Vector2D{barX + buildW, progY + 4.f}
                        },
                        .border_color = 0x00000000u,
                        .color        = 0x33CCFFFFu  // cyan = construction
                    });
            }
        }

        // Train progress bar (shown when queue is non-empty)
        if (m_building->trainQueueSize() > 0) {
            const float progW = barW * m_building->trainProgress();
            const float progY = barY + barH + 2.f;
            out.emplace(render::RenderLayer::World, 12,
                render::DrawRect{
                    .rect = model::Rect{
                        model::Vector2D{barX, progY},
                        model::Vector2D{barX + barW, progY + 4.f}
                    },
                    .border_color = 0x000000FFu,
                    .color        = 0x1A1A1AFFu
                });
            if (progW > 0.f) {
                out.emplace(render::RenderLayer::World, 13,
                    render::DrawRect{
                        .rect = model::Rect{
                            model::Vector2D{barX, progY},
                            model::Vector2D{barX + progW, progY + 4.f}
                        },
                        .border_color = 0x00000000u,
                        .color        = 0xFFD700FFu
                    });
            }
        }
    }

} // namespace rts::core::viewmodel
