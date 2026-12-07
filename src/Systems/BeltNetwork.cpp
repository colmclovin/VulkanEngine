#include "BeltNetwork.h"
#include "MachineIO.h"
#include "../Components/Components.h"
#include "../Game/BuildingPorts.h"
#include "../Rendering/BeltMeshes.h"
#include "../Rendering/Frustum.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace {
constexpr float EPS = 1e-4f;
constexpr float GRID = 1.0f;   // belt tiles are one placement-grid cell (PlacementSystem uses 1.0 too)
constexpr float HALF_PI = 1.57079632679f;

glm::ivec2 GridDir(glm::vec3 d) {
    if (std::abs(d.x) > std::abs(d.z)) return { d.x > 0 ? 1 : -1, 0 };
    return { 0, d.z > 0 ? 1 : -1 };
}
GridCoord Step(GridCoord c, glm::ivec2 d) { return { c.x + d.x, c.z + d.y }; }
size_t Mix(size_t h, size_t v) { return h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2)); }
} // namespace

// ============================================================================
// Line primitives
// ============================================================================

void BeltNetwork::Advance(Line &l, float d) {
    auto &items = l.items;
    const size_t n = items.size();
    size_t k = l.compressed;
    while (k < n && items[k].gap <= (k == 0 ? 0.0f : ITEM_SPACING) + EPS) k++;   // newly bunched-up items

    float moved = 0.0f;
    while (d > 0.0f && k < n) {
        const float minGap = k == 0 ? 0.0f : ITEM_SPACING;
        const float room = items[k].gap - minGap;
        if (room <= EPS) {
            k++;
            continue;
        }
        const float m = std::min(room, d);
        items[k].gap -= m;   // item k and everything behind it move forward by m
        d -= m;
        moved += m;
        if (m >= room) {
            items[k].gap = minGap;
            k++;
        }
    }
    l.compressed = k;
    if (moved > 0.0f) {
        l.totalGap -= moved;
        l.version++;
    }
}

bool BeltNetwork::CanInsert(const Line &l, float d, size_t *index) {
    if (d < 0.0f || d > (float)l.tiles.size() + EPS) return false;
    const size_t n = l.items.size();
    size_t idx = n;
    if (n == 0 || d >= l.totalGap + ITEM_SPACING - EPS) {
        if (n > 0 && d < l.totalGap) return false;
    } else {
        float pos = 0.0f;
        bool found = false;
        for (size_t i = 0; i < n; i++) {
            const float prev = pos;
            pos += l.items[i].gap;
            if (pos >= d) {
                const bool aheadOk = i == 0 || d - prev >= ITEM_SPACING - EPS;
                const bool behindOk = pos - d >= ITEM_SPACING - EPS;
                if (!aheadOk || !behindOk) return false;
                idx = i;
                found = true;
                break;
            }
        }
        if (!found) return false;   // just behind the last item, closer than the spacing
    }
    if (index) *index = idx;
    return true;
}

void BeltNetwork::Insert(Line &l, float d, size_t idx, ItemId item) {
    const size_t n = l.items.size();
    float prevPos = 0.0f;
    if (idx == n) {
        prevPos = n ? l.totalGap : 0.0f;
    } else {
        for (size_t i = 0; i < idx; i++) prevPos += l.items[i].gap;
    }
    const Item added{ item, d - prevPos };
    if (idx < n) l.items[idx].gap -= added.gap;   // the item behind is now measured from the new one
    l.items.insert(l.items.begin() + idx, added);
    if (idx == n) l.totalGap = d;
    l.compressed = std::min(l.compressed, idx);
    l.version++;
}

void BeltNetwork::RemoveAt(Line &l, size_t i) {
    const float g = l.items[i].gap;
    if (i + 1 < l.items.size()) l.items[i + 1].gap += g;
    else l.totalGap -= g;
    l.items.erase(l.items.begin() + i);
    if (l.items.empty()) l.totalGap = 0.0f;
    l.compressed = std::min(l.compressed, i);
    l.version++;
}

