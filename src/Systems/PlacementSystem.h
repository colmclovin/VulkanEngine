// PlacementSystem.h
#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <vector>
#include "../Game/ItemDatabase.h"
#include "../Game/Camera3D.h"
#include "../Utils/GameSettings.h"
#include "../World/PlacementGrid.h"

class VulkanEngine;
class MeshRenderer;

class PlacementSystem {
public:
	void Update(entt::registry& registry, entt::entity player, Camera3D& camera,
		ItemId selectedItem, const TerrainSettings& terrainSettings,
				float mouseX, float mouseY, float screenWidth, float screenHeight, float aspect, PlacementGrid &placementGrid, VulkanEngine *engine, MeshRenderer *meshRenderer);
	void TryConfirmPlacement(entt::registry &registry, entt::entity player, PlacementGrid &placementGrid, TerrainSettings settings);
	void CancelPlacement(entt::registry& registry);
	bool IsPlacing() const { return m_GhostEntity != entt::null || !m_BeltGhosts.empty(); }
	glm::vec3 SnapToGrid(glm::vec3 pos, float gridSize);
	void RotateGhost();
	glm::vec3 GetFacingFromRotation() const;

	// --- Belts: hold the place key and drag to lay a run; corners are automatic and the ends snap to ports.
	bool IsBeltMode() const { return m_PendingItem == ItemId::Belt; }
	void BeginBeltDrag();
	void EndBeltDrag(entt::registry &registry, entt::entity player, PlacementGrid &placementGrid);

	// Port arrows to draw this frame (buildings near the cursor, and the building being placed)
	struct PortMarker {
		glm::vec3 from, to;   // arrow points from -> to (out of an output port, into an input port)
		bool output;
	};
	const std::vector<PortMarker> &GetPortMarkers() const { return m_PortMarkers; }

private:
	struct BeltPlanTile {
		GridCoord cell;
		glm::ivec2 in, out;
		glm::vec3 position;
		bool blocked;
		entt::entity existingBelt;   // a belt already there gets re-pointed instead of a new one placed
	};

	void UpdateBeltGhosts(entt::registry &registry, const PlacementGrid &grid, GridCoord cursor, float seed);
	void DestroyBeltGhosts(entt::registry &registry);
	glm::ivec2 AutoOrient(entt::registry &registry, const PlacementGrid &grid, GridCoord cell, glm::ivec2 fallback) const;
	void CollectPortMarkers(entt::registry &registry, glm::vec3 around);

	entt::entity m_GhostEntity = entt::null;
	ItemId m_PendingItem = ItemId::None;
	int m_RotationSteps = 0; // 0-3, each step = 90 degrees
    float m_LastMouseX = -1.0f, m_LastMouseY = -1.0f;
    glm::vec3 m_LastEye{ 0.0f };
    glm::vec3 m_LastRayDir{ 0.0f };
    glm::vec3 m_CachedHit{ 0.0f };
    bool m_HasCachedHit = false;

	bool m_BeltDragging = false;
	GridCoord m_BeltDragStart{ 0, 0 };
	GridCoord m_CursorCell{ 0, 0 };        // grid cell under the cursor at the last Update
	std::vector<BeltPlanTile> m_BeltPlan;
	std::vector<entt::entity> m_BeltGhosts;
	std::vector<PortMarker> m_PortMarkers;
};
