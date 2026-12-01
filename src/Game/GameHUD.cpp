#include "GameHUD.h"
#include <algorithm>
#include <cmath>
#include <imgui/imgui.h>
#include "../Components/Components.h"
#include "Camera3D.h"
#include "EntityFactory.h"
#include "FogOfWar.h"
#include "NestManager.h"

void GameHUD::DrawHealthBars(entt::registry &registry, const Camera3D &camera, float aspect) {
    ImGuiIO &io = ImGui::GetIO();
    const glm::vec2 displaySize(io.DisplaySize.x, io.DisplaySize.y);
    const glm::mat4 viewProj = camera.GetViewProjection(aspect);
    auto *dl = ImGui::GetBackgroundDrawList();

    auto view = registry.view<TransformComponent, HealthComponent>();
    for (auto e : view) {
        auto &hp = view.get<HealthComponent>(e);
        if (hp.current >= hp.max) continue; // only show damaged things

        auto screen = Camera3D::ProjectToScreen(viewProj, view.get<TransformComponent>(e).Position + glm::vec3(0, 3.0f, 0), displaySize);
        if (!screen) continue;
        ImVec2 s(screen->x, screen->y);
        float frac = glm::clamp(hp.current / hp.max, 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(s.x - 20, s.y), ImVec2(s.x + 20, s.y + 4), IM_COL32(40, 40, 40, 200));
        dl->AddRectFilled(ImVec2(s.x - 20, s.y), ImVec2(s.x - 20 + 40 * frac, s.y + 4), IM_COL32(220, 60, 60, 255));
    }
}

// ============================================================================
// Shared map drawing
// ============================================================================

// The map is rotated so the camera's forward is up (see minimap.comp)
glm::vec2 GameHUD::WorldToScreen(const MapView &view, glm::vec2 world) const {
    glm::vec2 uv = WorldToMapOffset(world - view.center) / (view.halfRange * 2.0f) + 0.5f;
    return view.min + uv * view.size;
}

glm::vec2 GameHUD::ScreenToWorld(const MapView &view, glm::vec2 screen) const {
    glm::vec2 uv = (screen - view.min) / view.size;
    return view.center + MapToWorldOffset((uv - 0.5f) * (view.halfRange * 2.0f));
}

