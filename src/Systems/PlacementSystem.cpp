// PlacementSystem.cpp
#include "PlacementSystem.h"
#include "../Components/Components.h"
#include "../Game/BuildingPorts.h"
#include "../Game/PlaceableDatabase.h"
#include "../Rendering/BeltMeshes.h"
#include "../Rendering/ModelLoader.h"
#include "../World/TerrainRaycast.h"
#include "../World/PlacementGrid.h"
#include "../Utils/GpuNoiseMatch.h"
#include <iostream>
#include "../Game/OreDepositMap.h"
#include "../Game/ResistancePresets.h"

namespace {
constexpr float GRID_SIZE = 1.0f;          // placement grid cell (matches TerrainSettings::cellSize)
constexpr float PORT_MARKER_RANGE = 30.0f; // show the ports of buildings this close to the cursor
constexpr int MAX_BELT_RUN = 200;          // longest belt run one drag can lay

glm::vec3 CellCenter(GridCoord c, float y) { return { c.x * GRID_SIZE, y, c.z * GRID_SIZE }; }
glm::quat YawFor(glm::ivec2 dir) { return glm::angleAxis(std::atan2((float)dir.x, (float)dir.y), glm::vec3(0, 1, 0)); }
} // namespace

void PlacementSystem::Update(entt::registry& registry, entt::entity player, Camera3D& camera,
	ItemId selectedItem, const TerrainSettings& terrainSettings,
	float mouseX, float mouseY, float screenWidth, float screenHeight, float aspect, PlacementGrid& placementGrid, VulkanEngine *engine, MeshRenderer *meshRenderer) {
	m_PortMarkers.clear();
	const PlaceableDef* def = PlaceableDatabase::TryGet(selectedItem);
	if (!def) {
		CancelPlacement(registry);
		return;
	}

	glm::vec3 rayOrigin = camera.GetEyePosition();
    glm::vec3 rayDir = camera.ScreenPointToRay(mouseX, mouseY, screenWidth, screenHeight, aspect);

    glm::vec3 hitPoint;
    bool sameRay = m_HasCachedHit && glm::length(rayOrigin - m_LastEye) < 0.001f && glm::length(rayDir - m_LastRayDir) < 0.00001f;

    if (sameRay) {
        hitPoint = m_CachedHit; // cursor and camera unchanged, so the ground hit is unchanged
    } else {
        hitPoint = TerrainRaycast::RaycastToTerrain(rayOrigin, rayDir, terrainSettings);
        m_CachedHit = hitPoint;
        m_LastEye = rayOrigin;
        m_LastRayDir = rayDir;
        m_HasCachedHit = true;
    }

	glm::vec3 ghostPos = PlacementGrid::SnapFootprint(hitPoint, def->footprintHalfExtents, GRID_SIZE);
	m_CursorCell = PlacementGrid::WorldToGrid(SnapToGrid(hitPoint, GRID_SIZE), GRID_SIZE);

	// Belts: a run of preview tiles instead of a single ghost
	if (selectedItem == ItemId::Belt) {
		if (m_GhostEntity != entt::null) {
			if (registry.valid(m_GhostEntity)) registry.destroy(m_GhostEntity);
			m_GhostEntity = entt::null;
		}
		m_PendingItem = ItemId::Belt;
		UpdateBeltGhosts(registry, placementGrid, m_CursorCell, (float)terrainSettings.seed);
		CollectPortMarkers(registry, ghostPos);
		return;
	}
	if (!m_BeltGhosts.empty()) DestroyBeltGhosts(registry);
	m_BeltDragging = false;

	auto coveredCells = PlacementGrid::GetCoveredCells(ghostPos, def->footprintHalfExtents, GRID_SIZE);
	bool blocked = placementGrid.IsAreaOccupied(coveredCells);

	glm::vec3 facing = GetFacingFromRotation();
	float angle = atan2(facing.x, facing.z);

	if (m_GhostEntity == entt::null || m_PendingItem != selectedItem) {
		CancelPlacement(registry);

		m_GhostEntity = registry.create();
		auto &ghostTransform = registry.emplace<TransformComponent>(m_GhostEntity);
		ghostTransform.Position = ghostPos;
		ghostTransform.Rotation = glm::angleAxis(angle, glm::vec3(0, 1, 0));

		auto mesh = ItemDatabase::GetWorldMesh(selectedItem, engine, meshRenderer);
		if (mesh) registry.emplace<MeshComponent>(m_GhostEntity, mesh);
		registry.emplace<GhostComponent>(m_GhostEntity, GhostComponent{ blocked });

		m_PendingItem = selectedItem;
	} else {
		auto &ghostTransform = registry.get<TransformComponent>(m_GhostEntity);
		ghostTransform.Position = ghostPos;
		ghostTransform.Rotation = glm::angleAxis(angle, glm::vec3(0, 1, 0)); // keep updating rotation live too, so R has immediate visual feedback
		registry.get<GhostComponent>(m_GhostEntity).blocked = blocked;
	}

	// Ports of the building being placed, and of the buildings around it
	if (!def->ports.empty()) {
		glm::ivec2 f(std::lround(facing.x), std::lround(facing.z));
		for (const Port &p : BuildingPorts::Compute(def->ports, ghostPos, def->footprintHalfExtents, f, GRID_SIZE)) {
			glm::vec3 inside = CellCenter(p.cell, ghostPos.y + 0.5f), outside = CellCenter(p.Outside(), ghostPos.y + 0.5f);
			bool out = p.kind == PortKind::Output;
			m_PortMarkers.push_back({ out ? inside : outside, out ? outside : inside, out });
		}
	}
	CollectPortMarkers(registry, ghostPos);
}

