#include "BuildingPorts.h"
#include "PlaceableDatabase.h"
#include "../Components/Components.h"
#include <glm/gtc/quaternion.hpp>
#include <cmath>

namespace BuildingPorts {

std::vector<PortDef> DefaultPortsFor(ItemId building, int n) {
    // Doubled coordinates: edge = n-1, cells along an edge = -(n-1), -(n-3), ..., n-1
    const int edge = n - 1;
    const int mid = (n % 2 == 0) ? 1 : 0;   // a cell next to the middle of the edge
    auto front = [&](int along, PortKind k) { return PortDef{ { edge, along }, { 1, 0 }, k }; };
    auto back = [&](int along, PortKind k) { return PortDef{ { -edge, along }, { -1, 0 }, k }; };

    switch (building) {
    case ItemId::Miner:
        return { front(mid, PortKind::Output) };
    case ItemId::Furnace:
        return { back(mid, PortKind::Input), front(mid, PortKind::Output) };
    case ItemId::Assembler:
        return { back(-edge + 2 * (n / 4), PortKind::Input), back(edge - 2 * (n / 4), PortKind::Input), front(mid, PortKind::Output) };
    case ItemId::CoalGenerator:
        return { back(mid, PortKind::Input) };
    default:
        return {};
    }
}

glm::ivec2 FacingFromRotation(const glm::quat &rotation) {
    glm::vec3 f = rotation * glm::vec3(0, 0, 1);
    if (std::abs(f.x) > std::abs(f.z)) return { f.x > 0 ? 1 : -1, 0 };
    return { 0, f.z > 0 ? 1 : -1 };
}

std::vector<Port> Compute(const std::vector<PortDef> &defs, glm::vec3 position, glm::vec3 halfExtents, glm::ivec2 facing,
                          float gridSize) {
    std::vector<Port> out;
    if (defs.empty()) return out;
    auto cells = PlacementGrid::GetCoveredCells(position, halfExtents, gridSize);
    int minX = INT32_MAX, maxX = INT32_MIN, minZ = INT32_MAX, maxZ = INT32_MIN;
    for (auto &c : cells) {
        minX = std::min(minX, c.x); maxX = std::max(maxX, c.x);
        minZ = std::min(minZ, c.z); maxZ = std::max(maxZ, c.z);
    }
    const glm::ivec2 center2(minX + maxX, minZ + maxZ);    // doubled center
    const glm::ivec2 right(-facing.y, facing.x);

    for (const PortDef &d : defs) {
        glm::ivec2 cell2 = center2 + facing * d.local.x + right * d.local.y;
        glm::ivec2 dir = facing * d.dir.x + right * d.dir.y;
        out.push_back(Port{ { cell2.x / 2, cell2.y / 2 }, dir, d.kind });
    }
    return out;
}

void Attach(entt::registry &registry, entt::entity building, ItemId type, float gridSize) {
    const PlaceableDef *def = PlaceableDatabase::TryGet(type);
    if (!def || def->ports.empty()) return;
    auto &t = registry.get<TransformComponent>(building);
    registry.emplace_or_replace<PortsComponent>(
        building, PortsComponent{ Compute(def->ports, t.Position, def->footprintHalfExtents, FacingFromRotation(t.Rotation), gridSize) });
}

} // namespace BuildingPorts
