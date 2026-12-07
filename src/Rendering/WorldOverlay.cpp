#include "WorldOverlay.h"
#include "Frustum.h"
#include "../Components/Components.h"
#include "../Components/PowerComponent.h"
#include "../Components/BeltComponent.h"
#include "../Renderer/DebugLineRenderer.h"
#include "../Systems/PowerNetwork.h"
#include "../Utils/GpuNoiseMatch.h"
#include <cmath>
#include <unordered_map>

namespace WorldOverlay {
namespace {

constexpr float LIFT = 0.08f;          // lines float this far above the ground so they don't z-fight it
constexpr float SAMPLE_STEP = 0.5f;    // ground lines follow the terrain at this spacing

const glm::vec3 PURPLE(0.75f, 0.3f, 1.0f);
const glm::vec3 PURPLE_DIM(0.35f, 0.15f, 0.5f);
const glm::vec3 WIRE(0.12f, 0.1f, 0.08f);
const glm::vec3 WIRE_PREVIEW(0.4f, 0.8f, 1.0f);
const glm::vec3 POWERED(0.3f, 1.0f, 0.35f);
const glm::vec3 NO_POWER(1.0f, 0.8f, 0.2f);
const glm::vec3 NOT_CONNECTED(1.0f, 0.25f, 0.2f);
const glm::vec3 HOVER(1.0f, 1.0f, 1.0f);
const glm::vec3 SELECTED(0.2f, 0.9f, 1.0f);
const glm::vec3 PICKUP(1.0f, 0.3f, 0.2f);

// Terrain height, memoised on a half-cell lattice: overlay lines sample the same points every frame
float Height(float x, float z, float seed) {
    static std::unordered_map<uint64_t, float> cache;
    static float cachedSeed = NAN;
    if (seed != cachedSeed || cache.size() > 400000) {
        cache.clear();
        cachedSeed = seed;
    }
    const int32_t qx = (int32_t)std::lround(x / SAMPLE_STEP), qz = (int32_t)std::lround(z / SAMPLE_STEP);
    const uint64_t key = ((uint64_t)(uint32_t)qx << 32) | (uint32_t)qz;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    const float h = GpuNoiseMatch::SampleSurfaceHeight(qx * SAMPLE_STEP, qz * SAMPLE_STEP, seed);
    cache.emplace(key, h);
    return h;
}

glm::vec3 OnGround(float x, float z, float seed, float lift) { return { x, Height(x, z, seed) + lift, z }; }

// A line along the ground from a to b (xz), following the terrain
void GroundLine(DebugLineRenderer &lines, glm::vec2 a, glm::vec2 b, glm::vec3 color, float seed, float lift = LIFT) {
    const float len = glm::length(b - a);
    const int steps = std::max(1, (int)std::ceil(len / SAMPLE_STEP));
    glm::vec3 prev = OnGround(a.x, a.y, seed, lift);
    for (int i = 1; i <= steps; i++) {
        const glm::vec2 p = a + (b - a) * ((float)i / steps);
        const glm::vec3 cur = OnGround(p.x, p.y, seed, lift);
        lines.AddLine(prev, cur, color);
        prev = cur;
    }
}

void GroundRect(DebugLineRenderer &lines, glm::vec2 mn, glm::vec2 mx, glm::vec3 color, float seed, float lift = LIFT) {
    GroundLine(lines, { mn.x, mn.y }, { mx.x, mn.y }, color, seed, lift);
    GroundLine(lines, { mx.x, mn.y }, { mx.x, mx.y }, color, seed, lift);
    GroundLine(lines, { mx.x, mx.y }, { mn.x, mx.y }, color, seed, lift);
    GroundLine(lines, { mn.x, mx.y }, { mn.x, mn.y }, color, seed, lift);
}

// A thicker-looking outline: the rect plus one just inside it
void BoldRect(DebugLineRenderer &lines, glm::vec2 mn, glm::vec2 mx, glm::vec3 color, float seed) {
    GroundRect(lines, mn, mx, color, seed);
    const glm::vec2 in(0.06f);
    GroundRect(lines, mn + in, mx - in, color, seed, LIFT + 0.02f);
}

// Cells an entity covers, as a world-space xz rect
bool FootprintRect(entt::registry &registry, entt::entity e, glm::vec2 &mn, glm::vec2 &mx) {
    if (!registry.valid(e) || !registry.all_of<TransformComponent>(e)) return false;
    const glm::vec3 half = registry.all_of<BoundsComponent>(e) ? registry.get<BoundsComponent>(e).halfExtents : glm::vec3(0.5f);
    auto cells = PlacementGrid::GetCoveredCells(registry.get<TransformComponent>(e).Position, half, 1.0f);
    mn = glm::vec2(1e9f);
    mx = glm::vec2(-1e9f);
    for (auto &c : cells) {
        mn = glm::min(mn, glm::vec2((float)c.x, (float)c.z));
        mx = glm::max(mx, glm::vec2((float)c.x, (float)c.z));
    }
    mn -= glm::vec2(0.5f);
    mx += glm::vec2(0.5f);
    return true;
}

void CellRect(GridCoord c, glm::vec2 &mn, glm::vec2 &mx) {
    mn = glm::vec2((float)c.x - 0.5f, (float)c.z - 0.5f);
    mx = mn + glm::vec2(1.0f);
}

// A sagging wire between two attachment points
void Wire(DebugLineRenderer &lines, glm::vec3 a, glm::vec3 b, glm::vec3 color, float sagPerUnit) {
    const float len = glm::length(b - a);
    const float sag = 0.1f + len * sagPerUnit;
    constexpr int SEGMENTS = 12;
    glm::vec3 prev = a;
    for (int i = 1; i <= SEGMENTS; i++) {
        const float t = (float)i / SEGMENTS;
        glm::vec3 p = glm::mix(a, b, t);
        p.y -= sag * 4.0f * t * (1.0f - t);   // parabola: deepest in the middle
        lines.AddLine(prev, p, color);
        prev = p;
    }
}

void SupplyArea(DebugLineRenderer &lines, glm::vec3 pole, glm::vec3 color, glm::vec3 inner, float seed) {
    const float h = PowerNetwork::SUPPLY_HALF;
    const glm::vec2 c(pole.x, pole.z), mn = c - glm::vec2(h), mx = c + glm::vec2(h);
    BoldRect(lines, mn, mx, color, seed);
    // Faint cell lines inside, so the area reads as a filled square
    for (float x = mn.x + 1.0f; x < mx.x - 0.01f; x += 1.0f) GroundLine(lines, { x, mn.y }, { x, mx.y }, inner, seed, LIFT - 0.02f);
    for (float z = mn.y + 1.0f; z < mx.y - 0.01f; z += 1.0f) GroundLine(lines, { mn.x, z }, { mx.x, z }, inner, seed, LIFT - 0.02f);
}

} // namespace

bool IsPowerItem(ItemId item) {
    switch (item) {
    case ItemId::PowerPole:
    case ItemId::CoalGenerator:
    case ItemId::Miner:
    case ItemId::Furnace:
    case ItemId::Assembler:
    case ItemId::Inserter:
        return true;
    default:
        return false;
    }
}

void Draw(DebugLineRenderer &lines, entt::registry &registry, const PowerNetwork &power, const CursorState &cursor,
          entt::entity inspected, ItemId selectedItem, float seed, const Frustum &frustum) {
    // ---- Power wires (always)
    for (const auto &w : power.GetWires()) {
        const glm::vec3 mid = (w.a + w.b) * 0.5f;
        if (!frustum.ContainsSphere(mid, glm::length(w.b - w.a) * 0.5f + 1.0f)) continue;
        Wire(lines, w.a, w.b, WIRE, w.poleToPole ? 0.04f : 0.02f);
    }

    // ---- Supply areas and power status: while holding something electric, or inspecting a pole
    const bool inspectingPole = registry.valid(inspected) && registry.all_of<PowerPoleComponent>(inspected);
    const bool showPower = IsPowerItem(selectedItem) || inspectingPole;
    if (showPower) {
        const int focusNet = inspectingPole ? power.GetNetworkOf(inspected) : -1;
        for (const auto &p : power.GetPoles()) {
            const float r = PowerNetwork::SUPPLY_HALF * 1.5f;
            if (!frustum.ContainsSphere(p.position, r)) continue;
            const bool focus = focusNet < 0 || p.network == focusNet;
            SupplyArea(lines, p.position, focus ? PURPLE : PURPLE_DIM, focus ? PURPLE_DIM : PURPLE_DIM * 0.5f, seed);
        }

        // Every machine that uses or makes power, coloured by whether it's getting any
        auto colorFor = [&](entt::entity e) {
            switch (power.GetStatus(e)) {
            case PowerNetwork::Status::Powered: return POWERED;
            case PowerNetwork::Status::NoPower: return NO_POWER;
            default: return NOT_CONNECTED;
            }
        };
        auto outline = [&](entt::entity e) {
            glm::vec2 mn, mx;
            if (!FootprintRect(registry, e, mn, mx)) return;
            const glm::vec2 c = (mn + mx) * 0.5f;
            if (!frustum.ContainsSphere({ c.x, registry.get<TransformComponent>(e).Position.y, c.y }, glm::length(mx - mn))) return;
            GroundRect(lines, mn + glm::vec2(0.15f), mx - glm::vec2(0.15f), colorFor(e), seed, LIFT + 0.03f);
        };
        for (auto e : registry.view<PowerConsumerComponent>(entt::exclude<GhostComponent>)) outline(e);
        for (auto e : registry.view<PowerGeneratorComponent>(entt::exclude<GhostComponent>)) outline(e);

        // The pole being placed: its area and the wires it would get
        if (selectedItem == ItemId::PowerPole) {
            auto ghosts = registry.view<GhostComponent, TransformComponent>(entt::exclude<BeltGhostComponent>);
            for (auto g : ghosts) {
                const auto &t = ghosts.get<TransformComponent>(g);
                SupplyArea(lines, t.Position, PURPLE * 1.2f, PURPLE_DIM, seed);
                static std::vector<PowerNetwork::Wire> preview;
                preview.clear();
                power.PreviewWires(t.Position, t.Rotation, preview);
                for (const auto &w : preview) Wire(lines, w.a, w.b, WIRE_PREVIEW, 0.04f);
            }
        }
    }

    // ---- Selection: the inspected building, or the inspected ground cell
    glm::vec2 mn, mx;
    if (FootprintRect(registry, inspected, mn, mx)) {
        BoldRect(lines, mn - glm::vec2(0.05f), mx + glm::vec2(0.05f), SELECTED, seed);
        // Corner posts so it stands out against tall models
        const float y0 = 0.0f, y1 = 1.2f;
        for (glm::vec2 c : { mn, glm::vec2(mx.x, mn.y), mx, glm::vec2(mn.x, mx.y) }) {
            const glm::vec3 base = OnGround(c.x, c.y, seed, y0);
            lines.AddLine(base, base + glm::vec3(0.0f, y1, 0.0f), SELECTED);
        }
    } else if (cursor.tileInfoOpen && *cursor.tileInfoOpen) {
        CellRect(cursor.inspectedCell, mn, mx);
        BoldRect(lines, mn, mx, SELECTED, seed);
    }

    // ---- Cursor: the hovered building's footprint, else the cell under the mouse
    if (!cursor.valid) return;
    const bool hasHover = cursor.hovered != inspected && FootprintRect(registry, cursor.hovered, mn, mx);
    if (!hasHover) CellRect(cursor.cell, mn, mx);
    if (cursor.pickupProgress > 0.0f) {
        // Right mouse held: the outline turns red and an inner square closes in as the pickup timer runs
        if (!FootprintRect(registry, cursor.hovered, mn, mx)) CellRect(cursor.cell, mn, mx);
        const float t = std::min(cursor.pickupProgress, 1.0f);
        BoldRect(lines, mn, mx, glm::mix(HOVER, PICKUP, t), seed);
        const glm::vec2 c = (mn + mx) * 0.5f, half = (mx - mn) * 0.5f * (1.0f - t);
        GroundRect(lines, c - half, c + half, PICKUP, seed, LIFT + 0.04f);
    } else {
        GroundRect(lines, mn, mx, HOVER, seed);
    }
}

} // namespace WorldOverlay
