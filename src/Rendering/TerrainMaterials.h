// TerrainMaterials.h
#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>

class VulkanEngine;

// The PBR texture sets the terrain shader blends between, loaded into three 2D texture arrays
// (one layer per material):
//   albedo   - Color.png (sRGB)
//   normal   - Normal.png (OpenGL convention: green = up)
//   surface  - R = Roughness.png, G = AO.png, B = Metalness.png  (missing maps get sensible defaults)
//
// Layer order is fixed and MUST match the MAT_* constants in Shaders/Include/terrain_materials.glsl.
class TerrainMaterials {
public:
    enum Layer : uint32_t {
        Grass, ForestFloor, Shore, Sand, Gravel, Rock, Snow, // terrain
        Iron, Coal, Copper,                                  // ore deposits
        LayerCount
    };

    // Every layer is resized to this (box-filtered down, or tiled up when a texture is smaller / not square).
    // 2048 = full source quality (~640 MB of VRAM for all three arrays); 1024 is a quarter of that.
    static constexpr uint32_t TEXTURE_SIZE = 2048;

    void Init(VulkanEngine *engine);
    void Destroy(VkDevice device);

    VkImageView GetAlbedoView() const { return m_Arrays[0].view; }
    VkImageView GetNormalView() const { return m_Arrays[1].view; }
    VkImageView GetSurfaceView() const { return m_Arrays[2].view; }
    VkSampler GetSampler() const { return m_Sampler; }

private:
    struct ImageArray {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    ImageArray m_Arrays[3];
    VkSampler m_Sampler = VK_NULL_HANDLE;
    uint32_t m_MipLevels = 1;
};
