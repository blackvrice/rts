#include "platform/interforyta/TextureStore.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <iostream>

#include <imagoryta/io/ImageFile.hpp>

#include "platform/AssetPaths.hpp"
#include "platform/interforyta/GpuContext.hpp"

namespace rts::platform::interforyta {
    namespace {
        graphoryta::TexturePtr upload(graphoryta::Device& device, const std::byte* pixels,
                                      const std::size_t stride, const std::uint32_t width, const std::uint32_t height) {
            auto texture = require(device.createTexture({.width = width, .height = height}), "Create texture");

            // D3D12 rows are padded to 256 bytes, so copy row by row.
            const auto layout = texture->footprint();
            std::vector<std::byte> padded(layout.size);
            for (std::uint32_t y = 0; y < height; ++y) {
                std::memcpy(padded.data() + static_cast<std::size_t>(y) * layout.rowPitch,
                            pixels + static_cast<std::size_t>(y) * stride,
                            static_cast<std::size_t>(width) * 4);
            }
            auto staging = require(device.createBuffer({layout.size, graphoryta::Memory::Upload}), "Create staging buffer");
            require(staging->write(0, padded), "Fill staging buffer");

            auto commands = require(device.createCommandList(), "Create upload list");
            require(commands->begin(), "Begin upload");
            require(commands->transition(texture, graphoryta::ResourceState::CopyDestination), "Prepare upload");
            require(commands->copyBufferToTexture(staging, texture), "Copy texture");
            require(commands->transition(texture, graphoryta::ResourceState::ShaderRead), "Finish upload");
            require(commands->end(), "End upload");
            // Images load once, so waiting here is simpler than tracking staging buffers.
            require(device.queue().wait(require(device.queue().submit(*commands), "Submit upload")), "Wait for upload");
            return texture;
        }
    }

    TextureStore::TextureStore(GpuContext& gpu)
        : m_gpu(gpu) {
        constexpr std::byte kWhite[4]{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        m_solid = upload(gpu.device(), kWhite, sizeof(kWhite), 1, 1);
    }

    TextureAsset* TextureStore::load(const std::string& relativePath) {
        if (relativePath.empty()) {
            return nullptr;
        }
        if (const auto it = m_textures.find(relativePath); it != m_textures.end()) {
            return it->second.get();
        }

        auto& slot = m_textures[relativePath];
        const auto path = std::filesystem::path(TinySwordsRoot) / relativePath;
        imagoryta::DecodeOptions options;
        options.targetFormat = imagoryta::PixelFormat::RGBA8;
        const auto image = imagoryta::loadImage(path, options);
        if (!image) {
            std::cerr << "texture load failed: " << path.string() << '\n';
            return nullptr;
        }

        const auto& description = image->descriptor();
        auto asset = std::make_unique<TextureAsset>();
        asset->width = static_cast<int>(description.width);
        asset->height = static_cast<int>(description.height);
        asset->gpu = upload(m_gpu.device(), image->data(), image->rowStride(),
                            description.width, description.height);
        asset->alpha.reserve(static_cast<std::size_t>(description.width) * description.height);
        for (std::uint32_t y = 0; y < description.height; ++y) {
            const auto* row = image->data() + static_cast<std::size_t>(y) * image->rowStride();
            for (std::uint32_t x = 0; x < description.width; ++x) {
                asset->alpha.push_back(static_cast<std::uint8_t>(row[x * 4 + 3]));
            }
        }
        slot = std::move(asset);
        return slot.get();
    }

    graphics_ui::core::ImageHandle TextureStore::image(TextureAsset& asset) {
        if (!asset.image) {
            asset.image = require(m_gpu.ui().registerExternalImage(asset.gpu), "Register UI image");
        }
        return *asset.image;
    }

    SourceRect TextureStore::trim(TextureAsset& asset, const SourceRect& source) {
        const int x0 = std::clamp(source.x, 0, asset.width);
        const int y0 = std::clamp(source.y, 0, asset.height);
        const int x1 = std::clamp(source.x + source.w, x0, asset.width);
        const int y1 = std::clamp(source.y + source.h, y0, asset.height);
        if (x0 >= x1 || y0 >= y1) {
            return source;
        }

        const auto key = std::tuple{x0, y0, x1, y1};
        if (const auto it = asset.trimmed.find(key); it != asset.trimmed.end()) {
            return it->second;
        }

        int minX = x1, minY = y1, maxX = x0 - 1, maxY = y0 - 1;
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                if (asset.alpha[static_cast<std::size_t>(y) * asset.width + x] == 0) {
                    continue;
                }
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
        const SourceRect result = maxX < minX ? source : SourceRect{minX, minY, maxX - minX + 1, maxY - minY + 1};
        asset.trimmed.emplace(key, result);
        return result;
    }
}
