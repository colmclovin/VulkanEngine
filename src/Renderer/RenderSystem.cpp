#include "RenderSystem.h"
#include "../Utils/Profiler.h"
#include "QuadRenderer.h"
#include "MeshRenderer.h"
#include "TreeRenderer.h"
#include "SkinnedMeshRenderer.h"
#include "TerrainRenderer.h"
#include "../Game/ChunkGenerator.h"
#include "ShadowMap.h"
#include "ShadowMapRenderer.h"
#include "DebugLineRenderer.h"
#include "ImGuiVulkanUtil.h"
#include "../Engine/VulkanEngine.h"
#include "../Audio/AudioEngine.h"
#include "../Helpers/DebugUI.h"
#include <iostream>
#include "../Utils/GameSettings.h"
#include "../Components/Components.h"
#include "../Rendering/LightingUBO.h"
#include "../World/DayNightCycle.h"
#include "../Rendering/Frustum.h"
#include <glm/glm.hpp>
#include "../Game/ChunkManager.h"
#include "../Rendering/ModelLoader.h"
#include "../Rendering/FogTexture.h"
#include "FogLayerRenderer.h"
#include <cfloat>
#include "../Utils/GpuNoiseMatch.h"
#include "../Rendering/TerrainMaterials.h"
#include <algorithm>
#include "../Rendering/TreeLod.h"
#include <glm/gtc/matrix_transform.hpp>

// The instanced forest tree. Its submeshes (bark, leaf cards...) each get their own draw; up to 4.
static const char *TREE_MODEL_PATH = "Assets/Models/Tree_01.glb";
RenderSystem::RenderSystem(VulkanEngine *engine) : m_Engine(engine) {
}

RenderSystem::~RenderSystem() {
    Shutdown();
}


