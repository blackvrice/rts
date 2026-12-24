#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <utility>
#include <vector>

#include "core/path/GridTypes.hpp"

namespace rts::core::path {
    // Walking cost of one tile, sideways and diagonally.
    inline constexpr int kStraightCost = 10;
    inline constexpr int kDiagonalCost = 14;

    // Cost of getting `dx` and `dy` tiles away with nothing in between.
    constexpr int openWalkCost(const int dx, const int dy) {
        return kStraightCost * std::max(dx, dy) + (kDiagonalCost - kStraightCost) * std::min(dx, dy);
    }

    // The cells one search may use.
    struct GridRegion {
        GridPos origin;
        int width { 0 };
        int height { 0 };

        static GridRegion between(const GridPos low, const GridPos high) {
            return { low, high.x - low.x + 1, high.y - low.y + 1 };
        }
        std::size_t cellCount() const {
            return static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        }
        bool contains(const GridPos cell) const {
            return cell.x >= origin.x && cell.y >= origin.y &&
                   cell.x < origin.x + width && cell.y < origin.y + height;
        }
        std::size_t indexOf(const GridPos cell) const {
            return static_cast<std::size_t>(cell.y - origin.y) * static_cast<std::size_t>(width) +
                   static_cast<std::size_t>(cell.x - origin.x);
        }
        GridPos cellAt(const std::size_t index) const {
            const auto w = static_cast<std::size_t>(width);
            return { origin.x + static_cast<int>(index % w), origin.y + static_cast<int>(index / w) };
        }
    };

    // A* outward from one cell. Costs are integers and equal ones are ordered by cell
    // index, so the result never depends on how the queue breaks ties.
    class GridSearch {
    public:
        static constexpr int kBlocked = -1;

        GridSearch(const GridRegion& region, const GridPos start)
            : m_region(region)
            , m_start(region.indexOf(start))
            , m_extraCost(region.cellCount(), kNotAsked)
            , m_cost(region.cellCount(), kUnvisited)
            , m_previous(region.cellCount(), region.cellCount()) {
        }

        // Returns the nearest cell on foot that `isGoal` accepts. The start cell never
        // counts: the unit is already there, and it is not enough.
        //   extraCost(cell)  on top of the step into the cell, or kBlocked
        //   remaining(cell)  lower bound for the rest of the way; 0 is always right
        template <typename ExtraCost, typename Remaining, typename IsGoal>
        std::optional<GridPos> run(const ExtraCost& extraCost, const Remaining& remaining,
                                   const IsGoal& isGoal, const int maxCost = kNoLimit) {
            constexpr std::array<GridPos, 8> kSteps {{
                { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 }
            }};
            using Entry = std::pair<int, std::size_t>;  // cost so far + rest, cell
            std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
            m_cost[m_start] = 0;
            open.push({ remaining(m_region.cellAt(m_start)), m_start });

            while (!open.empty()) {
                const auto [estimate, index] = open.top();
                open.pop();
                const GridPos cell = m_region.cellAt(index);
                if (estimate != m_cost[index] + remaining(cell)) {
                    continue;  // superseded by a cheaper way in
                }
                ++m_visited;
                if (index != m_start && isGoal(cell)) {
                    return cell;
                }

                for (const auto& step : kSteps) {
                    const GridPos next { cell.x + step.x, cell.y + step.y };
                    const int extra = extraCostOf(next, extraCost);
                    const bool diagonal = step.x != 0 && step.y != 0;
                    if (extra == kBlocked ||
                        (diagonal && (extraCostOf({ next.x, cell.y }, extraCost) == kBlocked ||
                                      extraCostOf({ cell.x, next.y }, extraCost) == kBlocked))) {
                        continue;
                    }
                    const int nextCost =
                        m_cost[index] + (diagonal ? kDiagonalCost : kStraightCost) + extra;
                    const std::size_t nextIndex = m_region.indexOf(next);
                    const int nextEstimate = nextCost + remaining(next);
                    if (nextCost < m_cost[nextIndex] && nextEstimate <= maxCost) {
                        m_cost[nextIndex] = nextCost;
                        m_previous[nextIndex] = index;
                        open.push({ nextEstimate, nextIndex });
                    }
                }
            }
            return std::nullopt;
        }

        int visited() const noexcept { return m_visited; }

        // From the start cell to `cell`, both included.
        Path pathTo(const GridPos cell) const {
            Path cells;
            for (std::size_t i = m_region.indexOf(cell); i != m_previous.size(); i = m_previous[i]) {
                cells.push_back(m_region.cellAt(i));
            }
            std::reverse(cells.begin(), cells.end());
            return cells;
        }

    private:
        static constexpr int kNoLimit = std::numeric_limits<int>::max();
        static constexpr int kUnvisited = std::numeric_limits<int>::max();
        static constexpr int kNotAsked = -2;

        // Every cell is looked at from up to eight neighbours, so ask only once.
        template <typename ExtraCost>
        int extraCostOf(const GridPos cell, const ExtraCost& extraCost) {
            if (!m_region.contains(cell)) {
                return kBlocked;
            }
            int& known = m_extraCost[m_region.indexOf(cell)];
            if (known == kNotAsked) {
                known = extraCost(cell);
            }
            return known;
        }

        GridRegion m_region;
        std::size_t m_start;
        std::vector<int> m_extraCost;
        std::vector<int> m_cost;
        std::vector<std::size_t> m_previous;  // cellCount() at the start cell
        int m_visited { 0 };
    };
}