glm::vec3 BeltNetwork::PointOnTile(const Tile &tile, float t) {
    const glm::vec2 c(tile.center.x, tile.center.z);
    const glm::vec2 in(tile.in), out(tile.out);
    glm::vec2 p;
    if (tile.in == tile.out) {
        p = c + out * (t - 0.5f);
    } else {
        // Quarter circle around the tile corner between the entry and exit edges (matches BeltMeshes' corners)
        const glm::vec2 pivot = c - in * 0.5f + out * 0.5f;
        const float a = t * HALF_PI;
        p = pivot + 0.5f * (-out * std::cos(a) + in * std::sin(a));
    }
    return { p.x, tile.center.y + BeltMeshes::SURFACE_HEIGHT, p.y };
}

glm::vec3 BeltNetwork::ItemPosition(const Line &l, float d) const {
    const int L = (int)l.tiles.size();
    const int i = std::clamp(L - 1 - (int)std::floor(d), 0, L - 1);
    const float t = std::clamp((float)(L - i) - d, 0.0f, 1.0f);
    return PointOnTile(l.tiles[i], t);
}

// ============================================================================
// Topology
// ============================================================================

size_t BeltNetwork::Fingerprint(entt::registry &registry) const {
    size_t h = 1469598103934665603ull;
    auto belts = registry.view<BeltComponent, TransformComponent>(entt::exclude<GhostComponent>);
    for (auto e : belts) {
        glm::ivec2 d = GridDir(belts.get<BeltComponent>(e).direction);
        h = Mix(h, (size_t)entt::to_integral(e));
        h = Mix(h, (size_t)((d.x + 1) * 3 + d.y + 1));
    }
    auto ports = registry.view<PortsComponent>();
    for (auto e : ports) {
        h = Mix(h, (size_t)entt::to_integral(e) * 31u + 7u);
        for (const Port &p : ports.get<PortsComponent>(e).ports)   // ports move when a building turns
            h = Mix(h, (size_t)(uint32_t)p.cell.x * 73856093u ^ (size_t)(uint32_t)p.cell.z * 19349663u ^ (size_t)p.kind);
    }
    return h;
}

void BeltNetwork::ParkItemsOnTiles(entt::registry &registry) const {
    for (auto e : registry.view<BeltComponent>()) registry.get<BeltComponent>(e).items.clear();
    for (const Line &l : m_Lines) {
        const int L = (int)l.tiles.size();
        float pos = 0.0f;
        for (const Item &item : l.items) {
            pos += item.gap;
            const int i = std::clamp(L - 1 - (int)std::floor(pos), 0, L - 1);
            const entt::entity e = l.tiles[i].entity;
            if (!registry.valid(e) || !registry.all_of<BeltComponent>(e)) continue;   // tile removed: its items go too
            registry.get<BeltComponent>(e).items.push_back({ item.item, std::clamp((float)(L - i) - pos, 0.0f, 1.0f) });
        }
    }
}

void BeltNetwork::LoadItemsFromTiles(entt::registry &registry, Line &l) {
    std::vector<std::pair<float, ItemId>> found;
    const int L = (int)l.tiles.size();
    for (int i = 0; i < L; i++) {
        auto *belt = registry.try_get<BeltComponent>(l.tiles[i].entity);
        if (!belt) continue;
        for (const BeltTileItem &it : belt->items)
            if (it.item != ItemId::None) found.push_back({ (float)(L - i) - std::clamp(it.offset, 0.0f, 1.0f), it.item });
        belt->items.clear();
    }
    std::sort(found.begin(), found.end(), [](auto &a, auto &b) { return a.first < b.first; });
    float prev = 0.0f;
    for (auto &[d, item] : found) {
        l.items.push_back({ item, std::max(d - prev, 0.0f) });
        prev = std::max(d, prev);
    }
    l.totalGap = prev;
    l.compressed = 0;
    l.version++;
}