void RenderSystem::Init(uint32_t terrainVertsPerChunk, uint32_t terrainIndicesPerChunk, uint32_t terrainMaxChunks) {
    std::cout << "RenderSystem initializing..." << std::endl;
    m_QuadRenderer = std::make_unique<QuadRenderer>(m_Engine);
    m_QuadRenderer->Init();
    

    m_ShadowMap = std::make_unique<ShadowMap>();
    m_ShadowMap->Create(m_Engine, 2048);

    m_FogTexture = std::make_unique<FogTexture>();
    m_FogTexture->Init(m_Engine);


    m_ShadowMapRenderer = std::make_unique<ShadowMapRenderer>(m_Engine);
    m_ShadowMapRenderer->Init();


    m_MeshRenderer = std::make_unique<MeshRenderer>(m_Engine);
    m_MeshRenderer->Init(m_ShadowMap.get(), m_FogTexture.get());

    m_SkinnedMeshRenderer = std::make_unique<SkinnedMeshRenderer>(m_Engine);
    m_SkinnedMeshRenderer->Init(m_ShadowMap.get());



    m_TerrainRenderer = std::make_unique<TerrainRenderer>(m_Engine);
    

    m_FogLayerRenderer = std::make_unique<FogLayerRenderer>(m_Engine);
    m_FogLayerRenderer->Init(m_FogTexture.get());


    m_TerrainMaterials = std::make_unique<TerrainMaterials>();
    m_TerrainMaterials->Init(m_Engine);
    m_TerrainRenderer->Init(terrainVertsPerChunk, terrainIndicesPerChunk, terrainMaxChunks,
                            m_ShadowMap.get(), m_FogTexture.get(), m_TerrainMaterials.get());
    m_TerrainRenderer->GetBufferPool()->InitializeSharedIndices();
    std::cout << "TerrainBufferPool sizing: vertsPerChunk=" << terrainVertsPerChunk << " indicesPerChunk=" << terrainIndicesPerChunk << std::endl;   // FIXED
   

    m_TreeMesh = ModelLoader::LoadModel(TREE_MODEL_PATH, m_Engine, m_MeshRenderer.get());
    // Instances are placed by their origin, so move the model's trunk base to (0, 0, 0): find the lowest
    // vertex, then average the vertices near it (the bottom of the trunk) for the horizontal center.
    {
        float minY = FLT_MAX;
        for (const Vertex &v : m_TreeMesh.Vertices) minY = std::min(minY, v.position.y);
        glm::vec2 trunkSum(0.0f);
        int trunkCount = 0;
        for (const Vertex &v : m_TreeMesh.Vertices)
            if (v.position.y < minY + 0.5f) { trunkSum += glm::vec2(v.position.x, v.position.z); trunkCount++; }
        glm::vec2 trunk = trunkCount ? trunkSum / float(trunkCount) : glm::vec2(0.0f);
        for (Vertex &v : m_TreeMesh.Vertices) v.position -= glm::vec3(trunk.x, minY, trunk.y);
    }
    // Cheaper versions of the tree for distant chunks; appended to the same vertex/index buffers
    std::vector<TreeSubmeshLods> treeLods = BuildTreeLods(m_TreeMesh);
    m_TreeMesh.UploadToGPU(m_Engine);

    std::vector<TreeSubmeshRenderInfo> treeSubmeshInfo;
    for (size_t i = 0; i < m_TreeMesh.SubMeshes.size(); i++) {
        const SubMesh &sub = m_TreeMesh.SubMeshes[i];
        TreeSubmeshRenderInfo info{};
        info.lods = treeLods[i];
        if (sub.materialIndex >= 0 && sub.materialIndex < static_cast<int>(m_TreeMesh.Materials.size())) {   // FIXED
            auto& mat = m_TreeMesh.Materials[sub.materialIndex];   // FIXED
            if (mat.texture) {
                info.textureView = mat.texture->imageView;
                info.textureSampler = mat.texture->sampler;
            }
        }
        treeSubmeshInfo.push_back(info);
    }
    uint32_t maxTreesPerChunk = 20;        // headroom above the 16 max candidates (4x4 grid) per chunk
    uint32_t maxTreeChunks = terrainMaxChunks;   // match terrain's chunk slot count, 1:1 allocation

    m_TreeRenderer = std::make_unique<TreeRenderer>(m_Engine);
    m_TreeRenderer->Init(maxTreesPerChunk, maxTreeChunks, m_ShadowMap.get(),
        m_TreeMesh.vertexBuffer, m_TreeMesh.indexBuffer, treeSubmeshInfo,
        m_MeshRenderer->GetDefaultTextureView(), m_MeshRenderer->GetDefaultTextureSampler(), m_FogTexture.get());

    m_ChunkGenerator = std::make_unique<ChunkGenerator>();
    m_ChunkGenerator->Init(m_Engine, m_TerrainRenderer->GetBufferPool(), m_TreeRenderer->GetBufferPool(), ChunkManager::CHUNK_VERTEX_RESOLUTION);

    m_DebugLineRenderer = std::make_unique<DebugLineRenderer>(m_Engine);
    m_DebugLineRenderer->Init();


    m_ImGuiVulkanUtil = std::make_unique<ImGuiVulkanUtil>(m_Engine);
    m_ImGuiVulkanUtil->Init(m_Engine->GetWindow(), m_Engine->GetInstance(), m_Engine->GetSwapChainFormat(), m_Engine->GetSwapChainImageCount());
        
    m_DebugUI = std::make_unique<DebugUI>();
    Profiler::Get().InitGpu(m_Engine);

    m_initialized = true;
    std::cout << "RenderSystem initialized with all subsystems" << std::endl;
}

// Picks the (up to) MAX_RIPPLES units/players standing in water closest to the focus point; moving ones make
// strong rings, standing ones faint ones.

