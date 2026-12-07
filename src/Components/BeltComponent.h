#pragma once
#include "../Game/ItemDatabase.h"
#include <glm/glm.hpp>
#include <vector>
#include "../Helpers/GlmSerialization.h"

// An item parked on a belt tile. Items normally live in BeltNetwork's transport lines; they're only written here
// to save them, or to carry them across a network rebuild.
struct BeltTileItem {
    ItemId item = ItemId::None;
    float offset = 0.0f;   // 0 = tile entry edge, 1 = exit edge
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(BeltTileItem, item, offset)
};

// One belt tile (one grid cell). Movement is simulated per transport line by BeltNetwork, not per tile.
struct BeltComponent {
    glm::vec3 direction = glm::vec3(1, 0, 0);   // where items leave this tile (unit grid direction)
    std::vector<BeltTileItem> items;
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(BeltComponent, direction, items)
};

// Placement preview of a belt tile (no BeltComponent, so the network ignores it)
struct BeltGhostComponent {
    glm::ivec2 in{ 1, 0 };    // travel direction entering the tile
    glm::ivec2 out{ 1, 0 };   // travel direction leaving it
};
