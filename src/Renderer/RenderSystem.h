#pragma once
#include <memory>
#include <unordered_map>
#include <glm/glm.hpp>
#include <entt/entt.hpp>
#include "../Game/ItemDatabase.h"
#include "../Game/TechState.h"
#include "../Helpers/PauseMenuAction.h"
#include "../World/DayNightCycle.h"
#include "../Game/ChunkManager.h"
#include "../Game/WorldState.h"
#include "../Rendering/WorldOverlay.h"
#include "../Rendering/Mesh.h"
#include <functional>


class VulkanEngine;
class QuadRenderer;
class SkinnedMeshRenderer;
class ShadowMap;
class ShadowMapRenderer;
class ChunkGenerator;
class ImGuiVulkanUtil;
class AudioEngine;
//class ResourceManager;
class TreeRenderer;
class FogLayerRenderer;
class MeshRenderer;
class DebugLineRenderer;
class TerrainRenderer;
class Camera3D;
class DebugUI;
struct GameSettings;
class FogTexture;
class TerrainMaterials;

// Everything the game hands the renderer each frame (scene, camera, and the state the debug UI edits)
struct FrameContext {
    entt::registry &registry;
    Camera3D &camera;
    GameSettings &settings;
    AudioEngine &audio;
    WorldState &world;
    DayNightCycle &dayNight;
    ChunkManager &chunks;
    entt::entity player;
    entt::entity inspected;
    ItemId &selectedItem;
    bool &showOptionsInPause;
};

class RenderSystem {

public:
    RenderSystem(VulkanEngine *engine);
    ~RenderSystem();

    void Init(uint32_t terrainVertsPerChunk, uint32_t terrainIndicesPerChunk, uint32_t terrainMaxChunks);
    // isPaused draws the pause menu on top and returns the button the player picked
    PauseMenuAction RenderFrame(const FrameContext &ctx, bool isPaused);
    void Shutdown();

    //ResourceManager *GetResourceManager() const { return m_ResourceManager.get(); }
    MeshRenderer *GetMeshRenderer() const { return m_MeshRenderer.get(); }
    SkinnedMeshRenderer *GetSkinnedMeshRenderer() const { return m_SkinnedMeshRenderer.get(); }
    ShadowMapRenderer* GetShadowMapRenderer() const { return m_ShadowMapRenderer.get(); }
    QuadRenderer *GetQuadRenderer() const { return m_QuadRenderer.get(); }
    DebugLineRenderer *GetDebugLineRenderer() const { return m_DebugLineRenderer.get(); }
    ChunkGenerator* GetChunkGenerator() const { return m_ChunkGenerator.get(); }
    TerrainRenderer* GetTerrainRenderer() const { return m_TerrainRenderer.get(); }
    FogLayerRenderer *GetFogLayerRenderer() const { return m_FogLayerRenderer.get(); };
    TreeRenderer* GetTreeRenderer() const { return m_TreeRenderer.get(); }
    DebugUI* GetDebugUI() const;
    ImGuiVulkanUtil *GetImGuiUtil() const;
    void SetSelectionRect(bool active, glm::vec2 a, glm::vec2 b) { m_SelActive = active; m_SelA = a; m_SelB = b; }
    FogTexture *GetFogTexture() const { return m_FogTexture.get(); }
    // Arrows drawn for one frame (building ports while placing)
    struct DebugArrow {
        glm::vec3 from, to, color;
    };
    void SetFrameArrows(std::vector<DebugArrow> arrows) { m_FrameArrows = std::move(arrows); }
    void SetCursorState(const CursorState &cursor) { m_Cursor = cursor; }
    //void SetUICallback(std::function<void()> cb) { m_UICallback = std::move(cb); }
    void SetPreRenderCallback(std::function<void(VkCommandBuffer)> cb) { m_PreRenderCallback = std::move(cb); }
    void SetUICallback(std::function<void()> cb) { m_UICallback = std::move(cb); }
    void AddTracer(glm::vec3 a, glm::vec3 b) { m_Tracers.push_back({ a, b, 0.15f }); }


private:
    struct Tracer {
        glm::vec3 a, b;
        float ttl;
    };
    std::vector<Tracer> m_Tracers;

    VulkanEngine *m_Engine = nullptr;
    Mesh m_TreeMesh;
    //std::function<void()> m_UICallback;
    std::function<void(VkCommandBuffer)> m_PreRenderCallback;
    std::function<void()> m_UICallback;
    // Rendering subsystems
    //std::unique_ptr<ResourceManager> m_ResourceManager;
    std::unique_ptr<MeshRenderer> m_MeshRenderer;
    std::unique_ptr<SkinnedMeshRenderer> m_SkinnedMeshRenderer;
    std::unique_ptr<ChunkGenerator> m_ChunkGenerator;
    std::unique_ptr<ShadowMap> m_ShadowMap;
    std::unique_ptr<ShadowMapRenderer> m_ShadowMapRenderer;
    std::unique_ptr<QuadRenderer> m_QuadRenderer;
    std::unique_ptr<TerrainRenderer> m_TerrainRenderer;
    std::unique_ptr<TerrainMaterials> m_TerrainMaterials;

    // Water ripples: where each unit was last frame, to tell walking from standing still
    void UpdateWaterRipples(entt::registry &registry, glm::vec3 focusPoint, float seed);
    std::unordered_map<entt::entity, glm::vec3> m_RipplePrevPos;
    std::unique_ptr<TreeRenderer> m_TreeRenderer;
    std::unique_ptr<DebugLineRenderer> m_DebugLineRenderer;
	std::unique_ptr<ImGuiVulkanUtil> m_ImGuiVulkanUtil;
    std::unique_ptr<FogLayerRenderer> m_FogLayerRenderer;
    std::unique_ptr<FogTexture> m_FogTexture;
    std::unique_ptr<DebugUI> m_DebugUI;
    std::vector<DebugArrow> m_FrameArrows;
    CursorState m_Cursor;
    void SubmitBeltItems(const FrameContext &ctx, const struct Frustum &frustum);
    bool m_initialized = false;
    bool m_SelActive = false;
    glm::vec2 m_SelA{}, m_SelB{};
};