void RenderSystem::UpdateWaterRipples(entt::registry &registry, glm::vec3 focusPoint, float seed) {
    struct Candidate { float distSq; glm::vec4 ripple; };
    std::vector<Candidate> inWater;
    std::unordered_map<entt::entity, glm::vec3> seen;

    auto view = registry.view<TransformComponent, TeamComponent>();
    for (auto e : view) {
        glm::vec3 pos = view.get<TransformComponent>(e).Position;
        seen[e] = pos;
        if (pos.y >= GpuNoiseMatch::WATER_LEVEL) continue;   // feet are dry
        if (GpuNoiseMatch::GetLakeWeight(pos.x, pos.z, seed) < GpuNoiseMatch::LAKE_WATER_MIN) continue;   // low ground, not a lake

        auto prev = m_RipplePrevPos.find(e);
        bool moving = prev != m_RipplePrevPos.end() && glm::length(glm::vec2(pos.x - prev->second.x, pos.z - prev->second.z)) > 0.001f;
        float strength = moving ? 1.0f : 0.25f;
        glm::vec2 d(pos.x - focusPoint.x, pos.z - focusPoint.z);
        inWater.push_back({ glm::dot(d, d), glm::vec4(pos.x, pos.z, strength, 0.0f) });
    }
    m_RipplePrevPos = std::move(seen);

    std::sort(inWater.begin(), inWater.end(), [](const Candidate &a, const Candidate &b) { return a.distSq < b.distSq; });
    glm::vec4 ripples[TerrainRenderer::MAX_RIPPLES]{};
    for (size_t i = 0; i < inWater.size() && i < TerrainRenderer::MAX_RIPPLES; i++) ripples[i] = inWater[i].ripple;
    m_TerrainRenderer->SetRipples(ripples);
}

