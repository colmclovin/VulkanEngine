#include "Minimap.h"
#include "../Engine/VulkanEngine.h"
#include "FogTexture.h"
#include "imgui_impl_vulkan.h"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <cmath>

// Push constant layouts — must match minimap.comp, minimap_trees.comp and minimap_view.comp
struct TerrainBakePush {
    glm::vec2 origin;
    float texelWorld;
    float seed;
    int32_t rowOffset;
    int32_t pad;
};
struct TreeBakePush {
    glm::vec2 origin;
    float texelWorld;
    float seed;
    glm::ivec2 startCell;
    int32_t cellsX;
    int32_t cellsZ;
};
struct ViewPush {
    glm::vec2 center;
    glm::vec2 forward;
    glm::vec2 cacheOrigin;
    glm::vec2 fogOrigin;
    float halfRange;
    float cacheInvSize;
    float fogInvSize;
    float pad;
};
static_assert(sizeof(TerrainBakePush) == 24 && sizeof(TreeBakePush) == 32 && sizeof(ViewPush) == 48,
              "push constant layout changed");

namespace {
constexpr float TREE_CELL = 8.0f;              // MUST match TREE_CELL_SIZE in trees.glsl
constexpr float ROTATION_COVER = 1.4143f;      // the map turns with the camera: cover the rotated square's corners

float MaxAbs(glm::vec2 v) { return std::max(std::abs(v.x), std::abs(v.y)); }

void CreateStorageImage(VulkanEngine *engine, uint32_t size, VkImage &image, VkDeviceMemory &memory, VkImageView &view) {
    VkDevice dev = engine->GetDevice();
    VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = { size, size, 1 };
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    vkCreateImage(dev, &ii, nullptr, &image);

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, image, &req);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = engine->FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(dev, &ai, nullptr, &memory);
    vkBindImageMemory(dev, image, memory, 0);

    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCreateImageView(dev, &vi, nullptr, &view);
}

VkPipeline CreateComputePipeline(VulkanEngine *engine, const char *spvPath, VkPipelineLayout layout) {
    VkDevice dev = engine->GetDevice();
    auto code = engine->ReadFile(spvPath);
    VkShaderModule mod = engine->CreateShaderModule(code);
    VkPipelineShaderStageCreateInfo st{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    st.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    st.module = mod;
    st.pName = "main";
    VkComputePipelineCreateInfo ci{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    ci.stage = st;
    ci.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline) != VK_SUCCESS)
        throw std::runtime_error(std::string("Failed to create minimap pipeline: ") + spvPath);
    vkDestroyShaderModule(dev, mod, nullptr);
    return pipeline;
}

VkPipelineLayout CreatePipelineLayout(VkDevice dev, VkDescriptorSetLayout setLayout, uint32_t pushSize) {
    VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, pushSize };
    VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &setLayout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    vkCreatePipelineLayout(dev, &pli, nullptr, &layout);
    return layout;
}
} // namespace

