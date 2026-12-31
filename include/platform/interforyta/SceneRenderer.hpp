#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <graphics-ui/core/render.hpp>
#include <graphoryta/Device.hpp>

#include "core/model/Vector2D.hpp"
#include "platform/interforyta/TextureStore.hpp"

namespace rts::core::render {
    struct DrawCircle;
    struct DrawDashedLine;
    struct DrawFlag;
    struct DrawFog;
    struct DrawRect;
    struct DrawShadow;
    struct DrawSprite;
    struct DrawTerrain;
    struct TerrainGrid;
}

namespace rts::platform::interforyta {
    // Draws the game world into an offscreen texture that the UI pass then shows as
    // its background. Interforyta display lists cannot rotate or mirror images, draw
    // circles or use the fog's erase blend, so the world has its own quad batcher.
    class SceneRenderer {
    public:
        SceneRenderer(GpuContext& gpu, TextureStore& textures);

        // Starts a frame. World coordinates minus `camera` are target pixels.
        void begin(int width, int height, const core::model::Vector2D& camera);
        // Switches to untranslated target pixels for UI-layer sprites and circles. These end
        // up below labels and fog; no scene combines them today.
        void useScreenSpace() { m_origin = {}; }

        void drawTileGrid();
        // Water where the map is blocked, with a grass outline on the walkable cells around it.
        void draw(const core::render::DrawTerrain& terrain);
        void draw(const core::render::DrawRect& rect);
        void draw(const core::render::DrawCircle& circle);
        void draw(const core::render::DrawShadow& shadow);
        void draw(const core::render::DrawDashedLine& line);
        void draw(const core::render::DrawFlag& flag);
        void draw(const core::render::DrawSprite& sprite);
        // Builds the fog mask only; the caller lays fogMask() over the world and its labels.
        // Returns false when the command holds no usable fog data.
        bool draw(const core::render::DrawFog& fog);

        // Texture that holds the frame once finish() has been called.
        graphics_ui::core::ImageHandle target() const { return m_worldImage; }
        graphics_ui::core::ImageHandle fogMask() const { return m_fogImage; }
        void finish();

        // Once per frame. Animations stand still while the match does.
        void advanceAnimation(float speed);
        // Current animation frame of a sprite sheet, trimmed when the sprite asks for it.
        SourceRect currentFrame(TextureAsset& texture, const core::render::DrawSprite& sprite) const;
        // The current frame without the margin that every frame of an untrimmed sheet leaves free.
        // For the HUD portrait: the crop is the same in all frames, so the figure keeps its size.
        SourceRect currentFigure(TextureAsset& texture, const core::render::DrawSprite& sprite) const;

    private:
        using Color = std::uint32_t;  // bytes R, G, B, A in memory order

        struct Vertex {
            float x, y;  // clip space
            float u, v;  // u < 0 marks an untextured vertex
            Color color;
        };
        enum class Pass { Fog, World };
        enum class Blend { Alpha, Erase };
        struct Batch {
            Pass pass;
            Blend blend;
            const graphoryta::TexturePtr* texture;  // nullptr while only solid shapes were added
            std::uint32_t first;
            std::uint32_t count;
        };
        // Resources of one in-flight frame, reused after its fence completes.
        struct Frame {
            graphoryta::BufferPtr vertices;
            std::uint64_t capacity = 0;
            std::vector<std::unique_ptr<graphoryta::CommandList>> lists;
            graphoryta::Fence fence;
        };

        void createTargets(int width, int height);
        Vertex vertex(float x, float y, Color color, float u = -1.0f, float v = 0.0f) const;
        void triangle(const Vertex& a, const Vertex& b, const Vertex& c,
                      const graphoryta::TexturePtr* texture = nullptr);
        void solidRect(float x, float y, float w, float h, Color color);
        void gridLines(float left, float top, float right, float bottom);
        void texturedRect(float x, float y, float w, float h, const TextureAsset& texture,
                          float sourceX, float sourceY, float sourceW, float sourceH);
        // Fills a world rect with the whole image at its own size. The pattern starts at the
        // world origin, so separately filled neighbours line up.
        void repeatTexture(float left, float top, float right, float bottom, const TextureAsset& texture);
        TextureAsset* worldTexture(const char* key, const char* fallbackPath);
        struct CellRange {
            int left, top, right, bottom;  // the last two are one past the end
        };
        // Lays the land of one theme, or its liquid with `row` 1, over the cells where `lies` says so, and
        // its ragged edge over the cells of earlier themes next to it.
        template<typename Lies>
        void layTheme(const core::render::TerrainGrid& grid, std::size_t theme, int row, const TextureAsset* picture,
                      const CellRange& cells, const Lies& lies);
        // On maps with cells up to this size, banks and cliffs slant where the cells go down like stairs.
        static constexpr float kLargestSlantedCell = 32.0f;
        void drawShores(const core::render::TerrainGrid& grid, const CellRange& cells);
        void drawCliffs(const core::render::TerrainGrid& grid, const CellRange& cells);
        void ring(float cx, float cy, float inner, float outer, Color innerColor, Color outerColor, int segments);
        void recordPass(Frame& frame, std::size_t& listIndex, Pass pass, const graphoryta::TexturePtr& target);

        GpuContext& m_gpu;
        TextureStore& m_textures;
        graphoryta::PipelinePtr m_alphaPipeline;
        graphoryta::PipelinePtr m_erasePipeline;
        graphoryta::TexturePtr m_world;
        graphoryta::TexturePtr m_fog;
        graphics_ui::core::ImageHandle m_worldImage;
        graphics_ui::core::ImageHandle m_fogImage;
        int m_width = 0;
        int m_height = 0;
        core::model::Vector2D m_origin;
        double m_animationSeconds = 0.0;
        std::chrono::steady_clock::time_point m_lastFrameAt{};
        bool m_hasFog = false;
        Pass m_pass = Pass::World;
        Blend m_blend = Blend::Alpha;
        std::vector<Vertex> m_vertices;
        std::vector<Batch> m_batches;
        std::array<Frame, 3> m_frames;
        std::size_t m_frameIndex = 0;
    };
}
