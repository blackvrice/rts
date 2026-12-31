#include "platform/interforyta/SceneRenderer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <string_view>

#include <graphoryta/Shader.hpp>

#include "core/data/DataRegistry.hpp"
#include "core/render/RenderCommand.hpp"
#include "platform/interforyta/GpuContext.hpp"

namespace rts::platform::interforyta {
    namespace {
        constexpr int kWorldTileSize = 64;
        // Fallbacks used only when data/animations.json lacks "world.ground" / "world.tileset" / "world.water".
        constexpr const char* kWorldGroundPath = "../../art/terrain/ground.png";
        constexpr const char* kWorldTilesetPath = "../../art/terrain/grass_block.png";
        constexpr const char* kWorldWaterPath = "../../art/terrain/water.png";
        // Graphoryta gives each command list 256 descriptors and every texture switch
        // uses one, so a frame with more switches is split over several lists.
        constexpr int kMaxBindsPerList = 250;

        constexpr std::string_view kShader = R"(
struct VertexInput { float2 position : POSITION; float2 uv : TEXCOORD; float4 color : COLOR; };
struct VertexOutput { float4 position : SV_Position; float2 uv : TEXCOORD; float4 color : COLOR; };
Texture2D image : register(t0);
SamplerState nearest : register(s0);
VertexOutput VS(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position, 0.0, 1.0);
    output.uv = input.uv;
    output.color = input.color;
    return output;
}
// Dots that are not a whole number of pixels wide would come out uneven. Here only the pixel on the border of two
// dots mixes them, by how much of it each covers, and the rest stays as sharp as with `nearest`. The colours are
// weighed by their alpha, or the black of empty dots would darken the outline.
float4 enlarged(float2 uv, float2 perPixel) {
    float2 size;
    image.GetDimensions(size.x, size.y);
    float2 at = uv * size;
    float2 border = floor(at + 0.5);
    float2 share = clamp((at - border) / max(perPixel * size, 0.0001), -0.5, 0.5) + 0.5;
    int2 first = int2(border) - 1, last = int2(size) - 1;
    float4 sum = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        int2 side = int2(i % 2, i / 2);
        float2 weights = lerp(1.0 - share, share, float2(side));
        float4 texel = image.Load(int3(clamp(first + side, 0, last), 0));
        sum += float4(texel.rgb * texel.a, texel.a) * weights.x * weights.y;
    }
    return sum.a > 0.0 ? float4(sum.rgb / sum.a, sum.a) : float4(0.0, 0.0, 0.0, 0.0);
}
float4 PS(VertexOutput input) : SV_Target0 {
    float2 perPixel = fwidth(input.uv);
    // A negative v stands for -1 - v: the shape of the picture in one colour.
    if (input.uv.x >= 0.0 && input.uv.y < 0.0) {
        float shape = image.SampleLevel(nearest, float2(input.uv.x, -1.0 - input.uv.y), 0.0).a;
        return float4(input.color.rgb, input.color.a * shape);
    }
    if (input.uv.x >= 2.0) return enlarged(float2(input.uv.x - 4.0, input.uv.y), perPixel) * input.color;
    return input.uv.x < 0.0 ? input.color : image.SampleLevel(nearest, input.uv, 0.0) * input.color;
}
)";

        constexpr std::uint32_t pack(const std::uint32_t r, const std::uint32_t g, const std::uint32_t b,
                                     const std::uint32_t a) {
            return r | (g << 8) | (b << 16) | (a << 24);
        }

        // DrawRect/DrawFog use 0xRRGGBBAA, DrawCircle uses 0xAARRGGBB.
        constexpr std::uint32_t fromRgba(const std::uint32_t c) {
            return pack(c >> 24, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
        }
        constexpr std::uint32_t fromArgb(const std::uint32_t c) {
            return pack((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, c >> 24);
        }

        // One axis of a grass cell cut from the tileset: `offset` into the cell and `source` into
        // the sheet, both in art pixels.
        struct GrassSpan {
            float offset;
            float source;
            float length;
        };
        struct GrassSpans {
            std::array<GrassSpan, 2> items;
            std::size_t count;
        };

        // The tileset starts with a 3x3 tile block of grass whose outer tiles carry the outline.
        // A cell with water before (left/above) or after it takes that end of the block; map cells
        // smaller than an art tile take only the outermost pixels. `size` is the cell in art pixels.
        GrassSpans grassSpans(const bool waterBefore, const bool waterAfter, const int cell, const float size) {
            constexpr float kTile = static_cast<float>(kWorldTileSize), kBlock = kTile * 3.0f;
            if (waterBefore && waterAfter) {
                const float half = size * 0.5f;
                return {{{{0.0f, 0.0f, half}, {half, kBlock - half, half}}}, 2};
            }
            if (waterBefore) return {{{{0.0f, 0.0f, size}}}, 1};
            if (waterAfter) return {{{{0.0f, kBlock - size, size}}}, 1};
            // No water along this axis: walk through the middle tile so neighbouring cells differ.
            const int cellsPerTile = std::max(1, static_cast<int>(kTile / size));
            return {{{{0.0f, kTile + static_cast<float>(cell % cellsPerTile) * size, size}}}, 1};
        }

        graphoryta::GraphicsPipelineDesc pipelineDescription() {
            using namespace graphoryta;
            GraphicsPipelineDesc desc;
            desc.vertex = require(compileHlsl(kShader, "VS", ShaderStage::Vertex), "Compile world vertex shader");
            desc.fragment = require(compileHlsl(kShader, "PS", ShaderStage::Fragment), "Compile world pixel shader");
            desc.vertexLayout.buffers = {{0, 20, VertexInputRate::Vertex}};
            desc.vertexLayout.attributes = {
                {"POSITION", 0, VertexFormat::Float2, 0, 0},
                {"TEXCOORD", 0, VertexFormat::Float2, 0, 8},
                {"COLOR", 0, VertexFormat::UNorm8x4, 0, 16},
            };
            desc.bindingLayout.entries = {{BindingType::Texture2D, 0, 1, 0, ShaderVisibility::Fragment}};
            StaticSampler nearest;
            nearest.filter = SamplerFilter::Point;
            nearest.mipFilter = SamplerMipFilter::Nearest;
            desc.bindingLayout.samplers = {nearest};
            return desc;
        }

        graphoryta::BlendState blend(const graphoryta::BlendFactor source, const graphoryta::BlendFactor destination,
                                     const graphoryta::BlendFactor sourceAlpha) {
            graphoryta::ColorBlendAttachment attachment;
            attachment.enabled = true;
            attachment.srcColor = source;
            attachment.dstColor = destination;
            attachment.srcAlpha = sourceAlpha;
            attachment.dstAlpha = graphoryta::BlendFactor::InvSrcAlpha;
            return {false, {attachment}};
        }
    }

    SceneRenderer::SceneRenderer(GpuContext& gpu, TextureStore& textures)
        : m_gpu(gpu), m_textures(textures) {
        static_assert(sizeof(Vertex) == 20);
        using graphoryta::BlendFactor;
        auto desc = pipelineDescription();
        desc.blendState = blend(BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha, BlendFactor::One);
        m_alphaPipeline = require(gpu.device().createGraphicsPipeline(desc), "Create world pipeline");
        // Fog reveal: scales what is already there by (1 - source alpha).
        desc.blendState = blend(BlendFactor::Zero, BlendFactor::InvSrcAlpha, BlendFactor::Zero);
        m_erasePipeline = require(gpu.device().createGraphicsPipeline(desc), "Create fog reveal pipeline");
    }

    void SceneRenderer::createTargets(const int width, const int height) {
        if (m_world) {
            require(m_gpu.device().queue().waitIdle(), "Wait before resizing world target");
            require(m_gpu.ui().unregisterExternalImage(m_worldImage), "Release world image");
            require(m_gpu.ui().unregisterExternalImage(m_fogImage), "Release fog image");
        }
        graphoryta::TextureDesc desc;
        desc.width = static_cast<std::uint32_t>(width);
        desc.height = static_cast<std::uint32_t>(height);
        desc.renderTarget = true;
        m_world = require(m_gpu.device().createTexture(desc), "Create world target");
        m_fog = require(m_gpu.device().createTexture(desc), "Create fog target");
        m_worldImage = require(m_gpu.ui().registerExternalImage(m_world), "Register world image");
        m_fogImage = require(m_gpu.ui().registerExternalImage(m_fog), "Register fog image");
        m_width = width;
        m_height = height;
    }

    void SceneRenderer::begin(const int width, const int height, const core::model::Vector2D& camera) {
        if (width != m_width || height != m_height) {
            createTargets(width, height);
        }
        m_origin = camera;
        m_vertices.clear();
        m_batches.clear();
        m_hasFog = false;
        m_pass = Pass::World;
        m_blend = Blend::Alpha;
    }

    SceneRenderer::Vertex SceneRenderer::vertex(const float x, const float y, const Color color,
                                                const float u, const float v) const {
        // Target pixels (origin top-left, y down) to clip space (-1..1, y up).
        return {(x - m_origin.x) * 2.0f / static_cast<float>(m_width) - 1.0f,
                1.0f - (y - m_origin.y) * 2.0f / static_cast<float>(m_height), u, v, color};
    }

    void SceneRenderer::triangle(const Vertex& a, const Vertex& b, const Vertex& c,
                                 const graphoryta::TexturePtr* texture) {
        // Solid shapes ignore the bound texture, so they can join any neighbouring batch.
        const bool joins = !m_batches.empty() && m_batches.back().pass == m_pass && m_batches.back().blend == m_blend &&
            (!texture || !m_batches.back().texture || m_batches.back().texture == texture);
        if (!joins) {
            m_batches.push_back({m_pass, m_blend, texture, static_cast<std::uint32_t>(m_vertices.size()), 0});
        }
        auto& batch = m_batches.back();
        if (texture) {
            batch.texture = texture;
        }
        m_vertices.insert(m_vertices.end(), {a, b, c});
        batch.count += 3;
    }

    void SceneRenderer::solidRect(const float x, const float y, const float w, const float h, const Color color) {
        if ((color >> 24) == 0 || w <= 0.0f || h <= 0.0f) {
            return;
        }
        const auto a = vertex(x, y, color), b = vertex(x + w, y, color);
        const auto c = vertex(x + w, y + h, color), d = vertex(x, y + h, color);
        triangle(a, b, c);
        triangle(a, c, d);
    }

    void SceneRenderer::ring(const float cx, const float cy, const float inner, const float outer,
                             const Color innerColor, const Color outerColor, const int segments) {
        const auto at = [&](const float radius, const int i, const Color color) {
            const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(segments);
            return vertex(cx + radius * std::cos(angle), cy + radius * std::sin(angle), color);
        };
        for (int i = 0; i < segments; ++i) {
            const auto a = at(outer, i, outerColor), b = at(outer, i + 1, outerColor);
            if (inner <= 0.0f) {
                triangle(vertex(cx, cy, innerColor), a, b);
                continue;
            }
            const auto c = at(inner, i, innerColor), d = at(inner, i + 1, innerColor);
            triangle(c, a, b);
            triangle(c, b, d);
        }
    }

    void SceneRenderer::texturedRect(const float x, const float y, const float w, const float h,
                                     const TextureAsset& texture, const float sourceX, const float sourceY,
                                     const float sourceW, const float sourceH) {
        constexpr Color kWhite = pack(255, 255, 255, 255);
        const auto textureW = static_cast<float>(texture.width), textureH = static_cast<float>(texture.height);
        const float u0 = sourceX / textureW, u1 = (sourceX + sourceW) / textureW;
        const float v0 = sourceY / textureH, v1 = (sourceY + sourceH) / textureH;
        const auto a = vertex(x, y, kWhite, u0, v0), b = vertex(x + w, y, kWhite, u1, v0);
        const auto c = vertex(x + w, y + h, kWhite, u1, v1), d = vertex(x, y + h, kWhite, u0, v1);
        triangle(a, b, c, &texture.gpu);
        triangle(a, c, d, &texture.gpu);
    }

    void SceneRenderer::repeatTexture(const float left, const float top, const float right, const float bottom,
                                      const TextureAsset& texture) {
        const auto w = static_cast<float>(texture.width), h = static_cast<float>(texture.height);
        for (float y = top; y < bottom;) {
            const float tileY = std::floor(y / h) * h, endY = std::min(bottom, tileY + h);
            for (float x = left; x < right;) {
                const float tileX = std::floor(x / w) * w, endX = std::min(right, tileX + w);
                texturedRect(x, y, endX - x, endY - y, texture, x - tileX, y - tileY, endX - x, endY - y);
                x = endX;
            }
            y = endY;
        }
    }

    TextureAsset* SceneRenderer::worldTexture(const char* key, const char* fallbackPath) {
        const auto* clip = core::data::DataRegistry::global().sprite(key);
        return m_textures.load(clip && !clip->texture.empty() ? clip->texture : fallbackPath);
    }

    void SceneRenderer::gridLines(const float left, const float top, const float right, const float bottom) {
        // 디버그용 격자선. 맵 타일이 아니라 64px 그림 타일의 경계다.
        constexpr float kTile = static_cast<float>(kWorldTileSize);
        constexpr Color kLine = pack(28, 43, 36, 96);
        for (float x = std::ceil(left / kTile) * kTile; x < right; x += kTile) {
            solidRect(x, top, 1.0f, bottom - top, kLine);
        }
        for (float y = std::ceil(top / kTile) * kTile; y < bottom; y += kTile) {
            solidRect(left, y, right - left, 1.0f, kLine);
        }
    }

    void SceneRenderer::drawTileGrid() {
        const float left = m_origin.x, top = m_origin.y;
        const float right = left + static_cast<float>(m_width), bottom = top + static_cast<float>(m_height);
        if (const TextureAsset* ground = worldTexture("world.ground", kWorldGroundPath)) {
            repeatTexture(left, top, right, bottom, *ground);
        }
        gridLines(left, top, right, bottom);
    }

    template<typename Lies>
    void SceneRenderer::layTheme(const core::render::TerrainGrid& grid, const std::size_t theme, const int row,
                                 const TextureAsset* picture, const CellRange& cells, const Lies& lies) {
        const auto& themes = core::data::DataRegistry::global().themes();
        const float tile = grid.tileSize;
        const auto isHere = [&](const int x, const int y) { return grid.themeAt(x, y) == theme && lies(x, y); };
        if (picture) {
            for (int y = cells.top; y < cells.bottom; ++y) {
                for (int x = cells.left; x < cells.right; ++x) {
                    const int start = x;
                    while (x < cells.right && isHere(x, y)) {
                        ++x;
                    }
                    if (x > start) {
                        repeatTexture(static_cast<float>(start) * tile, static_cast<float>(y) * tile,
                                      static_cast<float>(x) * tile, static_cast<float>(y + 1) * tile, *picture);
                    }
                }
            }
        }

        const TextureAsset* edges = themes[theme].edges.empty() ? nullptr : m_textures.load(themes[theme].edges);
        if (!edges) {
            return;
        }
        // The sheet has one picture of kSheet for every side and corner of a cell of kArtCell. A larger cell takes
        // several along its border. Each piece comes from its own place in the world, as the ground does.
        constexpr float kArtCell = 16.0f, kSheet = 128.0f;
        const int pieces = std::max(1, static_cast<int>(std::lround(tile / kArtCell)));
        for (int y = cells.top; y < cells.bottom; ++y) {
            for (int x = cells.left; x < cells.right; ++x) {
                if (grid.themeAt(x, y) >= theme || !lies(x, y)) {
                    continue;
                }
                const auto piece = [&](const int side, const int column, const int line) {
                    const float left = static_cast<float>(x) * tile + static_cast<float>(column) * kArtCell;
                    const float top = static_cast<float>(y) * tile + static_cast<float>(line) * kArtCell;
                    texturedRect(left, top, kArtCell, kArtCell, *edges,
                                 static_cast<float>(side) * kSheet + std::fmod(left, kSheet),
                                 static_cast<float>(row) * kSheet + std::fmod(top, kSheet), kArtCell, kArtCell);
                };
                const int last = pieces - 1;
                const bool above = isHere(x, y - 1), below = isHere(x, y + 1), before = isHere(x - 1, y), after = isHere(x + 1, y);
                for (int i = 0; i < pieces; ++i) {
                    if (above) piece(0, i, 0);
                    if (below) piece(1, i, last);
                    if (before) piece(2, 0, i);
                    if (after) piece(3, last, i);
                }
                if (!above && !before && isHere(x - 1, y - 1)) piece(4, 0, 0);
                if (!above && !after && isHere(x + 1, y - 1)) piece(5, last, 0);
                if (!below && !before && isHere(x - 1, y + 1)) piece(6, 0, last);
                if (!below && !after && isHere(x + 1, y + 1)) piece(7, last, last);
            }
        }
    }

    void SceneRenderer::draw(const core::render::DrawTerrain& terrain) {
        if (!terrain.grid || terrain.grid->tileSize <= 0.0f) {
            return;
        }
        const auto& grid = *terrain.grid;
        // Map cells are 16, 32 or 64 world units while the art is made of 64px tiles, so
        // everything here is laid out by map cell and only cuts its pixels from the art tiles.
        const float tile = grid.tileSize;
        const int minX = std::max(0, static_cast<int>(std::floor(m_origin.x / tile)));
        const int minY = std::max(0, static_cast<int>(std::floor(m_origin.y / tile)));
        const int endX = std::min(grid.width,
            static_cast<int>(std::ceil((m_origin.x + static_cast<float>(m_width)) / tile)));
        const int endY = std::min(grid.height,
            static_cast<int>(std::ceil((m_origin.y + static_cast<float>(m_height)) / tile)));

        const TextureAsset* water = worldTexture("world.water", kWorldWaterPath);
        const TextureAsset* tileset = worldTexture("world.tileset", kWorldTilesetPath);
        const auto& themes = core::data::DataRegistry::global().themes();
        const auto themeAt = [&](const int x, const int y) {
            return std::min<std::size_t>(grid.themeAt(x, y), themes.size() - 1);
        };
        if (!grid.ground.empty()) {
            const auto anywhere = [](int, int) { return true; };
            for (std::size_t theme = 1; theme < themes.size(); ++theme) {
                layTheme(grid, theme, 0, m_textures.load(themes[theme].ground), { minX, minY, endX, endY }, anywhere);
            }
            // The ground covered the grid of drawTileGrid().
            for (int y = minY; y < endY; ++y) {
                for (int x = minX; x < endX; ++x) {
                    if (themeAt(x, y) == 0) continue;
                    const float left = static_cast<float>(x) * tile, top = static_cast<float>(y) * tile;
                    gridLines(left, top, left + tile, top + tile);
                }
            }
        }
        const auto isShore = [&](const int x, const int y) {
            return !grid.isBlocked(x, y) && (grid.isBlocked(x - 1, y) || grid.isBlocked(x + 1, y) ||
                                             grid.isBlocked(x, y - 1) || grid.isBlocked(x, y + 1));
        };

        // The grass outline has gaps, so there is water under the shore cells as well.
        const auto isWet = [&](const int x, const int y) {
            return grid.isBlocked(x, y) || (tileset && isShore(x, y));
        };
        for (int y = minY; y < endY; ++y) {
            for (int x = minX; x < endX; ++x) {
                const int start = x;
                while (x < endX && isWet(x, y)) {
                    ++x;
                }
                if (x == start) {
                    continue;
                }
                const float left = static_cast<float>(start) * tile, top = static_cast<float>(y) * tile;
                const float right = static_cast<float>(x) * tile;
                if (water) {
                    repeatTexture(left, top, right, top + tile, *water);
                } else {
                    solidRect(left, top, right - left, tile, pack(71, 171, 169, 255));
                }
            }
        }
        if (!grid.ground.empty()) {
            for (std::size_t theme = 1; theme < themes.size(); ++theme) {
                layTheme(grid, theme, 1, m_textures.load(themes[theme].liquid), { minX, minY, endX, endY }, isWet);
            }
        }
        if (tile <= kLargestSlantedCell) {
            drawShores(grid, {minX, minY, endX, endY});
            drawCliffs(grid, {minX, minY, endX, endY});
            return;
        }
        if (!tileset) {
            return;
        }

        const float size = std::min(tile, static_cast<float>(kWorldTileSize));
        const float scale = tile / size;
        for (int y = minY; y < endY; ++y) {
            for (int x = minX; x < endX; ++x) {
                if (grid.isBlocked(x, y)) {
                    continue;
                }
                const float left = static_cast<float>(x) * tile, top = static_cast<float>(y) * tile;
                const std::size_t theme = themeAt(x, y);
                const TextureAsset* own = theme == 0 ? tileset : m_textures.load(themes[theme].shore);
                if (!own) {
                    continue;
                }
                if (!isShore(x, y)) {
                    // Water that touches only a corner: the 2x2 tiles right of the grass block carry
                    // a piece of the bank in each corner, which joins the banks of the two neighbours.
                    constexpr float kBlock = kWorldTileSize * 3.0f, kCorners = kWorldTileSize * 2.0f;
                    for (const int dy : {-1, 1}) {
                        for (const int dx : {-1, 1}) {
                            if (grid.isBlocked(x + dx, y + dy)) {
                                texturedRect(left, top, tile, tile, *own,
                                             kBlock + (dx < 0 ? 0.0f : kCorners - size),
                                             dy < 0 ? 0.0f : kCorners - size, size, size);
                            }
                        }
                    }
                    continue;
                }
                const auto columns = grassSpans(grid.isBlocked(x - 1, y), grid.isBlocked(x + 1, y), x, size);
                const auto rows = grassSpans(grid.isBlocked(x, y - 1), grid.isBlocked(x, y + 1), y, size);
                for (std::size_t r = 0; r < rows.count; ++r) {
                    const auto& row = rows.items[r];
                    for (std::size_t c = 0; c < columns.count; ++c) {
                        const auto& column = columns.items[c];
                        texturedRect(left + column.offset * scale, top + row.offset * scale,
                                     column.length * scale, row.length * scale,
                                     *own, column.source, row.source, column.length, row.length);
                    }
                }
                // The new grass covered the grid here.
                gridLines(left, top, left + tile, top + tile);
            }
        }
    }

    void SceneRenderer::draw(const core::render::DrawRect& r) {
        const float x = r.rect.left(), y = r.rect.top(), w = r.rect.width(), h = r.rect.height();
        solidRect(x, y, w, h, fromRgba(r.color));
        // The 1px outline lies outside the rect.
        const Color border = fromRgba(r.border_color);
        solidRect(x - 1.0f, y - 1.0f, w + 2.0f, 1.0f, border);
        solidRect(x - 1.0f, y + h, w + 2.0f, 1.0f, border);
        solidRect(x - 1.0f, y, 1.0f, h, border);
        solidRect(x + w, y, 1.0f, h, border);
    }

    void SceneRenderer::draw(const core::render::DrawCircle& c) {
        if (c.radius <= 0.0f) {
            return;
        }
        constexpr int kSegments = 48;
        if (const Color fill = fromArgb(c.color); (fill >> 24) != 0) {
            ring(c.cx, c.cy, 0.0f, c.radius, fill, fill, kSegments);
        }
        if (const Color border = fromArgb(c.border_color); (border >> 24) != 0) {
            ring(c.cx, c.cy, c.radius, c.radius + 1.0f, border, border, kSegments);
        }
    }

    void SceneRenderer::draw(const core::render::DrawDashedLine& line) {
        constexpr float kDash = 12.0f, kGap = 8.0f;
        const auto way = line.to - line.from;
        const float length = std::hypot(way.x, way.y);
        if (length <= 0.0f || line.width <= 0.0f) {
            return;
        }
        const core::model::Vector2D along{way.x / length, way.y / length};
        const core::model::Vector2D side{-along.y * line.width * 0.5f, along.x * line.width * 0.5f};
        const Color color = fromRgba(line.color);
        for (float start = 0.0f; start < length; start += kDash + kGap) {
            const float end = std::min(start + kDash, length);
            const float x0 = line.from.x + along.x * start, y0 = line.from.y + along.y * start;
            const float x1 = line.from.x + along.x * end, y1 = line.from.y + along.y * end;
            const auto a = vertex(x0 + side.x, y0 + side.y, color), b = vertex(x1 + side.x, y1 + side.y, color);
            const auto c = vertex(x1 - side.x, y1 - side.y, color), d = vertex(x0 - side.x, y0 - side.y, color);
            triangle(a, b, c);
            triangle(a, c, d);
        }
    }

    void SceneRenderer::draw(const core::render::DrawShadow& shadow) {
        // Color and flatness of the shadows in the Tiny Swords sheets, in steps as large as the
        // doubled pixels of our own art. Rows do not overlap, so the shade is even.
        constexpr Color kShade = pack(15, 18, 26, 79);
        constexpr float kFlatness = 0.4f, kStep = 2.0f;
        const float middle = shadow.width * 0.5f;
        const int half = static_cast<int>(std::lround(middle * kFlatness / kStep));
        for (int row = -half; row < half; ++row) {
            const float height = (static_cast<float>(row) + 0.5f) / static_cast<float>(half);
            const float reach = std::round(middle * std::sqrt(1.0f - height * height) / kStep) * kStep;
            solidRect(shadow.feet.x - reach, shadow.feet.y + static_cast<float>(row) * kStep,
                      reach * 2.0f, kStep, kShade);
        }
    }

    void SceneRenderer::draw(const core::render::DrawFlag& flag) {
        constexpr float kPole = 46.0f, kClothWidth = 28.0f, kClothHeight = 20.0f;
        constexpr Color kOutline = pack(28, 24, 32, 255), kWood = pack(196, 154, 98, 255);
        const float x = flag.foot.x, y = flag.foot.y, top = y - kPole;
        const auto pennant = [&](const float grow, const Color color) {
            triangle(vertex(x + 1.0f, top + 2.0f - grow, color),
                     vertex(x + 1.0f + kClothWidth + grow * 2.0f, top + 2.0f + kClothHeight * 0.5f, color),
                     vertex(x + 1.0f, top + 2.0f + kClothHeight + grow, color));
        };
        ring(x, y, 0.0f, 7.0f, pack(0, 0, 0, 110), pack(0, 0, 0, 0), 16);  // shadow at its foot
        pennant(2.0f, kOutline);
        pennant(0.0f, fromRgba(flag.color));
        solidRect(x - 3.0f, top - 2.0f, 6.0f, kPole + 3.0f, kOutline);
        solidRect(x - 1.0f, top, 2.0f, kPole, kWood);
    }

    void SceneRenderer::advanceAnimation(const float speed) {
        const auto now = std::chrono::steady_clock::now();
        if (m_lastFrameAt != std::chrono::steady_clock::time_point{}) {
            m_animationSeconds += std::chrono::duration<double>(now - m_lastFrameAt).count() * speed;
        }
        m_lastFrameAt = now;
    }

    SourceRect SceneRenderer::currentFrame(TextureAsset& texture, const core::render::DrawSprite& sprite) const {
        SourceRect source{0, 0, texture.width, texture.height};
        if (sprite.sourceW > 0 && sprite.sourceH > 0) {
            // Tiny Swords sheets are one horizontal row of equally sized frames.
            const int available = std::max(1, (texture.width - sprite.sourceX) / sprite.sourceW);
            const int frames = std::clamp(sprite.frameCount, 1, available);
            const int frame = sprite.frame >= 0 ? std::min(sprite.frame, frames - 1)
                : sprite.framesPerSecond > 0.0f
                    ? static_cast<int>(std::floor((m_animationSeconds + sprite.clockOffset) * sprite.framesPerSecond)) % frames
                    : 0;
            source = {sprite.sourceX + frame * sprite.sourceW, sprite.sourceY, sprite.sourceW, sprite.sourceH};
        }
        return sprite.trimTransparent ? TextureStore::trim(texture, source) : source;
    }

    SourceRect SceneRenderer::currentFigure(TextureAsset& texture, const core::render::DrawSprite& sprite) const {
        const SourceRect cell = currentFrame(texture, sprite);
        if (sprite.trimTransparent || sprite.sourceW <= 0 || sprite.sourceH <= 0) {
            return cell;
        }
        int left = cell.w, top = cell.h, right = 0, bottom = 0;
        for (int x = sprite.sourceX, i = 0; i < sprite.frameCount && x + cell.w <= texture.width; ++i, x += cell.w) {
            const SourceRect drawn = TextureStore::trim(texture, {x, cell.y, cell.w, cell.h});
            left = std::min(left, drawn.x - x);
            top = std::min(top, drawn.y - cell.y);
            right = std::max(right, drawn.x - x + drawn.w);
            bottom = std::max(bottom, drawn.y - cell.y + drawn.h);
        }
        return right > left && bottom > top ? SourceRect{cell.x + left, cell.y + top, right - left, bottom - top} : cell;
    }

    void SceneRenderer::draw(const core::render::DrawSprite& r) {
        TextureAsset* texture = m_textures.load(r.texturePath);
        if (!texture || r.w <= 0.0f || r.h <= 0.0f) {
            return;
        }
        const SourceRect source = currentFrame(*texture, r);
        if (source.w <= 0 || source.h <= 0) {
            return;
        }

        float x = r.x, y = r.y, w = r.w, h = r.h;
        if (r.trimTransparent) {
            // Trimmed unit frames stay bottom-centered so the model position can remain at the feet.
            const float scale = std::min(r.w / static_cast<float>(source.w), r.h / static_cast<float>(source.h));
            w = static_cast<float>(source.w) * scale;
            h = static_cast<float>(source.h) * scale;
            x = r.x + (r.w - w) * 0.5f;
            y = r.y + (r.h - h) * (r.centered ? 0.5f : 1.0f);
        }

        float u0 = static_cast<float>(source.x) / static_cast<float>(texture->width);
        float u1 = static_cast<float>(source.x + source.w) / static_cast<float>(texture->width);
        const float v0 = static_cast<float>(source.y) / static_cast<float>(texture->height);
        const float v1 = static_cast<float>(source.y + source.h) / static_cast<float>(texture->height);
        // Rotated sprites (projectiles) encode their direction in the angle and are never mirrored.
        if (r.flipX && r.rotation == 0.0f) {
            std::swap(u0, u1);
        }

        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        // Out of view, whatever its rotation.
        const float reach = w + h;
        if (cx + reach < m_origin.x || cx - reach > m_origin.x + static_cast<float>(m_width) ||
            cy + reach < m_origin.y || cy - reach > m_origin.y + static_cast<float>(m_height)) {
            return;
        }
        // See the shader: 4 is added to u of a picture whose dots are not a whole number of pixels wide.
        const float dot = w / static_cast<float>(source.w);
        if (dot > 1.0f && std::abs(dot - std::round(dot)) > 0.01f && r.role != core::render::SpriteRole::Unit) {
            u0 += 4.0f;
            u1 += 4.0f;
        }
        const float angle = r.rotation * std::numbers::pi_v<float> / 180.0f;
        const float cosA = std::cos(angle), sinA = std::sin(angle);
        const auto quad = [&](const Color color, const float top, const float bottom) {
            const auto corner = [&](const float px, const float py, const float u, const float v) {
                const float dx = px - cx, dy = py - cy;
                return r.rotation == 0.0f
                    ? vertex(px, py, color, u, v)
                    : vertex(cx + dx * cosA - dy * sinA, cy + dx * sinA + dy * cosA, color, u, v);
            };
            const auto a = corner(x, y, u0, top), b = corner(x + w, y, u1, top);
            const auto c = corner(x + w, y + h, u1, bottom), d = corner(x, y + h, u0, bottom);
            triangle(a, b, c, &texture->gpu);
            triangle(a, c, d, &texture->gpu);
        };
        quad(pack(255, 255, 255, static_cast<std::uint32_t>(std::clamp(r.opacity, 0.0f, 1.0f) * 255.0f)), v0, v1);
        if (r.whiteness > 0.0f) {
            // The colour can only darken a picture, so the white lies over it (see the shader).
            const auto alpha = static_cast<std::uint32_t>(std::min(r.whiteness, 1.0f) * 255.0f);
            if (u0 >= 2.0f) {
                u0 -= 4.0f;
                u1 -= 4.0f;
            }
            quad(pack(255, 255, 255, alpha), -1.0f - v0, -1.0f - v1);
        }
    }

    bool SceneRenderer::draw(const core::render::DrawFog& fog) {
        if (fog.tileSize <= 0.0f || fog.fogW <= 0 || fog.fogH <= 0 ||
            fog.states.size() < static_cast<std::size_t>(fog.fogW) * static_cast<std::size_t>(fog.fogH)) {
            return false;
        }

        // The mask is built in its own target first: overlapping vision circles must erase
        // the shroud, never the world underneath it.
        m_hasFog = true;
        m_pass = Pass::Fog;

        // Shroud memory layer (tile resolution): unexplored = dark, everything seen
        // before = dim. Only camera-visible tiles are emitted, merged into row runs.
        const float tile = fog.tileSize;
        const int minX = std::max(0, static_cast<int>(std::floor(m_origin.x / tile)));
        const int minY = std::max(0, static_cast<int>(std::floor(m_origin.y / tile)));
        const int maxX = std::min(fog.fogW - 1,
            static_cast<int>(std::ceil((m_origin.x + static_cast<float>(m_width)) / tile)));
        const int maxY = std::min(fog.fogH - 1,
            static_cast<int>(std::ceil((m_origin.y + static_cast<float>(m_height)) / tile)));
        // FogOfWar::State: Unexplored = 0, Explored = 1, Visible = 2.
        const auto unexplored = [&](const int x, const int y) {
            return fog.states[static_cast<std::size_t>(y) * fog.fogW + x] == 0;
        };
        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX;) {
                const bool dark = unexplored(x, y);
                int end = x + 1;
                while (end <= maxX && unexplored(end, y) == dark) {
                    ++end;
                }
                solidRect(static_cast<float>(x) * tile, static_cast<float>(y) * tile,
                          static_cast<float>(end - x) * tile, tile,
                          fromRgba(dark ? fog.unexploredColor : fog.exploredColor));
                x = end;
            }
        }

        // Punch the visible circles out: fully clear up to the core radius, then a
        // feather to the rim, so the boundary is smooth instead of tile-blocky.
        constexpr int kSegments = 48;
        constexpr float kCoreFraction = 0.78f;
        constexpr Color kOpaque = pack(255, 255, 255, 255), kClear = pack(255, 255, 255, 0);
        const auto clearCircles = [&](const bool looksUp) {
            m_blend = Blend::Erase;
            for (const auto& source : fog.sources) {
                if (source.radius <= 0.0f || source.looksUp != looksUp) {
                    continue;
                }
                const float core = source.radius * kCoreFraction;
                ring(source.cx, source.cy, 0.0f, core, kOpaque, kOpaque, kSegments);
                ring(source.cx, source.cy, core, source.radius, kOpaque, kClear, kSegments);
            }
        };

        // Those below clear their circles first. High ground gets its shroud back, up to the rock, which is seen from
        // below. Then it is the turn of those who see up there.
        clearCircles(false);
        if (fog.terrain && fog.terrain->levels.size() == fog.states.size()) {
            const auto shroudOf = [&](const int x, const int y) {
                const auto cell = static_cast<std::size_t>(y) * fog.fogW + x;
                if (fog.terrain->levels[cell] != core::map::Level::High || fog.terrain->isCliff(x, y)) return Color {0};
                return fromRgba(fog.states[cell] == 0 ? fog.unexploredColor : fog.exploredColor);
            };
            for (const auto pass : {Blend::Erase, Blend::Alpha}) {
                m_blend = pass;
                for (int y = minY; y <= maxY; ++y) {
                    for (int x = minX, end; x <= maxX; x = end) {
                        const Color shroud = shroudOf(x, y);
                        for (end = x + 1; end <= maxX && shroudOf(end, y) == shroud;) ++end;
                        if (shroud == 0) continue;
                        solidRect(static_cast<float>(x) * tile, static_cast<float>(y) * tile,
                                  static_cast<float>(end - x) * tile, tile, pass == Blend::Alpha ? shroud : kOpaque);
                    }
                }
            }
        }
        clearCircles(true);

        m_pass = Pass::World;
        m_blend = Blend::Alpha;
        return true;
    }

    void SceneRenderer::recordPass(Frame& frame, std::size_t& listIndex, const Pass pass,
                                   const graphoryta::TexturePtr& target) {
        using namespace graphoryta;
        auto& device = m_gpu.device();
        CommandList* commands = nullptr;
        const auto open = [&](const LoadOp load) {
            if (listIndex == frame.lists.size()) {
                frame.lists.push_back(require(device.createCommandList(), "Create world command list"));
            }
            commands = frame.lists[listIndex++].get();
            require(commands->begin(), "Begin world list");
            if (frame.vertices) {
                require(commands->transition(frame.vertices, ResourceState::VertexBuffer), "Prepare world vertices");
            }
            require(commands->transition(target, ResourceState::RenderTarget), "Prepare world target");
            RenderPassDesc description;
            description.colors.push_back({target, load, {0.0f, 0.0f, 0.0f, pass == Pass::World ? 1.0f : 0.0f}});
            require(commands->beginRenderPass(description), "Begin world pass");
        };
        // Graphoryta tracks resource states per submission, so each list is submitted
        // before the next one that uses the same target is recorded.
        const auto close = [&] {
            require(commands->endRenderPass(), "End world pass");
            require(commands->transition(target, ResourceState::ShaderRead), "Publish world target");
            require(commands->end(), "End world list");
            frame.fence = require(device.queue().submit(*commands), "Submit world list");
        };

        open(LoadOp::Clear);
        const PipelinePtr* pipeline = nullptr;
        const TexturePtr* texture = nullptr;
        int binds = 0;
        for (const auto& batch : m_batches) {
            if (batch.pass != pass) {
                continue;
            }
            if (binds == kMaxBindsPerList) {
                close();
                open(LoadOp::Load);
                pipeline = nullptr;
                binds = 0;
            }
            const auto* wantedPipeline = batch.blend == Blend::Alpha ? &m_alphaPipeline : &m_erasePipeline;
            // The layout needs some texture bound even when a batch has only solid shapes.
            const auto* wantedTexture = batch.texture ? batch.texture : &m_textures.solid();
            if (pipeline != wantedPipeline) {
                pipeline = wantedPipeline;
                texture = nullptr;  // changing the pipeline drops its bindings
                require(commands->setPipeline(*pipeline), "Set world pipeline");
                require(commands->bindVertexBuffer(0, frame.vertices, sizeof(Vertex)), "Bind world vertices");
            }
            if (texture != wantedTexture) {
                texture = wantedTexture;
                require(commands->bindResources({{{0, 0, *texture, {}}}, {}, {}, {}}), "Bind world texture");
                ++binds;
            }
            require(commands->draw(batch.count, 1, batch.first), "Draw world batch");
        }
        close();
    }

    void SceneRenderer::finish() {
        auto& device = m_gpu.device();
        Frame& frame = m_frames[m_frameIndex];
        m_frameIndex = (m_frameIndex + 1) % m_frames.size();
        if (frame.fence.value != 0) {
            require(device.queue().wait(frame.fence), "Wait for an earlier world frame");
        }

        const auto bytes = std::as_bytes(std::span(m_vertices));
        if (bytes.size() > frame.capacity) {
            frame.capacity = std::max<std::uint64_t>(bytes.size() * 2, 1u << 20);
            frame.vertices = require(
                device.createBuffer({frame.capacity, graphoryta::Memory::Upload}), "Create world vertex buffer");
        }
        if (!bytes.empty()) {
            require(frame.vertices->write(0, bytes), "Write world vertices");
        }

        std::size_t listIndex = 0;
        // Recorded even without batches: the pass also clears last frame's mask.
        if (m_hasFog) {
            recordPass(frame, listIndex, Pass::Fog, m_fog);
        }
        recordPass(frame, listIndex, Pass::World, m_world);
    }
}
