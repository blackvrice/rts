#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <graphics-ui/core/render.hpp>
#include <graphoryta/Resources.hpp>

namespace rts::platform::interforyta {
    class GpuContext;

    // Pixel rectangle inside a texture.
    struct SourceRect {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
    };

    struct TextureAsset {
        graphoryta::TexturePtr gpu;
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> alpha;  // one byte per pixel, kept for trimming
        std::optional<graphics_ui::core::ImageHandle> image;  // set once the UI samples it
        std::map<std::tuple<int, int, int, int>, SourceRect> trimmed;
    };

    struct TextureRegion {
        TextureAsset* texture = nullptr;
        SourceRect source;
    };

    // Loads pictures by their path from the root of the project. Shared by the world and the HUD,
    // so an image used by both is decoded and uploaded once.
    class TextureStore {
    public:
        explicit TextureStore(GpuContext& gpu);

        // nullptr when the file is missing; the miss is logged once and cached.
        TextureAsset* load(const std::string& relativePath);
        graphics_ui::core::ImageHandle image(TextureAsset& asset);
        // 1x1 texture for draws that need a binding but sample nothing.
        const graphoryta::TexturePtr& solid() const { return m_solid; }

        // Shrinks a source rect to its non-transparent pixels. A fully transparent
        // rect is returned unchanged.
        static SourceRect trim(TextureAsset& asset, const SourceRect& source);

    private:
        GpuContext& m_gpu;
        graphoryta::TexturePtr m_solid;
        std::unordered_map<std::string, std::unique_ptr<TextureAsset>> m_textures;
    };
}
