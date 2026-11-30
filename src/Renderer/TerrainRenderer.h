// TerrainRenderer.h
#pragma once
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <entt/entt.hpp>
#include "../Rendering/TerrainBufferPool.h"
#include "../Rendering/ChunkCuller.h"
#include "../Rendering/Frustum.h"
#include "../Renderer/ShadowMap.h"
#include "../Rendering/FogTexture.h"

class FogTexture;
class TerrainMaterials;
class VulkanEngine;
class Camera3D;
class DayNightCycle;
struct PointLight;

class TerrainRenderer {
public:
    TerrainRenderer(VulkanEngine* engine);
    void Init(uint32_t vertsPerChunk, uint32_t indicesPerChunk, uint32_t maxChunks, ShadowMap *shadowMap, FogTexture *fogTexture,
              const TerrainMaterials *materials);
    void Shutdown();
    TerrainBufferPool* GetBufferPool() { return &m_Pool; }
    // Called by ChunkManager when a chunk finishes generating
    std::optional<uint32_t> AllocateChunkSlot();
    void UploadChunk(uint32_t slot, const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
        glm::vec3 boundsCenter, float boundsRadius);
    void FreeChunkSlot(uint32_t slot);
    void ProcessPendingFrees() {
        m_Pool.ProcessPendingFrees();
    }
 
    void UploadChunkBounds(uint32_t slot, glm::vec3 boundsCenter, float boundsRadius);
    void Render(VkCommandBuffer commandBuffer, const Camera3D& camera, DayNightCycle& dayNightCycle,
        const glm::mat4& lightSpaceMatrix, const std::vector<PointLight>& activeLights, bool wireframe);
    void RecordCullingPass(VkCommandBuffer commandBuffer, const Frustum& frustum);
    // Height unexplored ground is pulled down to, so it sits under the fog-of-war clouds
    void SetFogFloor(float y) { m_FogFloor = y; }
    void SetSeed(float seed) { m_Seed = seed; }   // terrain.frag finds ore deposits from it
    // Up to MAX_RIPPLES things standing in water: xy = world XZ, z = strength 0..1 (0 = unused slot)
    static constexpr int MAX_RIPPLES = 4;
    void SetRipples(const glm::vec4 (&ripples)[MAX_RIPPLES]) { for (int i = 0; i < MAX_RIPPLES; i++) m_Ripples[i] = ripples[i]; }
    // Lakes: re-draws the chunks RecordDraw just drew, with the water shader. Call after opaque geometry.
    void RecordWater(VkCommandBuffer commandBuffer);
    void RecordDraw(VkCommandBuffer commandBuffer, const Camera3D& camera, DayNightCycle& dayNightCycle,
        const glm::mat4& lightSpaceMatrix, const std::vector<PointLight>& activeLights, bool wireframe);
private:
    // Must match the push block in terrain.vert/.frag
    struct FogPush {
        glm::vec2 origin;
        float invSize;
        float time;
        float floorY;
        float pad[3];
        glm::vec4 camPos; // xyz eye, w world seed
        glm::vec4 ripples[4];
    };
    static_assert(sizeof(FogPush) <= 128, "push constants are only guaranteed up to 128 bytes");
    FogPush m_LastPush{};
    glm::vec4 m_Ripples[MAX_RIPPLES]{};
    float m_FogFloor = -100.0f;
    float m_Seed = 0.0f;

    void CreateGraphicsPipeline();

    VulkanEngine* m_Engine;
    TerrainBufferPool m_Pool;
    ChunkCuller m_Culler;

    VkPipeline m_Pipeline = VK_NULL_HANDLE;
    VkPipeline m_WireframePipeline = VK_NULL_HANDLE;
    VkPipeline m_WaterPipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_PipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_LightingDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_LightingDescriptorPool = VK_NULL_HANDLE;

    FogTexture *m_FogTexture = nullptr;

    static constexpr int MAX_FRAMES_IN_FLIGHT = 2;
    VkBuffer m_LightingUBOBuffers[MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory m_LightingUBOMemory[MAX_FRAMES_IN_FLIGHT];
    void* m_LightingUBOMapped[MAX_FRAMES_IN_FLIGHT];
    VkDescriptorSet m_LightingDescriptorSets[MAX_FRAMES_IN_FLIGHT];

    uint32_t m_MaxChunks = 0;
    uint32_t m_VertsPerChunk = 0;
    uint32_t m_IndicesPerChunk = 0;
};