void PlacementSystem::TryConfirmPlacement(entt::registry &registry, entt::entity player, PlacementGrid &placementGrid, TerrainSettings settings) {
	if (m_GhostEntity == entt::null) return;

	const PlaceableDef *def = PlaceableDatabase::TryGet(m_PendingItem);
	if (!def) return; // shouldn't happen if we got this far, but guards against a stale/invalid ghost

	glm::vec3 ghostPos = registry.get<TransformComponent>(m_GhostEntity).Position;
	glm::vec3 facing = GetFacingFromRotation();

	auto coveredCells = PlacementGrid::GetCoveredCells(ghostPos, def->footprintHalfExtents, GRID_SIZE);

	if (m_PendingItem == ItemId::Catalyst) {
        auto cv = registry.view<CatalystComponent, TeamComponent>();
        for (auto c : cv)
            if (cv.get<TeamComponent>(c).team == 0) return; // already placed; show a message later
    }

	if (placementGrid.IsAreaOccupied(coveredCells)) {
		return; // blocked — refuse before touching inventory at all
	}
	auto &inventory = registry.get<InventoryComponent>(player);
	for (auto &slot : inventory.slots) {
		if (slot.item == m_PendingItem && slot.count > 0) {
			slot.count--;
			if (slot.count == 0) slot.item = ItemId::None;

			placementGrid.RegisterArea(coveredCells, m_GhostEntity);

			if (m_PendingItem == ItemId::Miner) {
				auto deposit = OreDepositMap::GetDepositAt(ghostPos.x, ghostPos.z, settings.seed);

				MinerComponent miner;
				if (deposit) {
					miner.outputItem = deposit->item;
				}
				registry.emplace<MinerComponent>(m_GhostEntity, miner);
				registry.emplace<PowerConsumerComponent>(m_GhostEntity, PowerConsumerComponent{ 5.0f, false });
			} else if (m_PendingItem == ItemId::Furnace) {
				registry.emplace<FurnaceComponent>(m_GhostEntity);
				registry.emplace<MachineInventoryComponent>(m_GhostEntity, MachineInventoryComponent{
																				   { MachineSlot{} }, { MachineSlot{} } });
				registry.emplace<PowerConsumerComponent>(m_GhostEntity, PowerConsumerComponent{ 5.0f, false });
				registry.emplace<PointLightComponent>(m_GhostEntity, PointLightComponent{ glm::vec3(1.0f, 0.5f, 0.0f), 5.0f, 8.0f, false });
			} else if (m_PendingItem == ItemId::Assembler) {
				registry.emplace<AssemblerComponent>(m_GhostEntity);
				registry.emplace<MachineInventoryComponent>(m_GhostEntity, MachineInventoryComponent{
																				   { MachineSlot{}, MachineSlot{} },
																				   { MachineSlot{} } });
				registry.emplace<PowerConsumerComponent>(m_GhostEntity, PowerConsumerComponent{ 5.0f, false });
			} else if (m_PendingItem == ItemId::Inserter) {
				registry.emplace<InserterComponent>(m_GhostEntity, InserterComponent{ facing });
				registry.emplace<PowerConsumerComponent>(m_GhostEntity, PowerConsumerComponent{ 5.0f, false });
			} else if (m_PendingItem == ItemId::CoalGenerator) {
				registry.emplace<PowerGeneratorComponent>(m_GhostEntity);
				registry.emplace<MachineInventoryComponent>(m_GhostEntity, MachineInventoryComponent{
																				   { MachineSlot{} } });
			} else if (m_PendingItem == ItemId::PowerPole) {
				registry.emplace<PowerPoleComponent>(m_GhostEntity);
			} else if (m_PendingItem == ItemId::Catalyst) {
			    registry.emplace<CatalystComponent>(m_GhostEntity);
			    registry.emplace<VisionComponent>(m_GhostEntity, VisionComponent{ 160.0f });
			}

			// Shared by every placeable
			registry.emplace<HealthComponent>(m_GhostEntity, HealthComponent{ def->maxHealth, def->maxHealth });

            if (m_PendingItem == ItemId::Catalyst) {
                registry.emplace_or_replace<ResistanceComponent>(m_GhostEntity, ResistancePresets::Catalyst());
            } else {
                registry.emplace<ResistanceComponent>(m_GhostEntity, ResistancePresets::Building());
            }
			registry.emplace<TeamComponent>(m_GhostEntity, TeamComponent{ 0 });

            registry.remove<GhostComponent>(m_GhostEntity); // this is now a real machine, not a preview

			registry.emplace<BoundsComponent>(m_GhostEntity, BoundsComponent{ def->footprintHalfExtents });
			BuildingPorts::Attach(registry, m_GhostEntity, m_PendingItem, GRID_SIZE);   // belt snap points

			m_GhostEntity = entt::null;
			m_PendingItem = ItemId::None;
			return;
		}
	}
}