void GameHUD::DrawMapOverlays(ImDrawList *dl, const MapView &view, entt::registry &registry, const Camera3D &camera,
                              const FogOfWar &fog, const NestManager &nests) const {
    auto toScreen = [&](float wx, float wz) {
        glm::vec2 s = WorldToScreen(view, glm::vec2(wx, wz));
        return ImVec2(s.x, s.y);
    };
    auto outsideMap = [&](ImVec2 s, float pad = 0.0f) {
        return s.x + pad < view.min.x || s.y + pad < view.min.y || s.x - pad > view.min.x + view.size ||
               s.y - pad > view.min.y + view.size;
    };
    const float pxPerWorld = view.size / (view.halfRange * 2.0f);

    dl->PushClipRect(ImVec2(view.min.x, view.min.y), ImVec2(view.min.x + view.size, view.min.y + view.size), true);

    // Buildings (anything with bounds that isn't a unit or a pickup), once explored.
    // Drawn as their world-space footprint, which is a rotated rectangle on the map.
    auto placed = registry.view<TransformComponent, BoundsComponent>(entt::exclude<SelectableComponent, PickupComponent>);
    const float minHalfWorld = 1.5f / pxPerWorld;   // keep tiny buildings at least ~3px wide
    for (auto e : placed) {
        glm::vec3 p = placed.get<TransformComponent>(e).Position;
        if (fog.GetState(p.x, p.z) == FogOfWar::Unexplored) continue;
        glm::vec3 he = placed.get<BoundsComponent>(e).halfExtents;
        float hx = std::max(he.x, minHalfWorld), hz = std::max(he.z, minHalfWorld);
        ImVec2 s = toScreen(p.x, p.z);
        if (outsideMap(s, (hx + hz) * pxPerWorld)) continue;
        dl->AddQuadFilled(toScreen(p.x - hx, p.z - hz), toScreen(p.x + hx, p.z - hz), toScreen(p.x + hx, p.z + hz),
                          toScreen(p.x - hx, p.z + hz), IM_COL32(240, 170, 60, 255));
    }

    // Unit dots: own team always, other teams only where currently visible
    auto units = registry.view<TransformComponent, TeamComponent>();
    for (auto e : units) {
        glm::vec3 p = units.get<TransformComponent>(e).Position;
        bool friendly = units.get<TeamComponent>(e).team == EntityFactory::PLAYER_TEAM;
        if (!friendly && fog.GetState(p.x, p.z) != FogOfWar::Visible) continue;
        ImVec2 s = toScreen(p.x, p.z);
        if (outsideMap(s)) continue;
        dl->AddCircleFilled(s, 3.0f, friendly ? IM_COL32(80, 255, 120, 255) : IM_COL32(255, 70, 70, 255));
    }

    // Active enemy nests the player can currently see. Tier 0 = pale red, tier 4 = deep red; bigger dot for higher tier
    for (const auto &nest : nests.Nests()) {
        if (fog.GetState(nest.pos.x, nest.pos.y) != FogOfWar::Visible) continue;
        ImVec2 s = toScreen(nest.pos.x, nest.pos.y);
        if (outsideMap(s)) continue;
        int t = nest.tier;
        dl->AddCircleFilled(s, 3.0f + t, IM_COL32(255, 200 - t * 45, 200 - t * 45, 255));
    }

    // Camera marker
    glm::vec3 cam = camera.GetIsoTarget();
    ImVec2 cs = toScreen(cam.x, cam.z);
    dl->AddRect(ImVec2(cs.x - 5, cs.y - 5), ImVec2(cs.x + 5, cs.y + 5), IM_COL32(255, 255, 255, 255));

    dl->PopClipRect();

    // North marker on the map edge, so the world's fixed directions are still readable while the map turns
    glm::vec2 north = WorldToMapOffset(glm::vec2(0.0f, -1.0f)); // unit direction on the map
    float edge = view.size * 0.5f - 9.0f;
    float t = edge / std::max(std::abs(north.x), std::abs(north.y)); // push out to the square's border
    ImVec2 np(view.min.x + view.size * 0.5f + north.x * t, view.min.y + view.size * 0.5f + north.y * t);
    dl->AddCircleFilled(np, 8.0f, IM_COL32(0, 0, 0, 170));
    dl->AddText(ImVec2(np.x - ImGui::CalcTextSize("N").x * 0.5f, np.y - ImGui::GetTextLineHeight() * 0.5f),
                IM_COL32(255, 255, 255, 255), "N");

    dl->AddRect(ImVec2(view.min.x, view.min.y), ImVec2(view.min.x + view.size, view.min.y + view.size), IM_COL32(200, 200, 200, 255));
}

// ============================================================================
// Minimap (bottom-right corner)
// ============================================================================

std::optional<glm::vec2> GameHUD::DrawMinimap(entt::registry &registry, Camera3D &camera, const FogOfWar &fog,
                                              const NestManager &nests, bool hasSelection) {
    if (m_FullMapOpen) return DrawFullMap(registry, camera, fog, nests, hasSelection);

    ImGuiIO &io = ImGui::GetIO();
    const float size = glm::clamp(io.DisplaySize.y * MINIMAP_SCREEN_FRACTION, MINIMAP_MIN_SIZE_PX, MINIMAP_MAX_SIZE_PX);

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 10.0f, io.DisplaySize.y - 10.0f), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(size, size));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Minimap", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);

    ImGui::Image((ImTextureID)(uintptr_t)m_Minimap.GetImGuiTexture(), ImVec2(size, size));
    const ImVec2 imgMin = ImGui::GetItemRectMin();
    const bool hovered = ImGui::IsItemHovered();
    const MapView view{ GetMinimapCenter(), m_MinimapRange, glm::vec2(imgMin.x, imgMin.y), size };

    DrawMapOverlays(ImGui::GetWindowDrawList(), view, registry, camera, fog, nests);

    // Input: left-drag pans the camera, wheel zooms, right-click issues a move order
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_MinimapDragCenter = m_MinimapCenter; // lock before anything moves
        m_MinimapDragging = true;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_MinimapDragging = false;

    if (hovered && io.MouseWheel != 0.0f)
        m_MinimapRange = glm::clamp(m_MinimapRange * (io.MouseWheel > 0 ? 0.85f : 1.18f), MINIMAP_MIN_RANGE, MINIMAP_MAX_RANGE);

    // Clamp so dragging past the edge keeps the target on the map
    glm::vec2 mouse = glm::clamp(glm::vec2(io.MousePos.x, io.MousePos.y), view.min, view.min + glm::vec2(size));
    glm::vec2 world = ScreenToWorld(MapView{ GetMinimapCenter(), m_MinimapRange, view.min, size }, mouse);

    if (m_MinimapDragging) {
        if (camera.GetMode() != Camera3D::Mode::IsoRTS) camera.SetMode(Camera3D::Mode::IsoRTS);
        camera.SetIsoTarget(glm::vec3(world.x, 0.0f, world.y));
    }

    std::optional<glm::vec2> moveOrder;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hasSelection) moveOrder = world;

    ImGui::End();
    ImGui::PopStyleVar();
    return moveOrder;
}

