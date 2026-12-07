// InserterSystem.h
#pragma once
#include "../World/PlacementGrid.h"
#include <entt/entt.hpp>

class BeltNetwork;

// Optional item movers (belts usually connect to machines directly through ports): take an item from the
// machine or belt behind, swing, and put it into the machine or belt in front.
class InserterSystem {
public:
	static void Update(entt::registry &registry, PlacementGrid &grid, BeltNetwork &belts, float gridSize, float deltaTime);
};
