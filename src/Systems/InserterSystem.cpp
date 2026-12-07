// InserterSystem.cpp
#include "InserterSystem.h"
#include "BeltNetwork.h"
#include "MachineIO.h"
#include "../Components/BeltComponent.h"
#include "../Components/Components.h"
#include "../Components/InserterComponent.h"
#include "../World/PlacementGrid.h"

void InserterSystem::Update(entt::registry &registry, PlacementGrid &grid, BeltNetwork &belts, float gridSize, float deltaTime) {
	auto view = registry.view<TransformComponent, InserterComponent, BoundsComponent>();
	for (auto entity : view) {
		auto &transform = view.get<TransformComponent>(entity);
		auto &inserter = view.get<InserterComponent>(entity);
		auto &bounds = view.get<BoundsComponent>(entity);

		bool hasPower = false;
		if (auto *consumer = registry.try_get<PowerConsumerComponent>(entity)) {
			hasPower = consumer->isPowered;
			consumer->wantsPower = inserter.holdingItem; // wants power whenever mid-swing
		}
		inserter.runningOnPower = hasPower;
		if (!hasPower) continue;

		if (!inserter.holdingItem) {
			entt::entity source = FindNeighborInDirection(registry, grid, transform.Position, bounds.halfExtents, -inserter.facing, gridSize);
			if (!registry.valid(source)) continue;

			ItemId picked = registry.all_of<BeltComponent>(source) ? belts.TryTakeFromTile(registry, source)
			                                                        : MachineIO::TakeOutput(registry, source);
			if (picked == ItemId::None) continue;
			inserter.heldItem = picked;
			inserter.holdingItem = true;
			inserter.timer = inserter.swingTime;
		} else {
			inserter.timer -= deltaTime;
			if (inserter.timer > 0.0f) continue;

			entt::entity target = FindNeighborInDirection(registry, grid, transform.Position, bounds.halfExtents, inserter.facing, gridSize);
			if (!registry.valid(target)) continue;

			bool delivered = registry.all_of<BeltComponent>(target) ? belts.TryInsertAtTile(registry, target, inserter.heldItem)
			                                                         : MachineIO::TryAccept(registry, target, inserter.heldItem);
			if (delivered) {
				inserter.holdingItem = false;
				inserter.heldItem = ItemId::None;
			}
		}
	}
}
