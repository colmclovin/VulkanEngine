#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <vector>
#include "../World/PlacementGrid.h"
#include "ItemDatabase.h"

// Snap points on a building's edge where belts connect. A belt in the cell just outside an Output port, pointing
// away, gets the building's products; a belt pointing into an Input port delivers into the building.

enum class PortKind : uint8_t { Input, Output };

// A port in the building's own frame, using doubled cell offsets from the footprint's center so even and odd
// footprints both stay integer. x runs along the building's facing, y along its right. For a 4x4 building the
// edge cells are at +-3 and the cells along an edge at -3, -1, 1, 3.
struct PortDef {
    glm::ivec2 local;   // doubled offset of the edge cell (facing, right)
    glm::ivec2 dir;     // outward direction (facing, right), e.g. (1,0) = front
    PortKind kind;
};

// A port in the world
struct Port {
    GridCoord cell;     // the building's cell on its edge
    glm::ivec2 dir;     // outward, world grid direction (x, z)
    PortKind kind;
    GridCoord Outside() const { return { cell.x + dir.x, cell.z + dir.y }; }   // where the belt sits
};

struct PortsComponent {
    std::vector<Port> ports;
};

namespace BuildingPorts {
    // Port layout per building type: footprint side of `cellsPerSide` cells (e.g. 4)
    std::vector<PortDef> DefaultPortsFor(ItemId building, int cellsPerSide);

    // World ports for a building at `position` with the given facing (unit grid direction) and footprint
    std::vector<Port> Compute(const std::vector<PortDef> &defs, glm::vec3 position, glm::vec3 halfExtents, glm::ivec2 facing,
                              float gridSize);

    // The facing a placed building was given (its +Z axis), snapped to the grid
    glm::ivec2 FacingFromRotation(const glm::quat &rotation);

    // Attaches/refreshes PortsComponent from the building's type, transform and bounds. No-op for types without ports.
    void Attach(entt::registry &registry, entt::entity building, ItemId type, float gridSize);
}
