#pragma once
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>

class VulkanEngine;
class FogTexture;

class FogLayerRenderer {
public:
    explicit FogLayerRenderer(VulkanEngine *engine) : m_Engine(engine) {}
    void Init(FogTexture *fogTex);
    // Unexplored ground is pulled down to here, so the clouds always cover it
    static constexpr float GetGroundFloor() { return CLOUD_BASE - 4.0f; }

    void Record(VkCommandBuffer cmd, const glm::mat4 &viewProj, glm::vec3 cameraEye,
                glm::vec3 sunDir, glm::vec3 sunColor, float ambient);
    void Shutdown();

private:
    // Must match the push block in fog_layer.vert/.frag
    struct CloudPush {
        glm::mat4 viewProj;
        glm::vec4 camPos;   // xyz eye, w cloud base
        glm::vec4 sunDir;   // xyz, w cloud thickness
        glm::vec4 sunColor; // rgb, a ambient
    };
    static_assert(sizeof(CloudPush) <= 128, "push constants are only guaranteed up to 128 bytes");

    // The cloud slab sits at a fixed world height: bottom at CLOUD_BASE, top CLOUD_THICKNESS above it
    // (clamped below the camera when zoomed right in)
    static constexpr float CLOUD_BASE = -6.0f;
    static constexpr float CLOUD_THICKNESS = 16.0f;

    VulkanEngine *m_Engine;
    VkDescriptorSetLayout m_SetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_Pool = VK_NULL_HANDLE;
    VkDescriptorSet m_Set = VK_NULL_HANDLE;
    VkPipelineLayout m_Layout = VK_NULL_HANDLE;
    VkPipeline m_Pipeline = VK_NULL_HANDLE;
};