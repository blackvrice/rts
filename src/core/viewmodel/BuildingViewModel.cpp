#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/model/Building.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"

#include <string>
#include <string_view>

#include "core/model/PlayerSlot.hpp"

namespace {
    // 건물의 문자열 id 로 스프라이트 키를 만든다.
    std::string buildingSpriteKey(const std::string_view buildingId, int teamId) {
        // Placeholder colors until per-player sprite sets exist (roadmap M2-E6).
        const std::string team = rts::core::model::usesBlueSprites(teamId) ? "blue" : "red";
        return "building." + std::string { buildingId } + "." + team;
    }
}

namespace rts::core::viewmodel {

    BuildingViewModel::BuildingViewModel(std::shared_ptr<model::Building> building)
        : m_building(std::move(building)) {}

    bool BuildingViewModel::expired() const {
        return !m_building || m_building->getAction() == model::ActionType::Dead;
    }

    const void* BuildingViewModel::modelPtr() const {
        return m_building.get();
    }

    void BuildingViewModel::buildRenderCommands(render::RenderQueue& out) const {
        if (!m_building || m_building->getAction() == model::ActionType::Dead) return;

        const auto pos = m_building->getPosition();

        // Selection ring
        if (m_building->state().selected) {
            out.emplace(render::RenderLayer::World, 8,
                render::DrawCircle{
                    .cx = pos.x, .cy = pos.y, .radius = 60.f,
                    .border_color = 0xFF00FFFFu,
                    .color        = 0x2000FFFFu
                });
        }

        // Building sprite resolved from data (data/animations.json).
        if (const auto* clip = core::data::DataRegistry::global().sprite(
                buildingSpriteKey(m_building->typeId().str(), m_building->getTeamId()))) {
            out.emplace(render::RenderLayer::World, 5,
                render::DrawSprite{
                    .x = pos.x - clip->anchorX, .y = pos.y - clip->anchorY,
                    .w = clip->displayW,         .h = clip->displayH,
                    .texturePath  = clip->texture,
                    .sourceX = clip->sourceX, .sourceY = clip->sourceY,
                    .sourceW = clip->sourceW, .sourceH = clip->sourceH,
                    .frameCount   = clip->frameCount,
                    .framesPerSecond = clip->fps,
                    .trimTransparent = clip->trim
                });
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
                .border_color = 0xFF000000u,
                .color        = 0xFF222222u
            });

        // HP bar fill
        const float ratio = m_building->getMaxHp() > 0.f
            ? m_building->getHp() / m_building->getMaxHp() : 0.f;
        const uint32_t fillColor = ratio > 0.5f ? 0xFF44EE44u
                                 : ratio > 0.25f ? 0xFFFFAA00u
                                 :                 0xFFEE2222u;
        if (ratio > 0.f) {
            out.emplace(render::RenderLayer::World, 13,
                render::DrawRect{
                    .rect = model::Rect{
                        model::Vector2D{barX, barY},
                        model::Vector2D{barX + barW * ratio, barY + barH}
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
                    .border_color = 0xFF000000u,
                    .color        = 0xFF1A1A1Au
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
                        .color        = 0xFF33CCFFu  // cyan = construction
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
                    .border_color = 0xFF000000u,
                    .color        = 0xFF1A1A1Au
                });
            if (progW > 0.f) {
                out.emplace(render::RenderLayer::World, 13,
                    render::DrawRect{
                        .rect = model::Rect{
                            model::Vector2D{barX, progY},
                            model::Vector2D{barX + progW, progY + 4.f}
                        },
                        .border_color = 0x00000000u,
                        .color        = 0xFFFFD700u
                    });
            }
        }
    }

} // namespace rts::core::viewmodel
