#pragma once
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <vector>
#include "Frustum.h"
#include "TreeLod.h"

class VulkanEngine;
class TreeInstanceBufferPool;

// Per-frame inputs for one culling pass (camera or shadow)
struct TreeCullParams {
    glm::vec3 eye{ 0.0f };          // camera position: LOD is picked by distance from here
    glm::vec3 focus{ 0.0f };        // ground point the camera looks at: draw distance is measured from here
    float lod1Distance = 70.0f;     // full detail closer than this
    float lod2Distance = 175.0f;    // far LOD beyond this
    float maxDrawDistance = 0.0f;   // <= 0: unlimited
    uint32_t minLod = 0;            // never draw finer than this level
};

class TreeCuller {
public:
    static constexpr uint32_t MAX_SUBMESHES = 4;   // must match tree_cull.comp
    void Init(VulkanEngine* engine, TreeInstanceBufferPool* pool, uint32_t maxChunks, const std::vector<TreeSubmeshLods>& submeshes);
    void Shutdown(VkDevice device);

    void RecordCullingCommands(VkCommandBuffer commandBuffer, const Frustum& frustum, const TreeCullParams& params);
    void RecordBarrier(VkCommandBuffer commandBuffer);

    uint32_t GetSubmeshCount() const { return static_cast<uint32_t>(m_Submeshes.size()); }
    VkBuffer GetDrawCommandBuffer(uint32_t submeshIndex) const { return m_DrawCommandBuffers[submeshIndex]; }
    VkBuffer GetDrawCountBuffer(uint32_t submeshIndex) const { return m_DrawCountBuffers[submeshIndex]; }

private:
    VulkanEngine* m_Engine = nullptr;
    TreeInstanceBufferPool* m_Pool = nullptr;
    std::vector<TreeSubmeshLods> m_Submeshes;

    VkPipeline m_Pipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_PipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_DescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_DescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_DescriptorSet = VK_NULL_HANDLE;

    // One pair of buffers PER SUBMESH — index 0 = submesh 0's draws, index 1 = submesh 1's draws, etc.
    std::vector<VkBuffer> m_DrawCommandBuffers;
    std::vector<VkDeviceMemory> m_DrawCommandMemories;
    std::vector<VkBuffer> m_DrawCountBuffers;
    std::vector<VkDeviceMemory> m_DrawCountMemories;

    // [submesh * TREE_LOD_COUNT + lod] = (indexCount, firstIndex); written once at Init
    VkBuffer m_LodTableBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_LodTableMemory = VK_NULL_HANDLE;

    uint32_t m_MaxChunks = 0;
};
