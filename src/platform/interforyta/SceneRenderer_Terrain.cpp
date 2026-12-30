#include "platform/interforyta/SceneRenderer.hpp"

#include <algorithm>
#include <cmath>

#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"

// Banks and cliffs on maps with small cells. An edge does not follow the sides of the cells but the lines between
// their middles, so cells that go down like stairs make one slanting line. The squares looked at here have the middles
// of four cells as their corners. Each edge in such a square is cut into columns two pixels wide, which is one dot of
// the art, and every column takes its strip from the same pictures that straight edges use.
namespace rts::platform::interforyta {
    namespace {
        constexpr float kSide = 16.0f;    // of a square, and of a cell
        constexpr float kHalf = kSide * 0.5f;
        constexpr float kDot = 2.0f;
        constexpr int kDotsPerHalf = 4;

        // One half of a square, left or right. `top` and `bottom` are its own two corners, the others those of the
        // other half.
        struct Half {
            bool top, bottom, otherTop, otherBottom;

            bool hasEdge() const { return top != bottom; }
            // A lone corner is cut off at a slant. Of two that touch only at a point both are.
            bool isFlat() const { return otherTop == top && otherBottom == bottom; }
            // How far down the square the edge is, `dots` away from the outer side of the square.
            float edgeAt(const int dots) const {
                if (isFlat()) return kHalf;
                const float reach = kHalf - static_cast<float>(dots) * kDot;
                const bool topIsAlone = otherTop == otherBottom ? top != otherTop : top;
                return topIsAlone ? reach : kSide - reach;
            }
        };

        // Calls visit(left, width, edge) for every column with an edge, left to right. `edge` counts from the top.
        void eachColumn(const Half& half, const bool isLeft, const auto& visit) {
            if (!half.hasEdge()) return;
            if (half.isFlat()) {
                visit(isLeft ? 0.0f : kHalf, kHalf, kHalf);
                return;
            }
            for (int i = 0; i < kDotsPerHalf; ++i) {
                const int dots = isLeft ? i : kDotsPerHalf - 1 - i;
                visit((isLeft ? 0.0f : kHalf) + static_cast<float>(i) * kDot, kDot, half.edgeAt(dots));
            }
        }

        // The four corners of a square, true where the cell is of the kind that is looked for.
        struct Square {
            bool topLeft, topRight, bottomLeft, bottomRight;

            Half left() const { return {topLeft, bottomLeft, topRight, bottomRight}; }
            Half right() const { return {topRight, bottomRight, topLeft, bottomLeft}; }
            bool isUniform() const { return topLeft == topRight && topLeft == bottomLeft && topLeft == bottomRight; }
            bool isUpright() const { return topLeft == bottomLeft && topRight == bottomRight && topLeft != topRight; }
        };

        // The banks around the 3x3 tiles of grass in a shore sheet.
        constexpr float kArtTile = 64.0f, kBlock = kArtTile * 3.0f, kBank = 12.0f;

        float alongBlock(const float at) { return kArtTile + std::fmod(at, kArtTile); }
    }

