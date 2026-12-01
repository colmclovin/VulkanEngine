#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <optional>
#include <vulkan/vulkan.h>
#include "../Rendering/Minimap.h"

class Camera3D;
class FogOfWar;
class NestManager;
class VulkanEngine;
struct ImDrawList;

// In-game ImGui overlays: world-space health bars, the minimap / full-screen map, and the game-over panel.
class GameHUD {
public:
    enum class GameOverChoice { None, LoadLastSave, MainMenu };

    void Init(VulkanEngine *engine) {
        m_Minimap.Init(engine, MINIMAP_TEXTURE_SIZE);
        m_FullMap.Init(engine, FULL_MAP_TEXTURE_SIZE);
    }
    void Shutdown() {
        m_Minimap.Shutdown();
        m_FullMap.Shutdown();
    }
    // Renders whichever map is showing; call from the pre-render callback (before the main pass)
    void RecordMinimap(VkCommandBuffer cmd, int seed, const FogOfWar &fog) {
        if (m_FullMapOpen) m_FullMap.Record(cmd, m_FullMapCenter, m_FullMapRange, (float)seed, m_MapForward, fog);
        else m_Minimap.Record(cmd, GetMinimapCenter(), m_MinimapRange, (float)seed, m_MapForward, fog);
    }

    // Where the minimap is centered when the player isn't dragging it (the player, or the RTS camera)
    void SetMinimapFocus(glm::vec2 worldXZ) { m_MinimapCenter = worldXZ; }
    // World XZ direction shown as "up" on the maps — pass the camera's facing so they turn with it
    void SetMinimapForward(glm::vec2 forwardXZ) { m_MapForward = glm::normalize(forwardXZ); }

    // Full-screen map (M). Opens centered where the minimap is.
    void ToggleFullMap();
    bool IsFullMapOpen() const { return m_FullMapOpen; }

    void DrawHealthBars(entt::registry &registry, const Camera3D &camera, float aspect);

    // Draws the minimap, or the full-screen map when it's open. Returns a world XZ point if the player
    // right-clicked the map to send selected units there.
    std::optional<glm::vec2> DrawMinimap(entt::registry &registry, Camera3D &camera, const FogOfWar &fog,
                                         const NestManager &nests, bool hasSelection);

    GameOverChoice DrawGameOver();

private:
    // A map drawn on screen: world square [center +- halfRange] (rotated by m_MapForward) shown in a
    // square of side `size` pixels at `min`
    struct MapView {
        glm::vec2 center;
        float halfRange;
        glm::vec2 min;
        float size;
    };
    glm::vec2 WorldToScreen(const MapView &view, glm::vec2 world) const;
    glm::vec2 ScreenToWorld(const MapView &view, glm::vec2 screen) const;
    // Units, buildings, nests, camera marker and north marker on top of the map texture
    void DrawMapOverlays(ImDrawList *dl, const MapView &view, entt::registry &registry, const Camera3D &camera,
                         const FogOfWar &fog, const NestManager &nests) const;
    std::optional<glm::vec2> DrawFullMap(entt::registry &registry, Camera3D &camera, const FogOfWar &fog,
                                         const NestManager &nests, bool hasSelection);

    // Minimap edge length as a fraction of the window height (clamped to a sensible pixel range)
    static constexpr float MINIMAP_SCREEN_FRACTION = 0.33f;
    static constexpr float MINIMAP_MIN_SIZE_PX = 220.0f;
    static constexpr float MINIMAP_MAX_SIZE_PX = 520.0f;
    static constexpr float MINIMAP_MIN_RANGE = 50.0f;
    static constexpr float MINIMAP_MAX_RANGE = 2000.0f;
    static constexpr uint32_t MINIMAP_TEXTURE_SIZE = 512;

    static constexpr float FULL_MAP_SCREEN_FRACTION = 0.9f;   // of the smaller window dimension
    static constexpr float FULL_MAP_MIN_RANGE = 100.0f;
    static constexpr float FULL_MAP_MAX_RANGE = 3000.0f;
    static constexpr uint32_t FULL_MAP_TEXTURE_SIZE = 1024;

    glm::vec2 GetMinimapCenter() const { return m_MinimapDragging ? m_MinimapDragCenter : m_MinimapCenter; }
    glm::vec2 MapRight() const { return glm::vec2(-m_MapForward.y, m_MapForward.x); }
    // Offset from the map center in world units <-> (right, down) offset on the map. Must match minimap.comp.
    glm::vec2 WorldToMapOffset(glm::vec2 worldOffset) const {
        return glm::vec2(glm::dot(worldOffset, MapRight()), -glm::dot(worldOffset, m_MapForward));
    }
    glm::vec2 MapToWorldOffset(glm::vec2 mapOffset) const { return MapRight() * mapOffset.x - m_MapForward * mapOffset.y; }

    glm::vec2 m_MapForward{ 0.0f, -1.0f }; // north (-Z) up until the camera tells us otherwise

    Minimap m_Minimap;
    float m_MinimapRange = 150.0f;   // half-width in world units
    glm::vec2 m_MinimapCenter{};
    glm::vec2 m_MinimapDragCenter{}; // center locked when a drag starts, so the map doesn't slide under the cursor
    bool m_MinimapDragging = false;

    Minimap m_FullMap;
    bool m_FullMapOpen = false;
    glm::vec2 m_FullMapCenter{};
    float m_FullMapRange = 800.0f;
    bool m_FullMapDragging = false;
    bool m_FullMapDragMoved = false;
    glm::vec2 m_FullMapDragStartMouse{};
    glm::vec2 m_FullMapDragStartCenter{};
};