void Minimap::Init(VulkanEngine *engine, uint32_t size) {
    m_Engine = engine;
    m_Size = size;
    m_CacheSize = size * 2;   // with CACHE_MARGIN 1.4 the cache has about the displayed map's detail
    m_ViewFog.Init(engine);
    VkDevice dev = engine->GetDevice();

    CreateStorageImage(engine, m_Size, m_Image, m_Mem, m_View);
    for (Cache &c : m_Cache) CreateStorageImage(engine, m_CacheSize, c.image, c.memory, c.view);

    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCreateSampler(dev, &si, nullptr, &m_Sampler);

    // The images stay in GENERAL for their whole life (compute writes them; compute or ImGui reads them).
    // One-time transition from UNDEFINED.
    VkCommandBuffer cmd = engine->BeginSingleTimeCommands();
    VkImageMemoryBarrier b[3]{};
    VkImage images[3] = { m_Image, m_Cache[0].image, m_Cache[1].image };
    for (int i = 0; i < 3; i++) {
        b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b[i].image = images[i];
        b[i].subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    }
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, nullptr, 0, nullptr, 3, b);
    engine->EndSingleTimeCommands(cmd);

    m_ImGuiTex = ImGui_ImplVulkan_AddTexture(m_Sampler, m_View, VK_IMAGE_LAYOUT_GENERAL);

    // Bake sets: binding 0 = the cache being written
    VkDescriptorSetLayoutBinding bakeBinding{ 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 1;
    li.pBindings = &bakeBinding;
    vkCreateDescriptorSetLayout(dev, &li, nullptr, &m_BakeSetLayout);

    // View sets: 0 = displayed map, 1 = cache read, 2 = fog
    VkDescriptorSetLayoutBinding viewBindings[3] = {
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    li.bindingCount = 3;
    li.pBindings = viewBindings;
    vkCreateDescriptorSetLayout(dev, &li, nullptr, &m_ViewSetLayout);

    VkDescriptorPoolSize ps[2]{ { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4 }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 } };
    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.poolSizeCount = 2;
    pi.pPoolSizes = ps;
    pi.maxSets = 4;
    vkCreateDescriptorPool(dev, &pi, nullptr, &m_Pool);

    for (Cache &c : m_Cache) {
        VkDescriptorSetLayout layouts[2] = { m_BakeSetLayout, m_ViewSetLayout };
        VkDescriptorSet sets[2];
        VkDescriptorSetAllocateInfo dai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dai.descriptorPool = m_Pool;
        dai.descriptorSetCount = 2;
        dai.pSetLayouts = layouts;
        vkAllocateDescriptorSets(dev, &dai, sets);
        c.bakeSet = sets[0];
        c.viewSet = sets[1];

        VkDescriptorImageInfo cacheStorage{ VK_NULL_HANDLE, c.view, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo mapStorage{ VK_NULL_HANDLE, m_View, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo cacheSampled{ m_Sampler, c.view, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo fogSampled{ m_ViewFog.GetSampler(), m_ViewFog.GetView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

        VkWriteDescriptorSet w[4]{};
        auto write = [&](int i, VkDescriptorSet set, uint32_t binding, VkDescriptorType type, VkDescriptorImageInfo *info) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = binding;
            w[i].descriptorType = type;
            w[i].descriptorCount = 1;
            w[i].pImageInfo = info;
        };
        write(0, c.bakeSet, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &cacheStorage);
        write(1, c.viewSet, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &mapStorage);
        write(2, c.viewSet, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &cacheSampled);
        write(3, c.viewSet, 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &fogSampled);
        vkUpdateDescriptorSets(dev, 4, w, 0, nullptr);
    }

    m_TerrainPipeLayout = CreatePipelineLayout(dev, m_BakeSetLayout, sizeof(TerrainBakePush));
    m_TerrainPipeline = CreateComputePipeline(engine, "Shaders/minimap_comp.spv", m_TerrainPipeLayout);
    m_TreePipeLayout = CreatePipelineLayout(dev, m_BakeSetLayout, sizeof(TreeBakePush));
    m_TreePipeline = CreateComputePipeline(engine, "Shaders/minimap_trees_comp.spv", m_TreePipeLayout);
    m_ViewPipeLayout = CreatePipelineLayout(dev, m_ViewSetLayout, sizeof(ViewPush));
    m_ViewPipeline = CreateComputePipeline(engine, "Shaders/minimap_view_comp.spv", m_ViewPipeLayout);
}

void Minimap::RefreshFog(const FogOfWar &fog, glm::vec2 center, float halfRange) {
    const float needHalf = halfRange * ROTATION_COVER;
    bool viewOutside = m_FogHalfSize <= 0.0f || MaxAbs(center - m_FogCenter) + needHalf > m_FogHalfSize;
    bool tooCoarse = m_FogHalfSize > needHalf * FOG_MARGIN * 2.0f;   // zoomed in a lot since the last fill
    auto now = std::chrono::steady_clock::now();
    bool fogChanged = fog.Revision() != m_FogRevision &&
                      std::chrono::duration<float>(now - m_LastFogRefresh).count() >= FOG_REFRESH_SECONDS;
    if (!viewOutside && !tooCoarse && !fogChanged) return;

    // A fog change alone keeps the same window (no need to move it)
    if (viewOutside || tooCoarse) {
        m_FogCenter = center;
        m_FogHalfSize = needHalf * FOG_MARGIN;
    }
    m_FogRevision = fog.Revision();
    m_LastFogRefresh = now;
    m_ViewFog.UpdateView(fog, m_FogCenter, m_FogHalfSize * 2.0f);
}

void Minimap::ComputeBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier mb{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 0, nullptr);
}

void Minimap::StartBake(glm::vec2 center, float half, float seed) {
    Cache &back = m_Cache[1 - m_Front];
    // Snap to whole texels so the same area always bakes to the same pixels (no shimmer between rebakes)
    const float texel = half * 2.0f / float(m_CacheSize);
    back.center = glm::round(center / texel) * texel;
    back.half = half;
    back.valid = false;
    m_BakeSeed = seed;
    m_BakeStep = 0;
}

void Minimap::RecordBakeStep(VkCommandBuffer cmd) {
    Cache &back = m_Cache[1 - m_Front];
    const float texelWorld = back.half * 2.0f / float(m_CacheSize);
    const glm::vec2 origin = back.center - glm::vec2(back.half);

    if (m_BakeStep < TERRAIN_SLICES) {
        const uint32_t rows = m_CacheSize / TERRAIN_SLICES;
        TerrainBakePush push{ origin, texelWorld, m_BakeSeed, int32_t(rows * m_BakeStep), 0 };
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_TerrainPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_TerrainPipeLayout, 0, 1, &back.bakeSet, 0, nullptr);
        vkCmdPushConstants(cmd, m_TerrainPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, m_CacheSize / 8, (rows + 7) / 8, 1);
    } else if (texelWorld <= TREE_CELL / 2.0f) {
        // Tree dots (skipped when zoomed so far out that a tree cell is under 2 texels: they'd just fill the
        // forests solid at a big cost). Done after all terrain rows so no terrain slice paints over a dot.
        const int slice = m_BakeStep - TERRAIN_SLICES;
        const glm::ivec2 start = glm::ivec2(glm::floor(origin / TREE_CELL)) - 1;
        const int cellsPerAxis = int(std::ceil(back.half * 2.0f / TREE_CELL)) + 3;
        const int rowsPerSlice = (cellsPerAxis + TREE_SLICES - 1) / TREE_SLICES;
        const int firstRow = slice * rowsPerSlice;
        const int rowCount = std::min(rowsPerSlice, cellsPerAxis - firstRow);
        if (rowCount > 0) {
            TreeBakePush push{ origin, texelWorld, m_BakeSeed, start + glm::ivec2(0, firstRow), cellsPerAxis, rowCount };
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_TreePipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_TreePipeLayout, 0, 1, &back.bakeSet, 0, nullptr);
            vkCmdPushConstants(cmd, m_TreePipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            vkCmdDispatch(cmd, uint32_t(cellsPerAxis + 7) / 8, uint32_t(rowCount + 7) / 8, 1);
        }
    }
    ComputeBarrier(cmd);

    if (++m_BakeStep >= TERRAIN_SLICES + TREE_SLICES) {
        back.valid = true;
        m_CacheSeed = m_BakeSeed;
        m_Front = 1 - m_Front;
        m_BakeStep = -1;
    }
}

void Minimap::UpdateCache(VkCommandBuffer cmd, glm::vec2 center, float halfRange, float seed) {
    const float needHalf = halfRange * ROTATION_COVER;
    const float wantHalf = needHalf * CACHE_MARGIN;
    const Cache &front = m_Cache[m_Front];
    const float dist = MaxAbs(center - front.center);

    const bool covers = front.valid && m_CacheSeed == seed && dist + needHalf <= front.half;
    if (!covers) {
        // The view jumped (map opened, minimap click, big zoom out): the map has to be right this frame, so bake
        // it all now. Reuse a bake already in progress if it will cover the view.
        const Cache &back = m_Cache[1 - m_Front];
        const bool bakeCovers = m_BakeStep >= 0 && m_BakeSeed == seed && MaxAbs(center - back.center) + needHalf <= back.half &&
                                back.half <= wantHalf * 2.0f;
        if (!bakeCovers) StartBake(center, wantHalf, seed);
        while (m_BakeStep >= 0) RecordBakeStep(cmd);
        return;
    }

    // Start the next cache early (halfway to the edge, or after zooming in enough to look blurry) so it's ready
    // before the view leaves the current one
    const bool nearEdge = dist > (front.half - needHalf) * 0.5f;
    const bool blurry = front.half > wantHalf * 1.5f;
    if (m_BakeStep < 0 && (nearEdge || blurry)) StartBake(center, wantHalf, seed);
    if (m_BakeStep >= 0) RecordBakeStep(cmd);
}

void Minimap::Record(VkCommandBuffer cmd, glm::vec2 center, float halfRange, float seed, glm::vec2 forward, const FogOfWar &fog) {
    RefreshFog(fog, center, halfRange);
    m_ViewFog.RecordUpload(cmd);

    // Earlier frames' cache reads must finish before a bake overwrites that cache
    ComputeBarrier(cmd);
    UpdateCache(cmd, center, halfRange, seed);

    // Wait for last frame's ImGui read of the map before overwriting it
    VkMemoryBarrier mb{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 0, nullptr);

    const Cache &front = m_Cache[m_Front];
    ViewPush push{};
    push.center = center;
    push.forward = forward;
    push.cacheOrigin = front.center - glm::vec2(front.half);
    push.fogOrigin = m_ViewFog.GetOrigin();
    push.halfRange = halfRange;
    push.cacheInvSize = 1.0f / (front.half * 2.0f);
    push.fogInvSize = m_ViewFog.GetInvWorldSize();

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_ViewPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_ViewPipeLayout, 0, 1, &front.viewSet, 0, nullptr);
    vkCmdPushConstants(cmd, m_ViewPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, m_Size / 8, m_Size / 8, 1);

    // ImGui samples the map later this frame
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 0, nullptr);
}