    void SceneRenderer::drawShores(const core::render::TerrainGrid& grid, const CellRange& cells) {
        const auto& themes = core::data::DataRegistry::global().themes();
        const auto isWet = [&](const int x, const int y) {
            return grid.isBlocked(std::clamp(x, 0, grid.width - 1), std::clamp(y, 0, grid.height - 1));
        };
        const auto squareAt = [&](const int x, const int y) {
            return Square {isWet(x, y), isWet(x + 1, y), isWet(x, y + 1), isWet(x + 1, y + 1)};
        };
        const auto isNearWater = [&](const int x, const int y) {
            for (int j = -1; j <= 1; ++j) {
                for (int i = -1; i <= 1; ++i) {
                    if (isWet(x + i, y + j)) return true;
                }
            }
            return false;
        };
        const auto themeAt = [&](const int x, const int y) -> const auto& {
            return themes[std::min<std::size_t>(grid.themeAt(x, y), themes.size() - 1)];
        };
        const auto shoreAt = [&](const int x, const int y) { return m_textures.load(themeAt(x, y).shore); };

        // draw(DrawTerrain) put water under all of the cells beside it. The land comes back over that.
        const auto layLand = [&](const int x, const int y, const float left, const float top, const float right, const float bottom) {
            if (bottom <= top) return;
            if (const auto* ground = m_textures.load(themeAt(x, y).ground)) repeatTexture(left, top, right, bottom, *ground);
        };
        for (int y = cells.top - 1; y < cells.bottom; ++y) {
            for (int x = cells.left - 1; x < cells.right; ++x) {
                const auto square = squareAt(x, y);
                const float left = (static_cast<float>(x) + 0.5f) * kSide, top = (static_cast<float>(y) + 0.5f) * kSide;
                if (square.isUniform() && (square.topLeft || !(isNearWater(x, y) || isNearWater(x + 1, y) ||
                                                              isNearWater(x, y + 1) || isNearWater(x + 1, y + 1)))) {
                    continue;
                }
                for (const bool isLeft : {true, false}) {
                    const Half half = isLeft ? square.left() : square.right();
                    const int column = isLeft ? x : x + 1;
                    const float start = left + (isLeft ? 0.0f : kHalf);
                    if (!half.hasEdge()) {
                        if (half.top) continue;
                        layLand(column, y, start, top, start + kHalf, top + kHalf);
                        layLand(column, y + 1, start, top + kHalf, start + kHalf, top + kSide);
                        continue;
                    }
                    eachColumn(half, isLeft, [&](const float at, const float width, const float edge) {
                        if (half.top) layLand(column, y + 1, left + at, top + edge, left + at + width, top + kSide);
                        else layLand(column, y, left + at, top, left + at + width, top + edge);
                    });
                }
                gridLines(left, top, left + kSide, top + kSide);
            }
        }

        const auto bank = [&](const TextureAsset* sheet, const float x, const float y, const float w, const float h,
                              const float sourceX, const float sourceY) {
            if (sheet) texturedRect(x, y, w, h, *sheet, sourceX, sourceY, w, h);
        };
        for (int y = cells.top - 1; y < cells.bottom; ++y) {
            for (int x = cells.left - 1; x < cells.right; ++x) {
                const auto square = squareAt(x, y);
                if (!square.isUpright()) continue;
                const float middle = static_cast<float>(x + 1) * kSide, top = (static_cast<float>(y) + 0.5f) * kSide;
                if (square.topLeft) bank(shoreAt(x + 1, y), middle, top, kBank, kSide, 0.0f, alongBlock(top));
                else bank(shoreAt(x, y), middle - kBank, top, kBank, kSide, kBlock - kBank, alongBlock(top));
            }
        }
        for (int y = cells.top - 1; y < cells.bottom; ++y) {
            for (int x = cells.left - 1; x < cells.right; ++x) {
                const auto square = squareAt(x, y);
                const float left = (static_cast<float>(x) + 0.5f) * kSide, top = (static_cast<float>(y) + 0.5f) * kSide;
                for (const bool isLeft : {true, false}) {
                    const Half half = isLeft ? square.left() : square.right();
                    const int column = isLeft ? x : x + 1;
                    eachColumn(half, isLeft, [&](const float at, const float width, const float edge) {
                        const float start = left + at;
                        if (half.top) bank(shoreAt(column, y + 1), start, top + edge, width, kBank, alongBlock(start), 0.0f);
                        else bank(shoreAt(column, y), start, top + edge - kBank, width, kBank, alongBlock(start), kBlock - kBank);
                    });
                }
            }
        }
    }

