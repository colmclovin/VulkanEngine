// FogOfWar.cpp
#include "FogOfWar.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "../Components/Components.h"

std::vector<std::pair<ChunkCoord, uint64_t>> FogOfWar::GetExploredMasks() const {
    std::vector<std::pair<ChunkCoord, uint64_t>> out;
    out.reserve(m_Chunks.size());
    for (const auto &[coord, chunk] : m_Chunks) {
        uint64_t mask = 0;
        for (int i = 0; i < CELLS_PER_CHUNK * CELLS_PER_CHUNK; i++)
            if (chunk.cells[i] != Unexplored) mask |= uint64_t(1) << i;
        if (mask) out.emplace_back(coord, mask);
    }
    return out;
}

void FogOfWar::SetExploredMask(ChunkCoord coord, uint64_t mask) {
    FogChunk &chunk = m_Chunks[coord];
    for (int i = 0; i < CELLS_PER_CHUNK * CELLS_PER_CHUNK; i++)
        chunk.cells[i] = (mask >> i) & 1 ? Explored : Unexplored;
    m_Dirty = true;
    m_Revision++;
}

void FogOfWar::Update(entt::registry& registry, uint8_t team) {
    size_t h = 1469598103u;
    {
        auto v = registry.view<TransformComponent, VisionComponent, TeamComponent>();
        for (auto e : v) {
            if (v.get<TeamComponent>(e).team != team) continue;
            glm::vec3 p = v.get<TransformComponent>(e).Position;
            h = h * 1099511628211u + (size_t)(int)std::floor(p.x / CELL);
            h = h * 1099511628211u + (size_t)(int)std::floor(p.z / CELL);
        }
    }
    if (h == m_LastHash) return; // nothing moved a cell, so the grid is unchanged
    m_LastHash = h;
    m_Dirty = true;
    m_Revision++;

    // Demote last tick's visible cells to explored
    for (auto& [coord, chunk] : m_Chunks)
        for (auto& c : chunk.cells)
            if (c == Visible) c = Explored;

    auto view = registry.view<TransformComponent, VisionComponent, TeamComponent>();
    for (auto e : view) {
        if (view.get<TeamComponent>(e).team != team) continue;
        glm::vec3 p = view.get<TransformComponent>(e).Position;
        float r = view.get<VisionComponent>(e).radius;

        int minX = (int)std::floor((p.x - r) / CELL), maxX = (int)std::floor((p.x + r) / CELL);
        int minZ = (int)std::floor((p.z - r) / CELL), maxZ = (int)std::floor((p.z + r) / CELL);
        for (int cz = minZ; cz <= maxZ; cz++) {
            for (int cx = minX; cx <= maxX; cx++) {
                float dx = (cx + 0.5f) * CELL - p.x, dz = (cz + 0.5f) * CELL - p.z;
                if (dx * dx + dz * dz > r * r) continue;

                ChunkCoord cc{ (int)std::floor((float)cx / CELLS_PER_CHUNK), (int)std::floor((float)cz / CELLS_PER_CHUNK) };
                int lx = cx - cc.x * CELLS_PER_CHUNK, lz = cz - cc.z * CELLS_PER_CHUNK;
                m_Chunks[cc].cells[lz * CELLS_PER_CHUNK + lx] = Visible;
            }
        }
    }
}

void FogOfWar::FillWindowScaled(uint8_t *out, float originX, float originZ, int size, float worldPerTexel) const {
    memset(out, 0, size_t(size) * size);
    const float chunkWorld = CELLS_PER_CHUNK * CELL;
    const float windowWorld = size * worldPerTexel;

    for (const auto &[cc, chunk] : m_Chunks) {
        float chunkX = cc.x * chunkWorld, chunkZ = cc.z * chunkWorld;
        if (chunkX + chunkWorld <= originX || chunkZ + chunkWorld <= originZ ||
            chunkX >= originX + windowWorld || chunkZ >= originZ + windowWorld) continue;

        for (int lz = 0; lz < CELLS_PER_CHUNK; lz++) {
            for (int lx = 0; lx < CELLS_PER_CHUNK; lx++) {
                uint8_t s = chunk.cells[lz * CELLS_PER_CHUNK + lx];
                if (s == Unexplored) continue;
                uint8_t value = s == Visible ? 255 : 128;

                // Texels this cell overlaps
                float x0 = (chunkX + lx * CELL - originX) / worldPerTexel, z0 = (chunkZ + lz * CELL - originZ) / worldPerTexel;
                int tx0 = std::max(0, (int)std::floor(x0)), tx1 = std::min(size - 1, (int)std::ceil(x0 + CELL / worldPerTexel) - 1);
                int tz0 = std::max(0, (int)std::floor(z0)), tz1 = std::min(size - 1, (int)std::ceil(z0 + CELL / worldPerTexel) - 1);
                for (int tz = tz0; tz <= tz1; tz++)
                    for (int tx = tx0; tx <= tx1; tx++) {
                        uint8_t &o = out[tz * size + tx];
                        o = std::max(o, value);
                    }
            }
        }
    }
}

uint8_t FogOfWar::GetState(float worldX, float worldZ) const {
    int cx = (int)std::floor(worldX / CELL), cz = (int)std::floor(worldZ / CELL);
    ChunkCoord cc{ (int)std::floor((float)cx / CELLS_PER_CHUNK), (int)std::floor((float)cz / CELLS_PER_CHUNK) };
    auto it = m_Chunks.find(cc);
    if (it == m_Chunks.end()) return Unexplored;
    int lx = cx - cc.x * CELLS_PER_CHUNK, lz = cz - cc.z * CELLS_PER_CHUNK;
    return it->second.cells[lz * CELLS_PER_CHUNK + lx];
}
void FogOfWar::FillWindow(uint8_t *out, float originX, float originZ, int size) const {
    memset(out, 0, size * size);
    int ox = (int)std::lround(originX / CELL);
    int oz = (int)std::lround(originZ / CELL);

    for (const auto &[cc, chunk] : m_Chunks) {
        int bx = cc.x * CELLS_PER_CHUNK - ox;
        int bz = cc.z * CELLS_PER_CHUNK - oz;
        if (bx + CELLS_PER_CHUNK <= 0 || bz + CELLS_PER_CHUNK <= 0 || bx >= size || bz >= size) continue;

        for (int lz = 0; lz < CELLS_PER_CHUNK; lz++) {
            int z = bz + lz;
            if (z < 0 || z >= size) continue;
            for (int lx = 0; lx < CELLS_PER_CHUNK; lx++) {
                int x = bx + lx;
                if (x < 0 || x >= size) continue;
                uint8_t s = chunk.cells[lz * CELLS_PER_CHUNK + lx];
                out[z * size + x] = (s == Visible) ? 255 : (s == Explored ? 128 : 0);
            }
        }
    }
}