PauseMenuAction RenderSystem::RenderFrame(const FrameContext &ctx, bool isPaused) {
    entt::registry &registry = ctx.registry;
    Camera3D &camera = ctx.camera;
    GameSettings &settings = ctx.settings;
    DayNightCycle &dayNightCycle = ctx.dayNight;
    ChunkManager &chunkManager = ctx.chunks;
    const entt::entity player = ctx.player;
    m_Engine->SetClearColor(settings.clearColor);

    glm::vec3 focusPoint = registry.valid(player) ? registry.get<TransformComponent>(player).Position : glm::vec3(0.0f);
    const GraphicsSettings &gfx = settings.graphics;
    float shadowDistance = glm::clamp(gfx.shadowDistance, 50.0f, 500.0f);
    float dynamicOrthoSize = glm::clamp(camera.GetIsoDistance() * 3.0f, std::min(100.0f, shadowDistance), shadowDistance);
    glm::mat4 lightSpaceMatrix = dayNightCycle.GetLightSpaceMatrix(focusPoint, dynamicOrthoSize, 1.0f, 1000.0f);
    Frustum lightFrustum = Frustum::FromViewProj(lightSpaceMatrix);

    // NEW — compute the camera frustum here, early, before BeginFrame's lambda runs
    VkExtent2D extent = m_Engine->GetSwapChainExtent();
    float aspect = static_cast<float>(extent.width) / extent.height;
    glm::mat4 view = camera.GetActiveViewMatrix();
    glm::mat4 proj = camera.GetProjectionMatrix(aspect);
    Frustum cameraFrustum = Frustum::FromViewProj(proj * view);

    TreeCullParams treeCull;
    treeCull.eye = camera.GetEyePosition();
    treeCull.focus = camera.GetMode() == Camera3D::Mode::FreeFly ? treeCull.eye : camera.GetIsoTarget();
    treeCull.lod1Distance = std::max(gfx.treeDetailDistance, 1.0f);
    treeCull.lod2Distance = treeCull.lod1Distance * 2.5f;
    treeCull.maxDrawDistance = gfx.treeDrawDistance;
    treeCull.minLod = 0;
    // Shadows are small and soft: they can use a coarser tree than the one drawn on screen
    int treeShadowMinLod = -1;   // off
    switch (gfx.treeShadows) {
    case GraphicsSettings::ShadowsLow:    treeShadowMinLod = 2; break;
    case GraphicsSettings::ShadowsMedium: treeShadowMinLod = 1; break;
    case GraphicsSettings::ShadowsHigh:   treeShadowMinLod = 0; break;
    default: break;
    }

    std::vector<PointLight> activeLights;
    auto lightView = registry.view<TransformComponent, PointLightComponent>();
    for (auto entity : lightView) {
        auto& lightComp = lightView.get<PointLightComponent>(entity);
        if (!lightComp.active) continue;
        auto& transform = lightView.get<TransformComponent>(entity);

        PointLight pl;
        pl.position = glm::vec4(transform.Position, lightComp.range);
        pl.color = glm::vec4(lightComp.color, lightComp.intensity);
        activeLights.push_back(pl);
        if (activeLights.size() >= MAX_POINT_LIGHTS) break;
    }

    bool began = m_Engine->BeginFrame([&](VkCommandBuffer cmd) {
        Profiler &prof = Profiler::Get();
        prof.GpuFrameBegin(cmd, m_Engine->GetCurrentFrameIndex());
        m_FogTexture->RecordUpload(cmd);   // fog changes since last frame (filled on the CPU, copied here)
        prof.GpuMark(cmd, "Fog texture upload");
        {
            // Generate newly requested chunks first
            PROFILE_CPU("Rec: chunk generation");
            chunkManager.RecordPendingGeneration(cmd, m_ChunkGenerator.get(), m_TerrainRenderer.get(), m_TreeRenderer.get(),
                                                 settings.terrain, ctx.world.depletionMap, ctx.world.removedTrees);
        }
        prof.GpuMark(cmd, "Chunk + tree generation");
        {
            PROFILE_CPU("Rec: minimap / map");
            if (m_PreRenderCallback) m_PreRenderCallback(cmd);
        }
        prof.GpuMark(cmd, "Minimap / map");
        {
            // Before the shadow pass: the tree shadow draws read the light-view cull results
            PROFILE_CPU("Rec: culling");
            m_TerrainRenderer->RecordCullingPass(cmd, cameraFrustum);   // compute pass, before vkCmdBeginRendering
            prof.GpuMark(cmd, "Cull: terrain");
            m_TreeRenderer->RecordCullingPass(cmd, cameraFrustum, lightFrustum, treeCull, treeShadowMinLod);
            prof.GpuMark(cmd, "Cull: trees");
        }
        {
            PROFILE_CPU("Rec: shadow pass");
            m_ShadowMapRenderer->BeginShadowPass(*m_ShadowMap);
            m_ShadowMapRenderer->RenderStatic(registry, lightSpaceMatrix);
            prof.GpuMark(cmd, "Shadows: static meshes");
            m_SkinnedMeshRenderer->RenderShadowPass(registry, lightSpaceMatrix);
            prof.GpuMark(cmd, "Shadows: skinned");
            m_TreeRenderer->RecordShadowPass(cmd, lightSpaceMatrix);
            m_ShadowMapRenderer->EndShadowPass(*m_ShadowMap);
            prof.GpuMark(cmd, "Shadows: trees");
        }
        });

    if (!began) {
        std::cout << "BeginFrame returned false!" << std::endl;
        return PauseMenuAction::None;
    }

    VkCommandBuffer frameCmd = m_Engine->GetCurrentCommandBuffer();
    Profiler &prof = Profiler::Get();
    prof.GpuMark(frameCmd, "Begin main pass (clear)");

    m_ImGuiVulkanUtil->NewFrame();
    m_DebugUI->SetBeltNetwork(&ctx.world.belts);
    m_DebugUI->SetPowerNetwork(&ctx.world.power);
    m_DebugUI->DrawTileInfo(registry, ctx.world, settings, m_Cursor);
    m_DebugUI->Draw(registry, this, &camera, settings, &ctx.audio, ctx.player, ctx.inspected, ctx.selectedItem, ctx.world.techState);
    if (m_SelActive) {
        ImVec2 a(m_SelA.x, m_SelA.y), b(m_SelB.x, m_SelB.y);
        auto* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled(a, b, IM_COL32(80, 200, 120, 40));
        dl->AddRect(a, b, IM_COL32(80, 200, 120, 255));
    }
    {
        PROFILE_CPU("Build UI (HUD, map input)");
        if (m_UICallback) m_UICallback();
    }
    prof.DrawWindow();

    m_TerrainRenderer->ProcessPendingFrees();
    m_TreeRenderer->ProcessPendingFrees();
    m_TerrainRenderer->SetFogFloor(FogLayerRenderer::GetGroundFloor());
    m_TerrainRenderer->SetSeed((float)settings.terrain.seed);
    UpdateWaterRipples(registry, focusPoint, (float)settings.terrain.seed);
    m_TerrainRenderer->RecordDraw(frameCmd, camera, dayNightCycle, lightSpaceMatrix, activeLights, settings.wireframeMode);
    prof.GpuMark(frameCmd, "Terrain");
    m_TreeRenderer->RecordDraw(frameCmd, camera, dayNightCycle, lightSpaceMatrix, activeLights);
    prof.GpuMark(frameCmd, "Trees");
    {
        PROFILE_CPU("Rec: meshes");
        SubmitBeltItems(ctx, cameraFrustum);
        m_MeshRenderer->Render(registry, camera, settings.wireframeMode, dayNightCycle, lightSpaceMatrix, activeLights);
        prof.GpuMark(frameCmd, "Meshes");
        m_SkinnedMeshRenderer->Render(registry, camera, settings.wireframeMode, dayNightCycle, lightSpaceMatrix, activeLights);
        prof.GpuMark(frameCmd, "Skinned meshes");
    }

    m_TerrainRenderer->RecordWater(frameCmd);   // transparent: after everything solid
    prof.GpuMark(frameCmd, "Water");
    m_FogLayerRenderer->Record(frameCmd, proj * view, camera.GetEyePosition(),
                               dayNightCycle.GetSunDirection(), dayNightCycle.GetSunColor(), dayNightCycle.GetAmbientIntensity());
    prof.GpuMark(frameCmd, "Fog clouds");

    m_QuadRenderer->Render(registry);

    PauseMenuAction pauseAction = PauseMenuAction::None;
    if (isPaused) {
        pauseAction = m_DebugUI->DrawPauseMenu(settings, ctx.showOptionsInPause);
    }

    m_DebugLineRenderer->BeginFrame();

    float frameDt = 1.0f / 60.0f; // or pass the real deltaTime in
    for (auto &t : m_Tracers) {
        m_DebugLineRenderer->AddLine(t.a, t.b, glm::vec3(1.0f, 0.9f, 0.3f));
        t.ttl -= frameDt;
    }
    m_Tracers.erase(std::remove_if(m_Tracers.begin(), m_Tracers.end(),
                                   [](const Tracer &t) { return t.ttl <= 0.0f; }),
                    m_Tracers.end());


    {
        PROFILE_CPU("Rec: world overlay");
        WorldOverlay::Draw(*m_DebugLineRenderer, registry, ctx.world.power, m_Cursor, ctx.inspected, ctx.selectedItem,
                           (float)settings.terrain.seed, cameraFrustum);
    }
    for (const auto &a : m_FrameArrows) {
        glm::vec3 d = a.to - a.from;
        d.y = 0.0f;
        float len = glm::length(d);
        if (len < 1e-4f) continue;
        d /= len;
        const glm::vec3 side(-d.z, 0.0f, d.x), up(0.0f, 1.0f, 0.0f);
        const float head = std::min(0.55f, len * 0.6f);
        // Lines are one pixel wide: draw a bundle of offset copies so the arrow reads as thick
        for (float o : { -0.06f, -0.03f, 0.0f, 0.03f, 0.06f }) {
            const glm::vec3 off = side * o, offUp = up * o;
            m_DebugLineRenderer->AddLine(a.from + off, a.to + off, a.color);
            m_DebugLineRenderer->AddLine(a.from + offUp, a.to + offUp, a.color);
            // Filled-looking head: lines from the tip to points across its base
            const glm::vec3 base = a.to - d * head;
            const float t = (o + 0.06f) / 0.12f;   // 0..1
            m_DebugLineRenderer->AddLine(a.to + offUp, glm::mix(base - side * head * 0.7f, base + side * head * 0.7f, t) + offUp, a.color);
        }
        m_DebugLineRenderer->AddLine(a.to - d * head - side * head * 0.7f, a.to - d * head + side * head * 0.7f, a.color);
    }
    m_FrameArrows.clear();

    auto selView = registry.view<TransformComponent, SelectableComponent>();
    for (auto e : selView) {
        if (!selView.get<SelectableComponent>(e).isSelected) continue;
        glm::vec3 p = selView.get<TransformComponent>(e).Position;
        auto *st = registry.try_get<StanceComponent>(e);
        glm::vec3 col = (st && st->stance == Stance::HoldFire) ? glm::vec3(1.0f, 0.85f, 0.2f) : glm::vec3(0.2f, 1.0f, 0.4f);
        m_DebugLineRenderer->AddBox(p + glm::vec3(-1.5f, 0.2f, -1.5f), p + glm::vec3(1.5f, 0.4f, 1.5f), col);
    }
    auto teamView = registry.view<TransformComponent, TeamComponent, HealthComponent>();
    for (auto e : teamView) {
        if (teamView.get<TeamComponent>(e).team == 0) continue;
        glm::vec3 p = teamView.get<TransformComponent>(e).Position;
        m_DebugLineRenderer->AddBox(p + glm::vec3(-1.5f, 0.2f, -1.5f), p + glm::vec3(1.5f, 0.4f, 1.5f), glm::vec3(1.0f, 0.0f, 0.0f));
    }


    if (settings.showBoundsDebug) {
        auto view = registry.view<TransformComponent, BoundsComponent>();
        for (auto entity : view) {
            auto& t = view.get<TransformComponent>(entity);
            auto& b = view.get<BoundsComponent>(entity);
            glm::vec3 center = t.Position + glm::vec3(0, b.halfExtents.y, 0);
            m_DebugLineRenderer->AddBox(center - b.halfExtents, center + b.halfExtents, glm::vec3(0, 1, 0));
        }

        // MOVED HERE — correct block
        if (registry.valid(player)) {
            auto& playerTransform = registry.get<TransformComponent>(player);
            ChunkCoord playerChunk = ChunkManager::WorldToChunkCoord(playerTransform.Position);
            auto treeSlotOpt = chunkManager.GetTreeSlotForChunk(playerChunk);

            if (treeSlotOpt.has_value()) {
                auto treeInstances = m_TreeRenderer->ReadBackChunkInstances(*treeSlotOpt);
                for (auto& instance : treeInstances) {
                    if (ctx.world.removedTrees.IsRemoved(playerChunk, instance.gridIndex)) continue;
                    glm::vec3 boxMin = instance.position + glm::vec3(-0.6f, 0.0f, -0.6f);
                    glm::vec3 boxMax = instance.position + glm::vec3(0.6f, 3.0f, 0.6f);
                    m_DebugLineRenderer->AddBox(boxMin, boxMax, glm::vec3(1.0f, 0.0f, 1.0f));
                }
            }
        }
    }

    if (settings.showGridDebug) {
        float gridSize = settings.terrain.cellSize;
        float worldW = settings.terrain.gridWidth * gridSize;
        float worldD = settings.terrain.gridDepth * gridSize;
        for (float x = 0; x <= worldW; x += gridSize) {
            m_DebugLineRenderer->AddLine({ x, 0.1f, 0 }, { x, 0.1f, worldD }, glm::vec3(0.5f));
        }
        for (float z = 0; z <= worldD; z += gridSize) {
            m_DebugLineRenderer->AddLine({ 0, 0.1f, z }, { worldW, 0.1f, z }, glm::vec3(0.5f));
        }
    }

    m_DebugLineRenderer->Render(camera, aspect);   // always runs once per frame
    prof.GpuMark(frameCmd, "Quads + debug lines");

    m_ImGuiVulkanUtil->RenderDrawData(frameCmd);
    prof.GpuMark(frameCmd, "ImGui");
    m_Engine->EndFrame();


     return pauseAction;
}

