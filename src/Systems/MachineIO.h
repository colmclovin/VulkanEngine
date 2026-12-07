#pragma once
#include <entt/entt.hpp>
#include "../Game/ItemDatabase.h"

// How items go into and come out of machines, shared by belts (through ports) and inserters.
namespace MachineIO {
    constexpr int MAX_FUEL_FROM_BELTS = 20;   // fuel a belt/inserter will stock into a machine's fuel buffer

    // Can `machine` take one `item` right now? Fuel goes to the fuel buffer of furnaces, miners and generators;
    // everything else to the machine's input slots.
    bool CanAccept(entt::registry &registry, entt::entity machine, ItemId item);
    bool TryAccept(entt::registry &registry, entt::entity machine, ItemId item);

    // The item `machine` would hand out next (None if nothing), and taking it
    ItemId PeekOutput(entt::registry &registry, entt::entity machine);
    ItemId TakeOutput(entt::registry &registry, entt::entity machine);
}