void BeltNetwork::Rebuild(entt::registry &registry, const PlacementGrid &grid) {
    if (m_Built) ParkItemsOnTiles(registry);
    m_Lines.clear();
    m_Outputs.clear();
    m_TileLookup.clear();

    // Tiles, and a cell -> tile lookup
    std::vector<Tile> tiles;
    std::unordered_map<GridCoord, int, GridCoordHash> at;
    auto belts = registry.view<BeltComponent, TransformComponent>(entt::exclude<GhostComponent>);
    for (auto e : belts) {
        const glm::vec3 p = belts.get<TransformComponent>(e).Position;
        const glm::ivec2 d = GridDir(belts.get<BeltComponent>(e).direction);
        Tile t{ e, PlacementGrid::WorldToGrid(p, GRID), d, d, p };
        at[t.cell] = (int)tiles.size();
        tiles.push_back(t);
    }
    auto tileAt = [&](GridCoord c) {
        auto f = at.find(c);
        return f == at.end() ? -1 : f->second;
    };
    const int N = (int)tiles.size();

    // Which neighbour feeds each tile: the one straight behind, else a single one from the side (= a corner).
    // A tile fed from both sides, or from the side while also fed from behind, takes the extra belt as a
    // side-load into its line instead.
    std::vector<int> primary(N, -1), succ(N, -1);
    for (int i = 0; i < N; i++) {
        Tile &t = tiles[i];
        const int behind = tileAt(Step(t.cell, -t.out));
        if (behind >= 0 && tiles[behind].out == t.out) {
            primary[i] = behind;
        } else {
            const glm::ivec2 side(-t.out.y, t.out.x);
            int found = -1, count = 0;
            for (glm::ivec2 s : { side, -side }) {
                const int n = tileAt(Step(t.cell, s));
                if (n >= 0 && tiles[n].out == -s) {
                    found = n;
                    count++;
                }
            }
            if (count == 1) primary[i] = found;
        }
        if (primary[i] >= 0) {
            t.in = tiles[primary[i]].out;
            succ[primary[i]] = i;
        }
    }

    // Lines: follow successors from every tile nothing feeds; whatever's left over is a closed loop
    std::vector<int> lineOf(N, -1);
    std::vector<bool> isLoop;
    auto follow = [&](int start) {
        Line l;
        const int li = (int)m_Lines.size();
        int cur = start;
        while (cur >= 0 && lineOf[cur] < 0) {
            lineOf[cur] = li;
            l.tiles.push_back(tiles[cur]);
            cur = succ[cur];
        }
        isLoop.push_back(cur == start);
        m_Lines.push_back(std::move(l));
    };
    for (int i = 0; i < N; i++)
        if (primary[i] < 0) follow(i);
    for (int i = 0; i < N; i++)
        if (lineOf[i] < 0) follow(i);

    for (int li = 0; li < (int)m_Lines.size(); li++) {
        Line &l = m_Lines[li];
        glm::vec3 sum(0.0f);
        for (int idx = 0; idx < (int)l.tiles.size(); idx++) {
            const Tile &t = l.tiles[idx];
            m_TileLookup[t.entity] = { li, idx };
            sum += t.center;

            // Mesh and rotation for the tile's shape
            auto mesh = BeltMeshes::Get(BeltMeshes::ShapeFor(t.in, t.out));
            auto *mc = registry.try_get<MeshComponent>(t.entity);
            if (!mc || mc->mesh != mesh) registry.emplace_or_replace<MeshComponent>(t.entity, MeshComponent{ mesh });
            registry.get<TransformComponent>(t.entity).Rotation =
                glm::angleAxis(std::atan2((float)t.out.x, (float)t.out.y), glm::vec3(0, 1, 0));
        }
        l.boundsCenter = sum / (float)l.tiles.size();
        for (const Tile &t : l.tiles) l.boundsRadius = std::max(l.boundsRadius, glm::length(t.center - l.boundsCenter));
        l.boundsRadius += 1.5f;
    }

    // Where each line's front item goes
    for (int li = 0; li < (int)m_Lines.size(); li++) {
        Line &l = m_Lines[li];
        if (isLoop[li]) {
            l.sink = Sink::Loop;
            continue;
        }
        const Tile &end = l.tiles.back();
        const GridCoord next = Step(end.cell, end.out);
        const int n = tileAt(next);
        if (n >= 0) {
            if (tiles[n].out != -end.out) {   // not head-on: side-load into the other line at that tile
                auto [tl, tidx] = m_TileLookup[tiles[n].entity];
                l.sink = Sink::Belt;
                l.sinkLine = tl;
                l.sinkDistance = (float)m_Lines[tl].tiles.size() - (float)tidx - 0.5f;
            }
            continue;
        }
        const entt::entity b = grid.GetEntityAt(next);
        if (!registry.valid(b)) continue;
        if (auto *pc = registry.try_get<PortsComponent>(b)) {
            for (const Port &p : pc->ports) {
                if (p.kind == PortKind::Input && p.cell == next && p.Outside() == end.cell) {
                    l.sink = Sink::Machine;
                    l.sinkMachine = b;
                    break;
                }
            }
        }
    }

    // Building outputs: a belt just outside an output port, not pointing back into the building
    auto pv = registry.view<PortsComponent>();
    for (auto b : pv) {
        for (const Port &p : pv.get<PortsComponent>(b).ports) {
            if (p.kind != PortKind::Output) continue;
            const int ti = tileAt(p.Outside());
            if (ti < 0 || tiles[ti].out == -p.dir) continue;
            auto [li, idx] = m_TileLookup[tiles[ti].entity];
            m_Outputs.push_back({ b, li, (float)m_Lines[li].tiles.size() - (float)idx - 0.5f });
        }
    }

    for (Line &l : m_Lines) LoadItemsFromTiles(registry, l);
}