void RenderSystem::Shutdown() {
	if (!m_initialized) {
		return;
	}
    Profiler::Get().ShutdownGpu();
    if (m_QuadRenderer) {
        m_QuadRenderer->Shutdown();
        m_QuadRenderer.reset();
    }
    if (m_ImGuiVulkanUtil) {           
        m_ImGuiVulkanUtil->Shutdown();
        m_ImGuiVulkanUtil.reset();
    }
    if (m_MeshRenderer) {
        m_MeshRenderer->Shutdown();
    }
    if (m_SkinnedMeshRenderer) {
        m_SkinnedMeshRenderer->Shutdown();
    }
    if (m_FogLayerRenderer) {
        m_FogLayerRenderer->Shutdown();
    }
    if (m_ChunkGenerator) m_ChunkGenerator->Shutdown();
    if (m_TreeRenderer) m_TreeRenderer->Shutdown();
    if (m_TerrainRenderer) m_TerrainRenderer->Shutdown();
    if (m_DebugLineRenderer) m_DebugLineRenderer->Shutdown();
    m_TreeMesh.DestroyGPUResources(m_Engine->GetDevice());
    if (m_FogTexture) m_FogTexture->Shutdown();
    if (m_TerrainMaterials) m_TerrainMaterials->Destroy(m_Engine->GetDevice());
    if (m_ShadowMapRenderer) m_ShadowMapRenderer->Shutdown();
    if (m_ShadowMap) m_ShadowMap->Destroy(m_Engine->GetDevice());


    m_initialized = false;
    std::cout << "RenderSystem shut down" << std::endl;
}

