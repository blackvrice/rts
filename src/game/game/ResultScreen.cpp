#include "game/game/ResultScreen.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/world/GameWorld.hpp"

namespace {
    using rts::core::world::PlayerRecord;

    struct Column {
        std::string title;
        PlayerRecord record;
    };

    constexpr std::pair<const char*, int PlayerRecord::*> kRows[] {
        { "result.gold", &PlayerRecord::goldGathered },
        { "result.wood", &PlayerRecord::woodGathered },
        { "result.trained", &PlayerRecord::unitsTrained },
        { "result.lost", &PlayerRecord::unitsLost },
    };

    // The local player, then allies, then enemies. Several of a kind are numbered.
    std::vector<Column> columnsOf(const rts::core::world::GameWorld& world) {
        const auto& texts = rts::core::data::DataRegistry::global();
        const int local = world.localPlayerId();
        const auto& record = world.record().players;
        std::vector<Column> columns;
        const auto add = [&](const std::string& title, const int player) {
            const auto it = record.find(player);
            columns.push_back({ title, it == record.end() ? PlayerRecord {} : it->second });
        };
        add(texts.text("result.you"), local);
        for (const bool allies : { true, false }) {
            std::vector<int> group;
            for (const auto& slot : world.players()) {
                if (slot.id != local && world.areAllies(local, slot.id) == allies) group.push_back(slot.id);
            }
            const std::string name = texts.text(allies ? "result.ally" : "result.enemy");
            for (std::size_t i = 0; i < group.size(); ++i) {
                add(group.size() == 1 ? name : name + " " + std::to_string(i + 1), group[i]);
            }
        }
        return columns;
    }

    std::string timeOf(const rts::core::sim::TickCount tick) {
        const auto seconds = static_cast<std::uint64_t>(tick) / rts::core::sim::kLogicTickHz;
        return std::format("{}:{:02}", seconds / 60, seconds % 60);
    }
}

namespace rts::core::manager {
    void renderResultScreen(render::RenderQueue& out, const world::GameWorld& world, const model::Vector2D& screen) {
        if (world.gameResult() == world::GameResult::InProgress) {
            return;
        }
        constexpr float kTitleHeight = 70.0f, kLineHeight = 28.0f, kPadding = 14.0f;
        constexpr float kLabelWidth = 160.0f, kColumnWidth = 110.0f;
        constexpr std::uint32_t kWhite = 0xFFFFFFFFu, kDim = 0xB9C7C4FFu;

        const auto& texts = data::DataRegistry::global();
        const bool won = world.gameResult() == world::GameResult::Victory;
        // Without a full record its numbers would be wrong. The time is always right.
        const auto columns = world.record().complete ? columnsOf(world) : std::vector<Column> {};

        // The time, the table and the hint, with half a line around the table.
        const float tableHeight = columns.empty() ? 0.0f
            : kLineHeight * static_cast<float>(std::size(kRows) + 2);
        const float height = kPadding * 2.0f + kTitleHeight + kLineHeight * 2.0f + tableHeight;
        // The middle of what the console leaves free (HudOverlay::layout).
        const float free = screen.y - std::clamp(screen.y * 0.24f, 220.0f, 270.0f);
        const float top = std::max(0.0f, (free - height) * 0.5f);
        const float middle = screen.x * 0.5f;

        // A band across the whole screen: the match goes on behind the words, whatever their length.
        out.emplace(render::RenderLayer::UI, -51, render::DrawRect {
            .rect = { { 0.0f, top }, { screen.x, top + height } },
            .border_color = won ? 0x33FF66A0u : 0xFF3333A0u,
            .color = 0x000000B4u });
        const auto write = [&](const float x, const float y, const std::uint32_t color, const int size, std::string text) {
            out.emplace(render::RenderLayer::UI, -50, render::DrawText {
                .pos = { x, y }, .color = color, .fontId = 1u, .size = size, .text = std::move(text), .centered = true });
        };

        float y = top + kPadding;
        write(middle, y, won ? 0x33FF66FFu : 0xFF3333FFu, 48, texts.text(won ? "result.victory" : "result.defeat"));
        y += kTitleHeight;
        write(middle, y, kWhite, 20, texts.text("result.time") + " " + timeOf(world.record().endTick));
        y += kLineHeight;

        if (!columns.empty()) {
            y += kLineHeight * 0.5f;
            const float left = middle - (kLabelWidth + kColumnWidth * static_cast<float>(columns.size())) * 0.5f;
            const auto columnAt = [&](const std::size_t i) {
                return left + kLabelWidth + kColumnWidth * (static_cast<float>(i) + 0.5f);
            };
            for (std::size_t i = 0; i < columns.size(); ++i) {
                write(columnAt(i), y, kDim, 18, columns[i].title);
            }
            for (const auto& [key, value] : kRows) {
                y += kLineHeight;
                write(left + kLabelWidth * 0.5f, y, kDim, 18, texts.text(key));
                for (std::size_t i = 0; i < columns.size(); ++i) {
                    write(columnAt(i), y, kWhite, 18, std::to_string(columns[i].record.*value));
                }
            }
            y += kLineHeight * 1.5f;
        }
        write(middle, y, kWhite, 20, texts.text(world.isReplayActive() ? "result.replay_hint" : "result.hint"));
    }
}