// ============================================================================
// Full-screen map (M)
// ============================================================================

void GameHUD::ToggleFullMap() {
    m_FullMapOpen = !m_FullMapOpen;
    m_FullMapDragging = false;
    if (m_FullMapOpen) {
        m_FullMapCenter = GetMinimapCenter();
        m_FullMapRange = glm::clamp(std::max(m_FullMapRange, m_MinimapRange * 2.0f), FULL_MAP_MIN_RANGE, FULL_MAP_MAX_RANGE);
    }
}

std::optional<glm::vec2> GameHUD::DrawFullMap(entt::registry &registry, Camera3D &camera, const FogOfWar &fog,
                                              const NestManager &nests, bool hasSelection) {
    ImGuiIO &io = ImGui::GetIO();
    const float size = std::min(io.DisplaySize.x, io.DisplaySize.y) * FULL_MAP_SCREEN_FRACTION;

    // Dim the world behind the map
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 150));

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(size, size));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Map", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);

    ImGui::Image((ImTextureID)(uintptr_t)m_FullMap.GetImGuiTexture(), ImVec2(size, size));
    const ImVec2 imgMin = ImGui::GetItemRectMin();
    const bool hovered = ImGui::IsItemHovered();
    MapView view{ m_FullMapCenter, m_FullMapRange, glm::vec2(imgMin.x, imgMin.y), size };

    ImDrawList *dl = ImGui::GetWindowDrawList();
    DrawMapOverlays(dl, view, registry, camera, fog, nests);
    const char *help = "M: close   Drag: pan   Scroll: zoom   Click: move camera   Right-click: move units";
    dl->AddText(ImVec2(imgMin.x + 10.0f, imgMin.y + 10.0f), IM_COL32(255, 255, 255, 220), help);

    const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);

    // Wheel zooms around the point under the cursor, so that point stays put
    if (hovered && io.MouseWheel != 0.0f) {
        glm::vec2 before = ScreenToWorld(view, mouse);
        m_FullMapRange = glm::clamp(m_FullMapRange * (io.MouseWheel > 0 ? 0.85f : 1.18f), FULL_MAP_MIN_RANGE, FULL_MAP_MAX_RANGE);
        view.halfRange = m_FullMapRange;
        m_FullMapCenter += before - ScreenToWorld(view, mouse);
        view.center = m_FullMapCenter;
    }

    // Left button: drag pans the map; a click without dragging moves the camera there
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_FullMapDragging = true;
        m_FullMapDragMoved = false;
        m_FullMapDragStartMouse = mouse;
        m_FullMapDragStartCenter = m_FullMapCenter;
    }
    if (m_FullMapDragging) {
        glm::vec2 deltaPx = mouse - m_FullMapDragStartMouse;
        if (glm::length(deltaPx) > 4.0f) m_FullMapDragMoved = true;
        if (m_FullMapDragMoved)
            m_FullMapCenter = m_FullMapDragStartCenter - MapToWorldOffset(deltaPx * (m_FullMapRange * 2.0f / size));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (!m_FullMapDragMoved) {
                glm::vec2 world = ScreenToWorld(view, mouse);
                if (camera.GetMode() != Camera3D::Mode::IsoRTS) camera.SetMode(Camera3D::Mode::IsoRTS);
                camera.SetIsoTarget(glm::vec3(world.x, 0.0f, world.y));
            }
            m_FullMapDragging = false;
        }
    }

    std::optional<glm::vec2> moveOrder;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hasSelection) moveOrder = ScreenToWorld(view, mouse);

    ImGui::End();
    ImGui::PopStyleVar();
    return moveOrder;
}

GameHUD::GameOverChoice GameHUD::DrawGameOver() {
    GameOverChoice choice = GameOverChoice::None;
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("Game Over", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
    ImGui::Text("Your Catalyst was destroyed.");
    if (ImGui::Button("Load last save")) choice = GameOverChoice::LoadLastSave;
    ImGui::SameLine();
    if (ImGui::Button("Main menu")) choice = GameOverChoice::MainMenu;
    ImGui::End();
    return choice;
}