// ============================================================================
// Per tick
// ============================================================================

void BeltNetwork::Update(entt::registry &registry, const PlacementGrid &grid, float dt) {
    const size_t fp = Fingerprint(registry);
    if (!m_Built || fp != m_Fingerprint) {
        Rebuild(registry, grid);
        m_Fingerprint = fp;
        m_Built = true;
    }

    // Machines -> belts
    for (OutputLink &o : m_Outputs) {
        Line &l = m_Lines[o.line];
        if (o.triedVersion == l.version) continue;   // the spot was taken last time and nothing has moved since
        const ItemId item = MachineIO::PeekOutput(registry, o.machine);
        if (item == ItemId::None) continue;
        size_t idx;
        if (!CanInsert(l, o.distance, &idx)) {
            o.triedVersion = l.version;
            continue;
        }
        MachineIO::TakeOutput(registry, o.machine);
        Insert(l, o.distance, idx, item);
    }

    // Move, then hand front items on
    const float step = BELT_SPEED * dt;
    for (Line &l : m_Lines) {
        if (l.items.empty()) continue;
        Advance(l, step);
        if (l.items.front().gap > EPS) continue;

        const ItemId item = l.items.front().item;
        switch (l.sink) {
        case Sink::Machine:
            if (MachineIO::TryAccept(registry, l.sinkMachine, item)) RemoveAt(l, 0);
            break;
        case Sink::Belt: {
            Line &target = m_Lines[l.sinkLine];
            if (l.sinkTriedVersion == target.version) break;
            size_t idx;
            if (CanInsert(target, l.sinkDistance, &idx)) {
                RemoveAt(l, 0);
                Insert(target, l.sinkDistance, idx, item);
            } else {
                l.sinkTriedVersion = target.version;
            }
            break;
        }
        case Sink::Loop: {
            // The end feeds the start: move the front item to the back, if there's room there
            const float back = (float)l.tiles.size() - EPS;
            if (l.items.size() == 1) {
                l.items.front().gap = back;
                l.totalGap = back;
                l.compressed = 0;
                l.version++;
            } else if (back - l.totalGap >= ITEM_SPACING) {
                RemoveAt(l, 0);
                size_t idx;
                if (CanInsert(l, back, &idx)) Insert(l, back, idx, item);
            }
            break;
        }
        default:
            break;
        }
    }
}

// ============================================================================
// Access
// ============================================================================