// ============================================================================
// Belts
// ============================================================================

glm::ivec2 PlacementSystem::AutoOrient(entt::registry &registry, const PlacementGrid &grid, GridCoord cell, glm::ivec2 fallback) const {
	// Next to a building port: leave an output port, or run into an input port. Outputs win (that's where runs start).
	glm::ivec2 intoInput{ 0, 0 };
	for (glm::ivec2 d : { glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1) }) {
		GridCoord n{ cell.x + d.x, cell.z + d.y };
		entt::entity b = grid.GetEntityAt(n);
		if (!registry.valid(b)) continue;
		auto *pc = registry.try_get<PortsComponent>(b);
		if (!pc) continue;
		for (const Port &p : pc->ports) {
			if (p.cell != n || p.Outside() != cell) continue;
			if (p.kind == PortKind::Output) return p.dir;
			intoInput = -p.dir;
		}
	}
	return intoInput != glm::ivec2(0, 0) ? intoInput : fallback;
}

void PlacementSystem::BeginBeltDrag() {
	m_BeltDragging = true;
	m_BeltDragStart = m_CursorCell;
}

void PlacementSystem::UpdateBeltGhosts(entt::registry &registry, const PlacementGrid &grid, GridCoord cursor, float seed) {
	glm::vec3 f = GetFacingFromRotation();
	const glm::ivec2 rotationDir(std::lround(f.x), std::lround(f.z));

	// Cells of the run: along the longer axis first, then the other (an L)
	std::vector<GridCoord> cells;
	GridCoord start = m_BeltDragging ? m_BeltDragStart : cursor;
	int dx = cursor.x - start.x, dz = cursor.z - start.z;
	glm::ivec2 first = std::abs(dx) >= std::abs(dz) ? glm::ivec2(dx > 0 ? 1 : -1, 0) : glm::ivec2(0, dz > 0 ? 1 : -1);
	cells.push_back(start);
	GridCoord c = start;
	while ((first.x != 0 ? c.x != cursor.x : c.z != cursor.z) && (int)cells.size() < MAX_BELT_RUN) {
		c = { c.x + first.x, c.z + first.y };
		cells.push_back(c);
	}
	glm::ivec2 second = first.x != 0 ? glm::ivec2(0, cursor.z > c.z ? 1 : -1) : glm::ivec2(cursor.x > c.x ? 1 : -1, 0);
	while ((c.x != cursor.x || c.z != cursor.z) && (int)cells.size() < MAX_BELT_RUN) {
		c = { c.x + second.x, c.z + second.y };
		cells.push_back(c);
	}

	// Directions: each tile points at the next; the last keeps going, or turns into an input port it touches
	const size_t n = cells.size();
	m_BeltPlan.clear();
	for (size_t i = 0; i < n; i++) {
		BeltPlanTile t{};
		t.cell = cells[i];
		if (i + 1 < n) t.out = { cells[i + 1].x - cells[i].x, cells[i + 1].z - cells[i].z };
		else if (n > 1) t.out = AutoOrient(registry, grid, cells[i], m_BeltPlan.back().out);
		else t.out = AutoOrient(registry, grid, cells[i], rotationDir);
		t.in = i > 0 ? m_BeltPlan.back().out : t.out;
		if (t.in == -t.out) t.in = t.out;
		t.position = CellCenter(t.cell, GpuNoiseMatch::SampleSurfaceHeight(t.cell.x * GRID_SIZE, t.cell.z * GRID_SIZE, seed));
		entt::entity occupant = grid.GetEntityAt(t.cell);
		t.existingBelt = (registry.valid(occupant) && registry.all_of<BeltComponent>(occupant)) ? occupant : entt::null;
		t.blocked = registry.valid(occupant) && t.existingBelt == entt::null;
		m_BeltPlan.push_back(t);
	}

	// One preview tile per planned cell
	while (m_BeltGhosts.size() < n) {
		entt::entity g = registry.create();
		registry.emplace<TransformComponent>(g);
		registry.emplace<GhostComponent>(g);
		registry.emplace<BeltGhostComponent>(g);
		m_BeltGhosts.push_back(g);
	}
	while (m_BeltGhosts.size() > n) {
		if (registry.valid(m_BeltGhosts.back())) registry.destroy(m_BeltGhosts.back());
		m_BeltGhosts.pop_back();
	}
	for (size_t i = 0; i < n; i++) {
		const BeltPlanTile &t = m_BeltPlan[i];
		entt::entity g = m_BeltGhosts[i];
		auto &tr = registry.get<TransformComponent>(g);
		tr.Position = t.position + glm::vec3(0.0f, 0.01f, 0.0f);   // just above an existing belt it replaces
		tr.Rotation = YawFor(t.out);
		registry.emplace_or_replace<MeshComponent>(g, MeshComponent{ BeltMeshes::Get(BeltMeshes::ShapeFor(t.in, t.out)) });
		registry.get<GhostComponent>(g).blocked = t.blocked;
		registry.get<BeltGhostComponent>(g) = { t.in, t.out };
	}
}

