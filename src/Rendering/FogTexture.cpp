// FogTexture.cpp
#include "FogTexture.h"
#include <cmath>
#include <cstring>

void FogTexture::Init(VulkanEngine *engine) {
    m_Engine = engine;
    VkDevice dev = engine->GetDevice();

    VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8_UNORM;
    ii.extent = { SIZE, SIZE, 1 };
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    vkCreateImage(dev, &ii, nullptr, &m_Image);

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, m_Image, &req);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = engine->FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(dev, &ai, nullptr, &m_Mem);
    vkBindImageMemory(dev, m_Image, m_Mem, 0);

    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = m_Image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8_UNORM;
    vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCreateImageView(dev, &vi, nullptr, &m_View);

    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK; // outside the window = unexplored
    vkCreateSampler(dev, &si, nullptr, &m_Sampler);

    VkDeviceSize bytes = SIZE * SIZE;
    for (int i = 0; i < STAGING_COUNT; i++) {
        engine->CreateBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, m_Staging[i], m_StagingMem[i]);
        vkMapMemory(dev, m_StagingMem[i], 0, bytes, 0, reinterpret_cast<void **>(&m_Mapped[i]));
        memset(m_Mapped[i], 0, bytes);
    }

    // Written only from the command buffer (RecordUpload), never from the CPU directly: frames still in flight
    // must keep the params that match the texture they were recorded with
    engine->CreateBuffer(sizeof(glm::vec4), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_ParamsBuf, m_ParamsMem);

    // Startup only: upload the empty fog right away so the image is in SHADER_READ_ONLY before first use
    Update(FogOfWar{}, glm::vec3(0));
    VkCommandBuffer cmd = m_Engine->BeginSingleTimeCommands();
    RecordUpload(cmd);
    m_Engine->EndSingleTimeCommands(cmd);
}

void FogTexture::Update(const FogOfWar &fog, glm::vec3 c) {
    m_WorldPerTexel = FogOfWar::CELL;
    const float world = SIZE * FogOfWar::CELL;
    m_Origin.x = std::floor((c.x - world * 0.5f) / FogOfWar::CELL) * FogOfWar::CELL;
    m_Origin.y = std::floor((c.z - world * 0.5f) / FogOfWar::CELL) * FogOfWar::CELL;
    fog.FillWindow(m_Mapped[m_NextStaging], m_Origin.x, m_Origin.y, SIZE);
    m_UploadPending = true;
}

void FogTexture::UpdateView(const FogOfWar &fog, glm::vec2 center, float worldSize) {
    m_WorldPerTexel = worldSize / SIZE;
    m_Origin = center - glm::vec2(worldSize * 0.5f);
    // Fill in ordinary RAM, then copy: the fill reads back what it wrote (max of overlapping cells), and reading
    // mapped staging memory (uncached, write-combined) is extremely slow
    m_Scratch.resize(size_t(SIZE) * SIZE);
    fog.FillWindowScaled(m_Scratch.data(), m_Origin.x, m_Origin.y, SIZE, m_WorldPerTexel);
    memcpy(m_Mapped[m_NextStaging], m_Scratch.data(), m_Scratch.size());
    m_UploadPending = true;
}

void FogTexture::RecordUpload(VkCommandBuffer cmd) {
    if (m_UploadPending) {
        RecordCopy(cmd, m_NextStaging);
        m_NextStaging = (m_NextStaging + 1) % STAGING_COUNT;
        m_UploadPending = false;
    }
    RecordParams(cmd);
}

// The params (origin, scale, time) go through the command buffer too, so they change on the GPU at exactly the
// point the texture does. Written from the CPU they'd also hit the frame still in flight, which would then read
// the new origin with the old texture: the fog and trees jumped for a frame every time the window moved.
void FogTexture::RecordParams(VkCommandBuffer cmd) {
    const VkPipelineStageFlags readers =
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkBufferMemoryBarrier b{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    b.buffer = m_ParamsBuf;
    b.size = VK_WHOLE_SIZE;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT;   // earlier frames' reads finish first
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, readers | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);

    const glm::vec4 params(m_Origin.x, m_Origin.y, GetInvWorldSize(), m_Time);
    vkCmdUpdateBuffer(cmd, m_ParamsBuf, 0, sizeof(params), &params);

    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, readers, 0, 0, nullptr, 1, &b, 0, nullptr);
}

void FogTexture::RecordCopy(VkCommandBuffer cmd, int stagingIndex) {
    const VkPipelineStageFlags readers =
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;

    VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.image = m_Image;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

    // Previous contents are discarded (UNDEFINED), but earlier reads must finish before the copy overwrites them
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, readers | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

    VkBufferImageCopy r{};
    r.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    r.imageExtent = { SIZE, SIZE, 1 };
    vkCmdCopyBufferToImage(cmd, m_Staging[stagingIndex], m_Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);

    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, readers, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void FogTexture::SetTime(float t) { m_Time = t; }   // reaches the GPU with the next RecordUpload

void FogTexture::Shutdown() {
    if (!m_Engine) return;
    VkDevice device = m_Engine->GetDevice();
    for (int i = 0; i < STAGING_COUNT; i++) {
        vkDestroyBuffer(device, m_Staging[i], nullptr);
        vkFreeMemory(device, m_StagingMem[i], nullptr);   // also unmaps
    }
    vkDestroyBuffer(device, m_ParamsBuf, nullptr);
    vkFreeMemory(device, m_ParamsMem, nullptr);
    vkDestroySampler(device, m_Sampler, nullptr);
    vkDestroyImageView(device, m_View, nullptr);
    vkDestroyImage(device, m_Image, nullptr);
    vkFreeMemory(device, m_Mem, nullptr);
    m_Engine = nullptr;
}
