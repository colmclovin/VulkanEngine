#include "BeltMeshes.h"
#include "Mesh.h"
#include <cmath>

namespace BeltMeshes {
namespace {

const glm::vec3 FRAME_COLOR(0.34f, 0.35f, 0.37f);
const glm::vec3 RUBBER_COLOR(0.09f, 0.09f, 0.10f);
const glm::vec3 RAIL_COLOR(0.62f, 0.52f, 0.18f);
const glm::vec3 ARROW_COLOR(0.92f, 0.76f, 0.18f);
constexpr float HALF_PI = 1.57079632679f;
constexpr int ARC_SEGMENTS = 10;

struct Builder {
    Mesh mesh;

    void Quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 n, glm::vec3 color) {
        // Wind counter-clockwise as seen from the side the normal points to (front face for the pipelines)
        if (glm::dot(glm::cross(b - a, c - a), n) < 0.0f) std::swap(b, d);
        uint32_t base = (uint32_t)mesh.Vertices.size();
        for (glm::vec3 p : { a, b, c, d }) {
            Vertex v{};
            v.position = p;
            v.normal = n;
            v.color = color;
            v.texCoord = glm::vec2(0.0f);
            mesh.Vertices.push_back(v);
        }
        for (uint32_t i : { 0u, 1u, 2u, 0u, 2u, 3u }) mesh.Indices.push_back(base + i);
    }

    // Axis-aligned box: top and four sides (the bottom is never seen)
    void Box(glm::vec3 lo, glm::vec3 hi, glm::vec3 color) {
        Quad({ lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z }, { 0, 1, 0 }, color);
        Quad({ lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z }, { 0, 0, 1 }, color);
        Quad({ lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z }, { 0, 0, -1 }, color);
        Quad({ hi.x, lo.y, lo.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z }, { 1, 0, 0 }, color);
        Quad({ lo.x, lo.y, lo.z }, { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z }, { -1, 0, 0 }, color);
    }

    // Quarter-ring band around `pivot` (XZ) between radii r0..r1 and heights y0..y1, sweeping from -outDir to inDir
    void Arc(glm::vec2 pivot, glm::vec2 inDir, glm::vec2 outDir, float r0, float r1, float y0, float y1, glm::vec3 color) {
        auto at = [&](float r, float a, float y) {
            glm::vec2 p = pivot + r * (-outDir * std::cos(a) + inDir * std::sin(a));
            return glm::vec3(p.x, y, p.y);
        };
        auto radial = [&](float a) {
            glm::vec2 d = -outDir * std::cos(a) + inDir * std::sin(a);
            return glm::vec3(d.x, 0, d.y);
        };
        for (int i = 0; i < ARC_SEGMENTS; i++) {
            float a0 = HALF_PI * i / ARC_SEGMENTS, a1 = HALF_PI * (i + 1) / ARC_SEGMENTS;
            float am = 0.5f * (a0 + a1);
            Quad(at(r0, a0, y1), at(r1, a0, y1), at(r1, a1, y1), at(r0, a1, y1), { 0, 1, 0 }, color);
            Quad(at(r1, a0, y0), at(r1, a1, y0), at(r1, a1, y1), at(r1, a0, y1), radial(am), color);
            Quad(at(r0, a0, y0), at(r0, a1, y0), at(r0, a1, y1), at(r0, a0, y1), -radial(am), color);
        }
    }

    // Flat ">" arrow lying on the belt at `center`, pointing along `fwd` (XZ)
    void Chevron(glm::vec2 center, glm::vec2 fwd, float y) {
        glm::vec2 side(-fwd.y, fwd.x);
        const float len = 0.22f, spread = 0.2f, width = 0.06f;
        for (float s : { -1.0f, 1.0f }) {
            glm::vec2 tip = center + fwd * (len * 0.5f);
            glm::vec2 tail = center - fwd * (len * 0.5f) + side * (spread * s);
            glm::vec2 w = fwd * width;
            auto v3 = [&](glm::vec2 p) { return glm::vec3(p.x, y, p.y); };
            Quad(v3(tail), v3(tail + w), v3(tip + w), v3(tip), { 0, 1, 0 }, ARROW_COLOR);
        }
    }
};

std::shared_ptr<Mesh> BuildStraight() {
    Builder b;
    b.Box({ -0.45f, 0.0f, -0.5f }, { 0.45f, 0.12f, 0.5f }, FRAME_COLOR);
    b.Box({ -0.38f, 0.12f, -0.5f }, { 0.38f, SURFACE_HEIGHT, 0.5f }, RUBBER_COLOR);
    b.Box({ -0.48f, 0.0f, -0.5f }, { -0.38f, 0.21f, 0.5f }, RAIL_COLOR);
    b.Box({ 0.38f, 0.0f, -0.5f }, { 0.48f, 0.21f, 0.5f }, RAIL_COLOR);
    b.Chevron({ 0.0f, 0.0f }, { 0.0f, 1.0f }, SURFACE_HEIGHT + 0.002f);
    return std::make_shared<Mesh>(std::move(b.mesh));
}

std::shared_ptr<Mesh> BuildCorner(glm::vec2 inDir) {
    const glm::vec2 outDir(0.0f, 1.0f);
    const glm::vec2 pivot = -inDir * 0.5f + outDir * 0.5f;   // the tile corner the belt turns around
    Builder b;
    b.Arc(pivot, inDir, outDir, 0.05f, 0.95f, 0.0f, 0.12f, FRAME_COLOR);
    b.Arc(pivot, inDir, outDir, 0.12f, 0.88f, 0.12f, SURFACE_HEIGHT, RUBBER_COLOR);
    b.Arc(pivot, inDir, outDir, 0.02f, 0.12f, 0.0f, 0.21f, RAIL_COLOR);
    b.Arc(pivot, inDir, outDir, 0.88f, 0.98f, 0.0f, 0.21f, RAIL_COLOR);
    // Arrow halfway round the bend, along the direction of travel
    const float a = HALF_PI * 0.5f;
    glm::vec2 mid = pivot + 0.5f * (-outDir * std::cos(a) + inDir * std::sin(a));
    glm::vec2 tangent = glm::normalize(outDir * std::sin(a) + inDir * std::cos(a));
    b.Chevron(mid, tangent, SURFACE_HEIGHT + 0.002f);
    return std::make_shared<Mesh>(std::move(b.mesh));
}

} // namespace

std::shared_ptr<Mesh> Get(Shape shape) {
    static std::shared_ptr<Mesh> straight = BuildStraight();
    static std::shared_ptr<Mesh> fromLeft = BuildCorner({ 1.0f, 0.0f });
    static std::shared_ptr<Mesh> fromRight = BuildCorner({ -1.0f, 0.0f });
    switch (shape) {
    case Shape::CornerFromLeft: return fromLeft;
    case Shape::CornerFromRight: return fromRight;
    default: return straight;
    }
}

Shape ShapeFor(glm::ivec2 in, glm::ivec2 out) {
    if (in == out || in == -out) return Shape::Straight;
    // The tile is rotated so local +Z = out; that rotation takes local +X to (out.y, -out.x) in the world.
    // CornerFromLeft is the mesh whose items enter moving local +X.
    glm::ivec2 xAxis(out.y, -out.x);
    int inX = in.x * xAxis.x + in.y * xAxis.y;
    return inX > 0 ? Shape::CornerFromLeft : Shape::CornerFromRight;
}

} // namespace BeltMeshes