void PlacementSystem::EndBeltDrag(entt::registry &registry, entt::entity player, PlacementGrid &placementGrid) {
	if (!m_BeltDragging) return;
	m_BeltDragging = false;
	const PlaceableDef *def = PlaceableDatabase::TryGet(ItemId::Belt);
	if (!def) return;
	auto &inventory = registry.get<InventoryComponent>(player);

	auto takeBelt = [&]() {
		for (auto &slot : inventory.slots) {
			if (slot.item != ItemId::Belt || slot.count <= 0) continue;
			if (--slot.count == 0) slot.item = ItemId::None;
			return true;
		}
		return false;
	};

	for (const BeltPlanTile &t : m_BeltPlan) {
		if (t.blocked) continue;
		const glm::vec3 dir((float)t.out.x, 0.0f, (float)t.out.y);
		if (t.existingBelt != entt::null) {
			registry.get<BeltComponent>(t.existingBelt).direction = dir;   // re-route; costs nothing
			continue;
		}
		if (!takeBelt()) break;   // out of belts: lay what we could

		entt::entity e = registry.create();
		auto &tr = registry.emplace<TransformComponent>(e);
		tr.Position = t.position;
		tr.Rotation = YawFor(t.out);
		registry.emplace<BeltComponent>(e, BeltComponent{ dir });
		registry.emplace<MeshComponent>(e, MeshComponent{ BeltMeshes::Get(BeltMeshes::ShapeFor(t.in, t.out)) });
		registry.emplace<HealthComponent>(e, HealthComponent{ def->maxHealth, def->maxHealth });
		registry.emplace<ResistanceComponent>(e, ResistancePresets::Building());
		registry.emplace<TeamComponent>(e, TeamComponent{ 0 });
		registry.emplace<BoundsComponent>(e, BoundsComponent{ def->footprintHalfExtents });
		placementGrid.Register(t.cell, e);
	}
	DestroyBeltGhosts(registry);   // rebuilt from the cursor next Update
}

