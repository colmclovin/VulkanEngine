#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include "../Game/ItemDatabase.h"
#include "../World/PlacementGrid.h"

class DebugLineRenderer;
class PowerNetwork;
struct Frustum;

// What the mouse is doing this frame (filled by Game, drawn by WorldOverlay)
struct CursorState {
    bool valid = false;               // false while the mouse is over UI
    glm::vec3 ground{ 0.0f };         // terrain point under the mouse
    GridCoord cell{};                 // grid cell under the mouse
    entt::entity hovered = entt::null;   // building under the mouse
    float pickupProgress = 0.0f;      // 0..1 while right mouse is held on a building
    bool *tileInfoOpen = nullptr;     // the tile info window (points into Game)
    GridCoord inspectedCell{};        // the ground cell last clicked
};

// Lines drawn on the world each frame: power wires, supply areas, power status, cursor and selection markers
namespace WorldOverlay {
void Draw(DebugLineRenderer &lines, entt::registry &registry, const PowerNetwork &power, const CursorState &cursor,
          entt::entity inspected, ItemId selectedItem, float seed, const Frustum &frustum);

// Does this item use or make power (show supply areas while holding it)?
bool IsPowerItem(ItemId item);
} // namespace WorldOverlay
