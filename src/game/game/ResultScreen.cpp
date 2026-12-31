#include "game/game/ResultScreen.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "core/data/DataRegistry.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Rect.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/ScaleCommands.hpp"
#include "core/ui/HudMetrics.hpp"
#include "core/world/GameWorld.hpp"
#include "game/PlayerColors.hpp"
#include "game/game/systems/MatchRules.hpp"

namespace {
    using rts::core::world::PlayerRecord;

    struct Column {
        std::string title;
        std::uint32_t color;  // of the title and of the line in the graph
        PlayerRecord record;
        std::vector<int> army;
    };

    constexpr std::pair<const char*, int PlayerRecord::*> kRows[] {
        { "result.gold", &PlayerRecord::goldGathered },
        { "result.mana", &PlayerRecord::manaGathered },
        { "result.trained", &PlayerRecord::unitsTrained },
        { "result.lost", &PlayerRecord::unitsLost },
    };

    // The local player, then allies, then enemies. Several of a kind are numbered.
    std::vector<Column> columnsOf(const rts::core::world::GameWorld& world) {
        const auto& texts = rts::core::data::DataRegistry::global();
        const int local = world.localPlayerId();
        const auto& record = world.record();
        std::vector<Column> columns;
        const auto add = [&](const std::string& title, const int player) {
            const auto it = record.players.find(player);
            const auto army = record.army.find(player);
            const auto* slot = world.player(player);
            columns.push_back({ title, rts::core::manager::playerColorOnDark(
                                    slot ? slot->color : rts::core::model::defaultPlayerColor(player)),
                                it == record.players.end() ? PlayerRecord {} : it->second,
                                army == record.army.end() ? std::vector<int> {} : army->second });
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

    // The most army units anyone had, or 0 when there is no graph to draw. A match that was saved
    // before armies were recorded lacks its first entries, and the rest would stand at the wrong time.
    int highestArmy(const std::vector<Column>& columns, const rts::core::sim::TickCount endTick) {
        if (endTick == 0) return 0;
        const auto entries = (endTick - 1) / rts::core::world::kArmySampleTicks + 2;  // the last is the end
        int highest = 0;
        for (const auto& column : columns) {
            if (column.army.size() != entries) return 0;
            highest = std::max(highest, *std::ranges::max_element(column.army));
        }
        return highest;
    }

    // One player's army as steps: level until the next entry, then straight up or down.
    void drawArmy(rts::core::render::RenderQueue& out, const Column& column, const rts::core::model::Rect& plot,
                  const int highest, const rts::core::sim::TickCount endTick, const int zOrder) {
        constexpr float kThick = 2.0f;
        const auto bar = [&](const float left, const float top, const float right, const float bottom) {
            out.emplace(rts::core::render::RenderLayer::UI, zOrder, rts::core::render::DrawRect {
                .rect = { { left, top }, { right + kThick, bottom + kThick } },
                .border_color = 0u, .color = column.color });
        };
        const auto xAt = [&](const std::size_t i) {
            const auto tick = std::min(static_cast<rts::core::sim::TickCount>(i) * rts::core::world::kArmySampleTicks, endTick);
            return std::round(plot.left() + plot.width() * (static_cast<float>(tick) / static_cast<float>(endTick)));
        };
        const auto yAt = [&](const int units) {
            return std::round(plot.bottom() - plot.height() * static_cast<float>(units) / static_cast<float>(highest));
        };
        // A long match has more entries than the plot has room for.
        const std::size_t last = column.army.size() - 1;
        const std::size_t step = 1 + last / static_cast<std::size_t>(plot.width() / 3.0f);
        std::size_t from = 0;  // where the level part began
        for (std::size_t i = 0; i < last;) {
            const std::size_t next = std::min(i + step, last);
            const float y = yAt(column.army[from]), nextY = yAt(column.army[next]);
            if (nextY != y || next == last) {
                bar(xAt(from), y, xAt(next), y);
                if (nextY != y) bar(xAt(next), std::min(y, nextY), xAt(next), std::max(y, nextY));
                from = next;
            }
            i = next;
        }
    }
}

namespace rts::core::manager {
    void renderResultScreen(render::RenderQueue& out, const world::GameWorld& world, const model::Vector2D& pixels,
                            const float hudScale) {
        if (!MatchRules::isResultShown(world)) {
            return;
        }
        constexpr float kTitleHeight = 56.0f, kLineHeight = 28.0f;
        constexpr float kPadding = 28.0f, kSide = 44.0f;  // clear of the frame and its corners
        constexpr float kLabelWidth = 160.0f, kColumnWidth = 110.0f;
        using Type = ui::HudTypography;
        constexpr std::uint32_t kWhite = 0xFFFFFFFFu, kDim = 0xB9C7C4FFu, kGold = 0xFFD75EFFu, kRed = 0xFF5A4AFFu;

        // Laid out in units of the design, like the HUD, and made larger at the end.
        const model::Vector2D screen = pixels / hudScale;
        const std::size_t first = out.commands().size();
        const auto& texts = data::DataRegistry::global();
        const bool won = world.gameResult() == world::GameResult::Victory;
        // Without a full record its numbers would be wrong. The time is always right.
        const auto columns = world.record().complete ? columnsOf(world) : std::vector<Column> {};

        // The time, the table and the hint, with half a line around the table.
        const float tableHeight = columns.empty() ? 0.0f
            : kLineHeight * static_cast<float>(std::size(kRows) + 2);

        // The graph stands to the right of the table, if the screen has room for both.
        constexpr float kMargin = 80.0f, kGap = 60.0f, kMinGraph = 200.0f, kMaxGraph = 480.0f;
        const auto endTick = world.record().endTick;
        const int highest = highestArmy(columns, endTick);
        const float tableWidth = kLabelWidth + kColumnWidth * static_cast<float>(columns.size());
        const float graphWidth = std::min(kMaxGraph, screen.x - kMargin * 2.0f - tableWidth - kGap);
        const bool hasGraph = highest > 0 && graphWidth >= kMinGraph;

        const float height = kPadding * 2.0f + kTitleHeight + kLineHeight * (hasGraph ? 3.0f : 2.0f) + tableHeight;
        // The middle of what the console leaves free (core/ui/HudMetrics.hpp).
        const float free = screen.y - ui::designConsoleHeight(screen);
        const float top = std::max(0.0f, (free - height) * 0.5f);
        const float middle = screen.x * 0.5f;

        // As wide as the table and the graph. Without them it still has room for the hint. The match goes on around it.
        constexpr float kLeastWidth = 480.0f;
        const float contentWidth = columns.empty() ? 0.0f : tableWidth + (hasGraph ? kGap + graphWidth : 0.0f);
        const float half = std::max(kLeastWidth, contentWidth + kSide * 2.0f) * 0.5f;
        out.emplace(render::RenderLayer::UI, -51, render::DrawRect {
            .rect = { { middle - half, top }, { middle + half, top + height } },
            .border_color = won ? kGold : kRed,
            .color = 0x1E262EF0u, .look = render::BoxLook::Panel });
        const auto write = [&](const float x, const float y, const std::uint32_t color, const float size, std::string text) {
            out.emplace(render::RenderLayer::UI, -50, render::DrawText {
                .pos = { x, y }, .color = color, .fontId = 1u, .size = static_cast<int>(size),
                .text = std::move(text), .centered = true });
        };

        float y = top + kPadding;
        write(middle, y, won ? kGold : kRed, Type::resultTitle, texts.text(won ? "result.victory" : "result.defeat"));
        y += kTitleHeight;
        write(middle, y, kWhite, Type::resultNote, texts.text("result.time") + " " + timeOf(endTick));
        y += kLineHeight;

        if (!columns.empty()) {
            y += kLineHeight * 0.5f;
            // The words of the first column are short, and the last number of the graph sticks out of it.
            const float left = middle - contentWidth * 0.5f - (hasGraph ? 16.0f : 0.0f);
            const auto columnAt = [&](const std::size_t i) {
                return left + kLabelWidth + kColumnWidth * (static_cast<float>(i) + 0.5f);
            };
            for (std::size_t i = 0; i < columns.size(); ++i) {
                write(columnAt(i), y, columns[i].color, Type::resultText, columns[i].title);
            }
            if (hasGraph) {
                // On whole pixels, like the lines in it.
                const model::Vector2D corner { std::round(left + tableWidth + kGap), std::round(y + kLineHeight + 4.0f) };
                const model::Rect plot { corner, { corner.x + graphWidth, corner.y + kLineHeight * 4.0f } };
                write((plot.left() + plot.right()) * 0.5f, y, kDim, Type::resultText, texts.text("result.army"));
                out.emplace(render::RenderLayer::UI, -50, render::DrawRect {
                    .rect = plot, .border_color = 0xB9C7C460u, .color = 0x00000050u });
                for (std::size_t i = 0; i < columns.size(); ++i) {
                    // The player's own line lies on top where two are equal.
                    drawArmy(out, columns[i], plot, highest, endTick, i == 0 ? -48 : -49);
                }
                write(plot.left() - 22.0f, plot.top() - 10.0f, kDim, Type::resultGraph, std::to_string(highest));
                write(plot.left() - 22.0f, plot.bottom() - 12.0f, kDim, Type::resultGraph, "0");
                write(plot.left(), plot.bottom() + 4.0f, kDim, Type::resultGraph, timeOf(0));
                write(plot.right(), plot.bottom() + 4.0f, kDim, Type::resultGraph, timeOf(endTick));
            }
            for (const auto& [key, value] : kRows) {
                y += kLineHeight;
                write(left + kLabelWidth * 0.5f, y, kDim, Type::resultText, texts.text(key));
                for (std::size_t i = 0; i < columns.size(); ++i) {
                    write(columnAt(i), y, kWhite, Type::resultText, std::to_string(columns[i].record.*value));
                }
            }
            y += kLineHeight * (hasGraph ? 2.5f : 1.5f);
        }
        write(middle, y, kWhite, Type::resultNote, texts.text(world.isReplayActive() ? "result.replay_hint" : "result.hint"));
        render::scaleCommands(out, first, hudScale);
    }
}