void PlacementSystem::DestroyBeltGhosts(entt::registry &registry) {
	for (entt::entity g : m_BeltGhosts)
		if (registry.valid(g)) registry.destroy(g);
	m_BeltGhosts.clear();
	m_BeltPlan.clear();
}

void PlacementSystem::CollectPortMarkers(entt::registry &registry, glm::vec3 around) {
	auto view = registry.view<PortsComponent, TransformComponent>();
	for (auto e : view) {
		const glm::vec3 p = view.get<TransformComponent>(e).Position;
		if (glm::length(glm::vec2(p.x - around.x, p.z - around.z)) > PORT_MARKER_RANGE) continue;
		for (const Port &port : view.get<PortsComponent>(e).ports) {
			glm::vec3 inside = CellCenter(port.cell, p.y + 0.5f), outside = CellCenter(port.Outside(), p.y + 0.5f);
			bool out = port.kind == PortKind::Output;
			m_PortMarkers.push_back({ out ? inside : outside, out ? outside : inside, out });
		}
	}
}

void PlacementSystem::CancelPlacement(entt::registry& registry) {
	if (m_GhostEntity != entt::null && registry.valid(m_GhostEntity)) {
		registry.destroy(m_GhostEntity);
	}
	DestroyBeltGhosts(registry);
	m_BeltDragging = false;
	m_GhostEntity = entt::null;
	m_PendingItem = ItemId::None;
    m_HasCachedHit = false;
	m_PortMarkers.clear();
}

glm::vec3 PlacementSystem::SnapToGrid(glm::vec3 pos, float gridSize) {
	return glm::vec3(
		std::round(pos.x / gridSize) * gridSize,
		pos.y,
		std::round(pos.z / gridSize) * gridSize
	);
}

void PlacementSystem::RotateGhost() {
	m_RotationSteps = (m_RotationSteps + 1) % 4;
}

glm::vec3 PlacementSystem::GetFacingFromRotation() const {
	switch (m_RotationSteps) {
	case 0: return glm::vec3(1, 0, 0);
	case 1: return glm::vec3(0, 0, 1);
	case 2: return glm::vec3(-1, 0, 0);
	case 3: return glm::vec3(0, 0, -1);
	}
	return glm::vec3(1, 0, 0);
}