    void SceneRenderer::drawCliffs(const core::render::TerrainGrid& grid, const CellRange& cells) {
        using core::map::Level;
        if (grid.levels.empty()) {
            return;
        }
        // The high ground is drawn this much further up than it lies, so the rock in front of it stands on the two
        // blocked cells and covers nobody.
        constexpr float kLift = 12.0f, kFace = 28.0f, kRampTop = 32.0f, kSheet = 128.0f;
        constexpr Color kShade = 0x50000000u;  // at the foot of the rock, black whatever the order of the bytes
        const auto& themes = core::data::DataRegistry::global().themes();
        const auto sheetAt = [&](const int x, const int y, const bool shore) {
            const auto& theme = themes[std::min<std::size_t>(grid.themeAt(x, y), themes.size() - 1)];
            return m_textures.load(shore ? theme.shore : theme.cliff);
        };
        // A face reaches down from the square above the screen.
        const CellRange seen { cells.left - 1, cells.top - 3, cells.right, cells.bottom + 1 };
        const auto eachSquare = [&](const auto& visit) {
            for (int y = seen.top; y < seen.bottom; ++y) {
                for (int x = seen.left; x < seen.right; ++x) {
                    const Level levels[] = {grid.levelAt(x, y), grid.levelAt(x + 1, y), grid.levelAt(x, y + 1), grid.levelAt(x + 1, y + 1)};
                    if (levels[0] == levels[1] && levels[0] == levels[2] && levels[0] == levels[3] && levels[0] != Level::Ramp) continue;
                    visit(x, y, levels, (static_cast<float>(x) + 0.5f) * kSide, (static_cast<float>(y) + 0.5f) * kSide);
                }
            }
        };

        // Ramps first: the ends of the cliffs stand on their sides.
        eachSquare([&](const int x, const int y, const Level* levels, const float left, const float top) {
            const Square square {levels[0] == Level::Ramp, levels[1] == Level::Ramp, levels[2] == Level::Ramp, levels[3] == Level::Ramp};
            for (const bool isLeft : {true, false}) {
                const Half half = isLeft ? square.left() : square.right();
                const auto* sheet = sheetAt(isLeft ? x : x + 1, half.top ? y : y + 1, false);
                if (!sheet || !(half.top || half.bottom)) continue;
                const auto lay = [&](const float start, const float from, const float width, const float to) {
                    texturedRect(start, from, width, to - from, *sheet, std::fmod(start, kSheet),
                                 kRampTop + std::fmod(from, kSheet), width, to - from);
                };
                if (!half.hasEdge()) {
                    // The picture starts anew every kSheet pixels, which is always in the middle of a square.
                    lay(left + (isLeft ? 0.0f : kHalf), top, kHalf, top + kHalf);
                    lay(left + (isLeft ? 0.0f : kHalf), top + kHalf, kHalf, top + kSide);
                    continue;
                }
                eachColumn(half, isLeft, [&](const float at, const float width, const float edge) {
                    if (half.top) {
                        lay(left + at, top, width, top + std::min(edge, kHalf));
                        if (edge > kHalf) lay(left + at, top + kHalf, width, top + edge);
                    } else {
                        if (edge < kHalf) lay(left + at, top + edge, width, top + kHalf);
                        lay(left + at, top + std::max(edge, kHalf), width, top + kSide);
                    }
                });
            }
        });

        // Where a ramp takes a corner, the edge goes on straight up to it.
        const auto isHigh = [](const Level own, const Level beside, const Level across) {
            return own != Level::Ramp ? own == Level::High : beside != Level::Ramp ? beside == Level::High : across == Level::High;
        };
        eachSquare([&](const int x, const int y, const Level* levels, const float left, const float top) {
            const float middle = left + kHalf;
            for (const int row : {0, 1}) {
                const Level a = levels[row * 2], b = levels[row * 2 + 1], c = levels[2 - row * 2], d = levels[3 - row * 2];
                if (a == Level::Ramp || b == Level::Ramp || a == b) continue;
                if (isHigh(c, a, d) != (a == Level::High) || isHigh(d, b, c) != (b == Level::High)) continue;
                const float from = top + static_cast<float>(row) * kHalf - kLift;
                const bool leftIsHigh = a == Level::High;
                if (const auto* sheet = sheetAt(leftIsHigh ? x : x + 1, y + row, true)) {
                    texturedRect(leftIsHigh ? middle - kBank : middle, from, kBank, kHalf, *sheet,
                                 leftIsHigh ? kBlock - kBank : 0.0f, alongBlock(from + kArtTile), kBank, kHalf);
                }
            }
        });
        eachSquare([&](const int x, const int y, const Level* levels, const float left, const float top) {
            for (const bool isLeft : {true, false}) {
                const int own = isLeft ? 0 : 1, other = 1 - own;
                const Level above = levels[own], below = levels[own + 2];
                if (above == Level::Ramp || below == Level::Ramp || above == below) continue;
                const Half half {above == Level::High, below == Level::High, isHigh(levels[other], above, levels[other + 2]),
                                 isHigh(levels[other + 2], below, levels[other])};
                const auto* sheet = sheetAt(isLeft ? x : x + 1, half.top ? y : y + 1, !half.top);
                if (!sheet) continue;
                eachColumn(half, isLeft, [&](const float at, const float width, const float edge) {
                    const float start = left + at, line = top + edge - kLift;
                    if (half.top) {
                        solidRect(start, line + kFace, width, 8.0f, kShade);
                        texturedRect(start, line, width, kFace, *sheet, std::fmod(start, kSheet), 0.0f, width, kFace);
                    } else {
                        texturedRect(start, line, width, kBank, *sheet, alongBlock(start), 0.0f, width, kBank);
                    }
                });
            }
        });
    }
}
