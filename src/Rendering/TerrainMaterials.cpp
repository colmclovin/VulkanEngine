// TerrainMaterials.cpp
#include "TerrainMaterials.h"
#include "../Engine/VulkanEngine.h"
#include "../Utils/TextureLoader.h"
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    // Folder per layer, in TerrainMaterials::Layer order
    const char *LAYER_FOLDERS[TerrainMaterials::LayerCount] = {
        "Assets/Textures/Terrain/Grass_Ground068",
        "Assets/Textures/Terrain/ForestFloor_Ground078",
        "Assets/Textures/Terrain/Shore_Ground079L",
        "Assets/Textures/Terrain/Sand_Ground080",
        "Assets/Textures/Terrain/Gravel_Ground110",
        "Assets/Textures/Terrain/Rock_Rocks011",
        "Assets/Textures/Terrain/Snow_Snow007A",
        "Assets/Textures/Ore/Iron_Metal018",
        "Assets/Textures/Ore/Coal_Metal027",
        "Assets/Textures/Ore/Copper_Metal058B",
    };

    constexpr uint32_t N = TerrainMaterials::TEXTURE_SIZE;
    constexpr size_t LAYER_BYTES = size_t(N) * N * 4;

    using Pixels = std::vector<uint8_t>;   // N x N RGBA

    // Loads an image if the file exists. Missing files are fine (defaults are used); broken ones are reported.
    bool TryLoad(const std::string &path, TextureData &out) {
        if (!std::filesystem::exists(path)) return false;
        try {
            out = TextureLoader::LoadFromFile(path);
            return true;
        } catch (const std::exception &e) {
            std::cerr << "TerrainMaterials: " << e.what() << std::endl;
            return false;
        }
    }

    // Resamples to N x N. Larger axes are box-filtered by their integer ratio; smaller axes tile (the source
    // textures are seamless), which keeps a 2:1 texture at its real aspect ratio instead of stretching it.
    Pixels FitToSize(const TextureData &src) {
        Pixels out(LAYER_BYTES);
        const int fx = src.width >= int(N) ? src.width / int(N) : 1;
        const int fy = src.height >= int(N) ? src.height / int(N) : 1;
        for (uint32_t y = 0; y < N; y++) {
            for (uint32_t x = 0; x < N; x++) {
                int sx0 = src.width >= int(N) ? int(x) * fx : int(x) % src.width;
                int sy0 = src.height >= int(N) ? int(y) * fy : int(y) % src.height;
                uint32_t sum[4] = { 0, 0, 0, 0 };
                for (int dy = 0; dy < fy; dy++)
                    for (int dx = 0; dx < fx; dx++) {
                        const uint8_t *p = &src.pixels[(size_t(sy0 + dy) * src.width + (sx0 + dx)) * 4];
                        for (int c = 0; c < 4; c++) sum[c] += p[c];
                    }
                uint8_t *o = &out[(size_t(y) * N + x) * 4];
                for (int c = 0; c < 4; c++) o[c] = uint8_t(sum[c] / uint32_t(fx * fy));
            }
        }
        return out;
    }

    Pixels SolidColor(uint8_t r, uint8_t g, uint8_t b) {
        Pixels out(LAYER_BYTES);
        for (size_t i = 0; i < out.size(); i += 4) { out[i] = r; out[i + 1] = g; out[i + 2] = b; out[i + 3] = 255; }
        return out;
    }

    struct LayerPixels {
        Pixels albedo, normal, surface;
    };

    LayerPixels LoadLayer(const std::string &folder) {
        LayerPixels layer;
        TextureData img;

        layer.albedo = TryLoad(folder + "/Color.png", img) ? FitToSize(img) : SolidColor(255, 0, 255);   // magenta = missing
        layer.normal = TryLoad(folder + "/Normal.png", img) ? FitToSize(img) : SolidColor(128, 128, 255); // flat

        // Pack the single-channel maps into one RGBA image: R = roughness, G = AO, B = metalness
        layer.surface = SolidColor(204, 255, 0);   // defaults: fairly rough, no occlusion, not metal
        const char *maps[3] = { "/Roughness.png", "/AO.png", "/Metalness.png" };
        for (int channel = 0; channel < 3; channel++) {
            if (!TryLoad(folder + maps[channel], img)) continue;
            Pixels fitted = FitToSize(img);
            for (size_t i = 0; i < LAYER_BYTES; i += 4) layer.surface[i + channel] = fitted[i];   // grayscale: red = value
        }
        return layer;
    }

    void TransitionAllMips(VkCommandBuffer cmd, VkImage image, uint32_t mipLevels, VkImageLayout from, VkImageLayout to,
                           VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                           VkPipelineStageFlags dstStage) {
        VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, TerrainMaterials::LayerCount };
        b.srcAccessMask = srcAccess;
        b.dstAccessMask = dstAccess;
        vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
}