DebugUI* RenderSystem::GetDebugUI() const {
    return m_DebugUI.get();
}
ImGuiVulkanUtil *RenderSystem::GetImGuiUtil() const {
    return m_ImGuiVulkanUtil.get();
}
// Items riding belts: no entities, just one instanced draw per item kind
void RenderSystem::SubmitBeltItems(const FrameContext &ctx, const Frustum &frustum) {
    PROFILE_CPU("Rec: belt items");
    static std::vector<BeltNetwork::ItemInstance> items;
    items.clear();
    ctx.world.belts.CollectVisibleItems(frustum, items);
    if (items.empty()) return;

    std::unordered_map<Mesh *, std::vector<MeshRenderer::InstanceData>> groups;
    std::unordered_map<ItemId, Mesh *> meshFor;
    constexpr float ITEM_SCALE = 0.3f;
    for (const auto &it : items) {
        auto found = meshFor.find(it.item);
        if (found == meshFor.end()) {
            auto mesh = ItemDatabase::GetWorldMesh(it.item, m_Engine, m_MeshRenderer.get());
            found = meshFor.emplace(it.item, mesh.get()).first;   // GetWorldMesh caches, so the mesh outlives this frame
        }
        if (!found->second) continue;
        MeshRenderer::InstanceData d;
        d.model = glm::translate(glm::mat4(1.0f), it.position) * glm::scale(glm::mat4(1.0f), glm::vec3(ITEM_SCALE));
        d.tintColor = glm::vec4(1.0f);
        groups[found->second].push_back(d);
    }
    std::vector<std::pair<Mesh *, std::vector<MeshRenderer::InstanceData>>> list;
    list.reserve(groups.size());
    for (auto &[mesh, inst] : groups) list.emplace_back(mesh, std::move(inst));
    m_MeshRenderer->SetExtraInstances(std::move(list));
}
