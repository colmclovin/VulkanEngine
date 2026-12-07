#pragma once
#include <memory>
#include <glm/glm.hpp>

class Mesh;

// Belt tile meshes generated in code (no model needed). Local frame: one grid cell centered on the origin,
// items leave toward +Z, ground at y = 0. Rotate the tile so +Z points along its output direction.
namespace BeltMeshes {
    constexpr float SURFACE_HEIGHT = 0.15f;   // where items sit

    enum class Shape { Straight, CornerFromLeft, CornerFromRight };

    // CornerFromLeft: items enter moving +X (fed from the -X side) and leave +Z. CornerFromRight: enter moving -X.
    std::shared_ptr<Mesh> Get(Shape shape);

    // Shape for a tile whose items enter moving `in` and leave moving `out` (grid directions)
    Shape ShapeFor(glm::ivec2 in, glm::ivec2 out);
}
