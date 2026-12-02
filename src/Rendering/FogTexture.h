#pragma once
#include "../Engine/VulkanEngine.h"
#include "../Game/FogOfWar.h"
#include <glm/vec3.hpp>
#include <vector>

// The fog of war as a GPU texture (R8: 0 unexplored, 128 explored, 255 visible) over a square window of the world.
// Update/UpdateView only fill a CPU staging buffer; the copy to the GPU is recorded into the frame's command
// buffer by RecordUpload, so updating never stalls the CPU waiting on the GPU.
class FogTexture {
public:
    static constexpr int SIZE = 512;
    void Init(VulkanEngine *engine);
    void Update(const FogOfWar &fog, glm::vec3 center); // one texel per fog cell, centered on center
    // Covers the square of side worldSize centered on center (used by the maps, which can show any range)
    void UpdateView(const FogOfWar &fog, glm::vec2 center, float worldSize);
    // Records the pending texture upload (if any) and the params (origin, scale, time) into cmd. Call once per
    // frame, outside a render pass, before anything samples the texture or reads the params.
    void RecordUpload(VkCommandBuffer cmd);

    VkImageView GetView() const { return m_View; }
    VkSampler GetSampler() const { return m_Sampler; }
    glm::vec2 GetOrigin() const { return m_Origin; }
    float GetInvWorldSize() const { return 1.0f / (SIZE * m_WorldPerTexel); }
    bool WindowNeedsMove(glm::vec3 c) const {
        glm::vec2 center = m_Origin + glm::vec2(SIZE * m_WorldPerTexel * 0.5f);
        return glm::length(glm::vec2(c.x, c.z) - center) > 400.0f;
    }
    VkBuffer GetParamsBuffer() const { return m_ParamsBuf; }
    float GetTime() const { return m_Time; }
    void SetTime(float t);
    void Shutdown();

private:
    // Three staging buffers, used in turn: a buffer is only refilled after the frame that copied from it
    // has certainly finished (the engine keeps at most 2 frames in flight)
    static constexpr int STAGING_COUNT = 3;

    void RecordCopy(VkCommandBuffer cmd, int stagingIndex);
    void RecordParams(VkCommandBuffer cmd);

    VulkanEngine *m_Engine = nullptr;
    VkImage m_Image{};
    VkDeviceMemory m_Mem{};
    VkImageView m_View{};
    VkSampler m_Sampler{};
    VkBuffer m_Staging[STAGING_COUNT]{};
    VkDeviceMemory m_StagingMem[STAGING_COUNT]{};
    uint8_t *m_Mapped[STAGING_COUNT]{};
    std::vector<uint8_t> m_Scratch;   // CPU-side fill buffer (never read mapped memory)
    int m_NextStaging = 0;
    bool m_UploadPending = false;
    glm::vec2 m_Origin{};
    VkBuffer m_ParamsBuf{};
    VkDeviceMemory m_ParamsMem{};
    float m_Time = 0;
    float m_WorldPerTexel = FogOfWar::CELL;
};
