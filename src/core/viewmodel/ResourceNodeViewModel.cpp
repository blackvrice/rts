#include "core/viewmodel/ResourceNodeViewModel.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include <algorithm>
#include <cmath>
#include <string>

namespace {
    // Gold renders as the "Gold Stone" pile: a fuller pile shows a higher stage
    // (1..6) and the pile shrinks toward stage 1 as it depletes. Each stage is a
    // separate clip keyed "resource.gold.<stage>" in data/animations.json.
    constexpr int kGoldStoneStages = 6;

    int goldStoneStage(int remaining, int total) {
        if (total <= 0) return 1;
        const float ratio = static_cast<float>(remaining) / static_cast<float>(total);
        const int stage = static_cast<int>(std::ceil(ratio * kGoldStoneStages));
        return std::clamp(stage, 1, kGoldStoneStages);
    }
}

namespace rts::core::viewmodel {
    ResourceNodeViewModel::ResourceNodeViewModel(std::shared_ptr<model::ResourceNode> node)
        : m_node(std::move(node)) {}

    bool ResourceNodeViewModel::expired() const {
        return !m_node || m_node->isDepleted();
    }

    const void* ResourceNodeViewModel::modelPtr() const {
        return m_node.get();
    }

    void ResourceNodeViewModel::buildRenderCommands(render::RenderQueue& out) const {
        if (!m_node || m_node->isDepleted()) return;

        const auto pos    = m_node->getPosition();
        const bool isGold = m_node->type() == model::ResourceNode::ResourceType::Gold;

        // The building on it is drawn instead, and only the amount stays.
        const bool hidden = m_node->isBuiltOver();

        const auto& registry = core::data::DataRegistry::global();
        // Marks and the number go by the full pile, so that they stay in place while it shrinks.
        const auto* full = registry.sprite(isGold ? "resource.gold.6" : "resource.mana");

        // 선택 링. 그림 위에 두면 원의 색이 덮인다.
        if (m_node->state().selected && !hidden) {
            out.emplace(core::render::RenderLayer::World, 4,
                core::render::DrawCircle{
                    .cx = pos.x, .cy = pos.y, .radius = full ? full->displayW * 0.5f : 38.f,
                    .border_color = 0xFFFFD700u,
                    .color        = 0x20FFD700u
                });
        }

        // 스프라이트 (data/animations.json에서 해석)
        std::string spriteKey;
        if (isGold) {
            const int stage = goldStoneStage(m_node->remaining(), m_node->totalAmount());
            spriteKey = "resource.gold." + std::to_string(stage);
        } else {
            spriteKey = "resource.mana";
        }
        if (const auto* clip = registry.sprite(spriteKey); clip && !hidden) {
            auto pile = pictureOf(*clip, pos);
            pile.showInHud = m_node->state().selected;
            // Among the units (10), as buildings are.
            out.emplace(core::render::RenderLayer::World, 10, std::move(pile), pos.y - kGivesWay);
        }

        // 남은 자원 텍스트
        const std::string label = std::to_string(m_node->remaining());
        // Above the full pile, and above the bars over the roof of a mine on a vein. Which mine it is only the world
        // knows, so there is room for the highest.
        float top = full ? full->anchorY : 48.f;
        if (hidden) {
            for (const auto id : registry.buildingTypeIds()) {
                if (registry.buildingOrDefault(id).extracts != m_node->type()) continue;
                if (const auto* mine = registry.sprite("building." + std::string { id.str() } + ".blue")) {
                    top = std::max(top, mine->anchorY + 14.f);
                }
            }
        }
        constexpr int kSize = 16;
        const float line = std::round(pos.y - top - static_cast<float>(kSize) - 6.f);
        // Yellow on the pile behind it could not be read.
        const float half = static_cast<float>(label.size()) * 4.5f + 5.f;
        out.emplace(core::render::RenderLayer::World, 12,
            core::render::DrawRect{
                .rect = model::Rect{ model::Vector2D{pos.x - half, line}, model::Vector2D{pos.x + half, line + kSize + 4.f} },
                .border_color = 0u, .color = 0x0A0E1290u
            });
        out.emplace(core::render::RenderLayer::World, 13,
            core::render::DrawText{
                .pos = {pos.x, line + 1.f},
                .color = isGold ? 0xFFD700FFu : 0xE4DAFFFFu,  // RGBA
                .fontId = 1u,
                .size = kSize,
                .text = label,
                .centered = true
            });
    }
}