void Minimap::Shutdown() {
    if (!m_Engine) return;
    m_ViewFog.Shutdown();
    VkDevice dev = m_Engine->GetDevice();
    for (VkPipeline p : { m_TerrainPipeline, m_TreePipeline, m_ViewPipeline }) vkDestroyPipeline(dev, p, nullptr);
    for (VkPipelineLayout l : { m_TerrainPipeLayout, m_TreePipeLayout, m_ViewPipeLayout }) vkDestroyPipelineLayout(dev, l, nullptr);
    vkDestroyDescriptorPool(dev, m_Pool, nullptr);   // frees its sets
    vkDestroyDescriptorSetLayout(dev, m_BakeSetLayout, nullptr);
    vkDestroyDescriptorSetLayout(dev, m_ViewSetLayout, nullptr);
    vkDestroySampler(dev, m_Sampler, nullptr);
    for (Cache &c : m_Cache) {
        vkDestroyImageView(dev, c.view, nullptr);
        vkDestroyImage(dev, c.image, nullptr);
        vkFreeMemory(dev, c.memory, nullptr);
    }
    vkDestroyImageView(dev, m_View, nullptr);
    vkDestroyImage(dev, m_Image, nullptr);
    vkFreeMemory(dev, m_Mem, nullptr);
    m_Engine = nullptr;
}