void TerrainMaterials::Init(VulkanEngine *engine) {
    VkDevice device = engine->GetDevice();
    auto startTime = std::chrono::steady_clock::now();

    // ---- Decode every texture in parallel (PNG decoding is the slow part) ----
    std::array<std::future<LayerPixels>, LayerCount> futures;
    for (uint32_t i = 0; i < LayerCount; i++)
        futures[i] = std::async(std::launch::async, LoadLayer, std::string(LAYER_FOLDERS[i]));
    std::array<LayerPixels, LayerCount> layers;
    for (uint32_t i = 0; i < LayerCount; i++) layers[i] = futures[i].get();

    m_MipLevels = 1;
    for (uint32_t s = N; s > 1; s >>= 1) m_MipLevels++;

    const VkFormat formats[3] = { VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };

    VkBuffer staging;
    VkDeviceMemory stagingMemory;
    engine->CreateBuffer(LAYER_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging, stagingMemory);
    void *mapped;
    vkMapMemory(device, stagingMemory, 0, LAYER_BYTES, 0, &mapped);

    for (int a = 0; a < 3; a++) {
        ImageArray &arr = m_Arrays[a];

        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = formats[a];
        ii.extent = { N, N, 1 };
        ii.mipLevels = m_MipLevels;
        ii.arrayLayers = LayerCount;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device, &ii, nullptr, &arr.image) != VK_SUCCESS)
            throw std::runtime_error("TerrainMaterials: failed to create texture array");

        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, arr.image, &req);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = engine->FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(device, &ai, nullptr, &arr.memory) != VK_SUCCESS)
            throw std::runtime_error("TerrainMaterials: out of GPU memory (try a smaller TEXTURE_SIZE)");
        vkBindImageMemory(device, arr.image, arr.memory, 0);

        VkCommandBuffer cmd = engine->BeginSingleTimeCommands();
        TransitionAllMips(cmd, arr.image, m_MipLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                          VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        engine->EndSingleTimeCommands(cmd);

        // Upload mip 0 of each layer through the one staging buffer
        for (uint32_t layer = 0; layer < LayerCount; layer++) {
            const Pixels &src = a == 0 ? layers[layer].albedo : a == 1 ? layers[layer].normal : layers[layer].surface;
            memcpy(mapped, src.data(), LAYER_BYTES);

            cmd = engine->BeginSingleTimeCommands();
            VkBufferImageCopy region{};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1 };
            region.imageExtent = { N, N, 1 };
            vkCmdCopyBufferToImage(cmd, staging, arr.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            engine->EndSingleTimeCommands(cmd);
        }

        // Build the mip chain by repeatedly halving with linear blits (all layers at once)
        cmd = engine->BeginSingleTimeCommands();
        int32_t size = int32_t(N);
        for (uint32_t level = 1; level < m_MipLevels; level++) {
            VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = arr.image;
            b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 1, 0, LayerCount };
            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

            int32_t half = size > 1 ? size / 2 : 1;
            VkImageBlit blit{};
            blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, LayerCount };
            blit.srcOffsets[1] = { size, size, 1 };
            blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, LayerCount };
            blit.dstOffsets[1] = { half, half, 1 };
            vkCmdBlitImage(cmd, arr.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, arr.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &blit, VK_FILTER_LINEAR);

            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
            size = half;
        }
        // Last level was only ever written to
        VkImageMemoryBarrier last{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        last.srcQueueFamilyIndex = last.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        last.image = arr.image;
        last.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, m_MipLevels - 1, 1, 0, LayerCount };
        last.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        last.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        last.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        last.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &last);
        engine->EndSingleTimeCommands(cmd);

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = arr.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.format = formats[a];
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, m_MipLevels, 0, LayerCount };
        vkCreateImageView(device, &vi, nullptr, &arr.view);
    }

    vkUnmapMemory(device, stagingMemory);
    vkDestroyBuffer(device, staging, nullptr);
    vkFreeMemory(device, stagingMemory, nullptr);

    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.maxLod = VK_LOD_CLAMP_NONE;
    vkCreateSampler(device, &si, nullptr, &m_Sampler);

    float seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
    std::cout << "TerrainMaterials: loaded " << LayerCount << " materials at " << N << "px in " << seconds << "s" << std::endl;
}

void TerrainMaterials::Destroy(VkDevice device) {
    if (m_Sampler) vkDestroySampler(device, m_Sampler, nullptr);
    for (auto &arr : m_Arrays) {
        if (arr.view) vkDestroyImageView(device, arr.view, nullptr);
        if (arr.image) vkDestroyImage(device, arr.image, nullptr);
        if (arr.memory) vkFreeMemory(device, arr.memory, nullptr);
        arr = {};
    }
    m_Sampler = VK_NULL_HANDLE;
}