bool BeltNetwork::FindTile(entt::entity tile, int &line, int &index) const {
    auto f = m_TileLookup.find(tile);
    if (f == m_TileLookup.end()) return false;
    line = f->second.first;
    index = f->second.second;
    return true;
}

ItemId BeltNetwork::TryTakeFromTile(entt::registry &, entt::entity tile) {
    int li, idx;
    if (!FindTile(tile, li, idx)) return ItemId::None;
    Line &l = m_Lines[li];
    const float L = (float)l.tiles.size();
    const float lo = L - 1.0f - idx, hi = L - idx;
    float pos = 0.0f;
    for (size_t i = 0; i < l.items.size(); i++) {
        pos += l.items[i].gap;
        if (pos > hi + EPS) break;
        if (pos >= lo - EPS) {
            const ItemId item = l.items[i].item;
            RemoveAt(l, i);
            return item;
        }
    }
    return ItemId::None;
}

bool BeltNetwork::TryInsertAtTile(entt::registry &, entt::entity tile, ItemId item) {
    int li, idx;
    if (!FindTile(tile, li, idx)) return false;
    Line &l = m_Lines[li];
    const float d = (float)l.tiles.size() - (float)idx - 0.5f;
    size_t at;
    if (!CanInsert(l, d, &at)) return false;
    Insert(l, d, at, item);
    return true;
}

std::vector<ItemId> BeltNetwork::TakeAllOnTile(entt::entity tile) {
    std::vector<ItemId> taken;
    int li, idx;
    if (!FindTile(tile, li, idx)) return taken;
    Line &l = m_Lines[li];
    const float L = (float)l.tiles.size();
    const float lo = L - 1.0f - idx, hi = L - idx;
    std::vector<size_t> remove;
    float pos = 0.0f;
    for (size_t i = 0; i < l.items.size(); i++) {
        pos += l.items[i].gap;
        if (pos >= lo - EPS && pos <= hi + EPS) remove.push_back(i);
    }
    for (auto it = remove.rbegin(); it != remove.rend(); ++it) {
        taken.push_back(l.items[*it].item);
        RemoveAt(l, *it);
    }
    return taken;
}

void BeltNetwork::WriteItemsToComponents(entt::registry &registry) const { ParkItemsOnTiles(registry); }

void BeltNetwork::ClearComponentItems(entt::registry &registry) {
    for (auto e : registry.view<BeltComponent>()) registry.get<BeltComponent>(e).items.clear();
}

void BeltNetwork::CollectVisibleItems(const Frustum &frustum, std::vector<ItemInstance> &out) const {
    for (const Line &l : m_Lines) {
        if (l.items.empty() || !frustum.ContainsSphere(l.boundsCenter, l.boundsRadius)) continue;
        float pos = 0.0f;
        for (const Item &item : l.items) {
            pos += item.gap;
            out.push_back({ item.item, ItemPosition(l, pos) });
        }
    }
}

bool BeltNetwork::GetTileInfo(entt::entity tile, TileInfo &out) const {
    int li, idx;
    if (!FindTile(tile, li, idx)) return false;
    const Line &l = m_Lines[li];
    out.lineIndex = li;
    out.lineLength = (int)l.tiles.size();
    out.itemsOnLine = (int)l.items.size();
    out.compressed = !l.items.empty() && l.compressed >= l.items.size();
    const float L = (float)l.tiles.size(), lo = L - 1.0f - idx, hi = L - idx;
    float pos = 0.0f;
    for (const Item &item : l.items) {
        pos += item.gap;
        if (pos >= lo && pos < hi) out.itemsOnTile++;
    }
    switch (l.sink) {
    case Sink::Belt: out.sink = "side-loads onto a belt"; break;
    case Sink::Machine: out.sink = "machine input"; break;
    case Sink::Loop: out.sink = "loop"; break;
    default: out.sink = "nothing (items stop at the end)"; break;
    }
    return true;
}

size_t BeltNetwork::ItemCount() const {
    size_t n = 0;
    for (const Line &l : m_Lines) n += l.items.size();
    return n;
}
