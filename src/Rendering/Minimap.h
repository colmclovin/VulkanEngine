#pragma once
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <chrono>
#include "FogTexture.h"

class VulkanEngine;
class FogOfWar;

// A map texture (terrain colors, ore, trees, fog of war), drawn by compute.
//
// The terrain/ore/tree colors never change, but computing them means evaluating the terrain noise per pixel,
// which is far too expensive to redo every frame. So they are baked into a world-aligned cache texture that
// covers more than the view; each frame only a cheap pass runs that rotates the map, reads the cache and applies
// the fog. When the view nears the cache's edge (or the zoom changes a lot), a new cache is baked into a second
// texture a slice per frame and swapped in when done, so panning never costs a big frame.
//
// Each Minimap also has its own fog-of-war texture covering the area it shows, so it can be panned anywhere.
class Minimap {
public:
    // size = displayed texture resolution in pixels (multiple of 8)
    void Init(VulkanEngine *engine, uint32_t size);

    void Shutdown();
    // forward = world XZ direction (unit length) to show as "up" on the map
    void Record(VkCommandBuffer cmd, glm::vec2 center, float halfRange, float seed, glm::vec2 forward, const FogOfWar &fog);

    VkDescriptorSet GetImGuiTexture() const { return m_ImGuiTex; }

private:
    // Rebuilds the map's fog texture when the view leaves the area it covers, the zoom changes a lot, or the
    // fog itself changed (at most every FOG_REFRESH_SECONDS for fog changes)
    void RefreshFog(const FogOfWar &fog, glm::vec2 center, float halfRange);
    static constexpr float FOG_REFRESH_SECONDS = 0.1f;
    static constexpr float FOG_MARGIN = 1.6f;   // fog texture covers this much more than the view needs (fewer refills while panning)

    // ---- Terrain cache ----
    struct Cache {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet bakeSet = VK_NULL_HANDLE;   // the bake passes write this cache
        VkDescriptorSet viewSet = VK_NULL_HANDLE;   // the view pass reads this cache (+ fog) and writes the map
        glm::vec2 center{ 0.0f };
        float half = 0.0f;                          // half the world width covered
        bool valid = false;
    };
    // Cache half-width = view half-width (incl. rotation) * this. Bigger = rebakes less often, but blurrier.
    static constexpr float CACHE_MARGIN = 1.4f;
    // Bake work is split into this many frames: terrain rows first, then tree dots
    static constexpr int TERRAIN_SLICES = 8;
    static constexpr int TREE_SLICES = 2;

    void UpdateCache(VkCommandBuffer cmd, glm::vec2 center, float halfRange, float seed);
    void StartBake(glm::vec2 center, float half, float seed);
    void RecordBakeStep(VkCommandBuffer cmd);   // one slice of the bake in progress
    void ComputeBarrier(VkCommandBuffer cmd);

    VulkanEngine *m_Engine = nullptr;
    uint32_t m_Size = 512;
    uint32_t m_CacheSize = 1024;
    FogTexture m_ViewFog;
    glm::vec2 m_FogCenter{ 0.0f };
    float m_FogHalfSize = 0.0f;   // 0 = never filled
    uint64_t m_FogRevision = ~0ull;
    std::chrono::steady_clock::time_point m_LastFogRefresh{};

    Cache m_Cache[2];
    int m_Front = 0;              // the cache the view pass reads
    int m_BakeStep = -1;          // -1 = not baking; otherwise the next slice to record into the back cache
    float m_BakeSeed = 0.0f;
    float m_CacheSeed = 0.0f;

    // Displayed map
    VkImage m_Image = VK_NULL_HANDLE;
    VkDeviceMemory m_Mem = VK_NULL_HANDLE;
    VkImageView m_View = VK_NULL_HANDLE;
    VkSampler m_Sampler = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiTex = VK_NULL_HANDLE;

    VkDescriptorPool m_Pool = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_BakeSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_ViewSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_TerrainPipeLayout = VK_NULL_HANDLE;
    VkPipeline m_TerrainPipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_TreePipeLayout = VK_NULL_HANDLE;
    VkPipeline m_TreePipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_ViewPipeLayout = VK_NULL_HANDLE;
    VkPipeline m_ViewPipeline = VK_NULL_HANDLE;
};
