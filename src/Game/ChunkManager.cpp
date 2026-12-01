// ChunkManager.cpp
#include "ChunkManager.h"
#include <algorithm>
#include <unordered_set>
#include "ChunkGenerator.h"
#include "../Renderer/TerrainRenderer.h"
#include "../Renderer/TreeRenderer.h"
#include "../Utils/GpuNoiseMatch.h"

// CPU height sampling assumes this vertex spacing; change both together
static_assert(ChunkManager::MESH_CELL_SIZE == GpuNoiseMatch::TERRAIN_MESH_CELL_SIZE,
              "GpuNoiseMatch::TERRAIN_MESH_CELL_SIZE must match the chunk mesh spacing");

namespace {
    constexpr float BASELINE_ISO_DISTANCE = 20.0f; // camera distance at which the load radius is 1x
    constexpr float BEHIND_RADIUS_FRACTION = 0.35f; // chunks behind the camera load out to 35% of the radius
    constexpr size_t MAX_DEPLETION_ENTRIES = 4;    // must match depletionEntries[] in chunk_generate_pass1.comp
    // Chunks generated per frame. Zoomed out, panning or rotating can queue hundreds of chunks at once;
    // generating them all in one command buffer can run past the OS GPU timeout (TDR) on weaker GPUs.
    constexpr size_t MAX_GENERATIONS_PER_FRAME = 24;

    // Chunks within a radius of center that's full-size in front of the camera and shrinks behind it,
    // all scaled up by zoomFactor.
    std::vector<ChunkCoord> ComputeDesiredChunks(ChunkCoord centerChunk, glm::vec3 cameraForward, float zoomFactor) {
        glm::vec2 forward2D = glm::normalize(glm::vec2(cameraForward.x, cameraForward.z));
        const float radius = static_cast<float>(ChunkManager::LOAD_RADIUS_CHUNKS);
        const int loopRadius = static_cast<int>(radius * zoomFactor);

        std::vector<ChunkCoord> desired;
        for (int dz = -loopRadius; dz <= loopRadius; dz++) {
            for (int dx = -loopRadius; dx <= loopRadius; dx++) {
                float distance = glm::length(glm::vec2(dx, dz));
                bool include = distance < 0.001f;
                if (!include) {
                    float facing = glm::dot(glm::vec2(dx, dz) / distance, forward2D); // -1 behind .. +1 ahead
                    float effectiveRadius = glm::mix(radius * BEHIND_RADIUS_FRACTION, radius, (facing + 1.0f) * 0.5f);
                    include = distance <= effectiveRadius * zoomFactor;
                }
                if (include) desired.push_back({ centerChunk.x + dx, centerChunk.z + dz });
            }
        }
        return desired;
    }

    // Culling sphere (xyz center, w radius) around a chunk's terrain and trees. Full height sampling is far
    // too slow to run for every chunk streamed in, so this only checks the elevation trigger (3 noise
    // lookups) at the corners and center, and picks a conservative height band from it. The trigger
    // changes very slowly, so a chunk below the hills/mountains thresholds can't contain either.
    // Height bands include room for trees (~6 units) and must cover the ranges in terrain.glsl.
    glm::vec4 ChunkBoundingSphere(ChunkCoord coord, float seed) {
        const float size = ChunkManager::CHUNK_WORLD_SIZE;
        float maxTrigger = 0.0f;
        for (int iz = 0; iz <= 2; iz += 2)
            for (int ix = 0; ix <= 2; ix += 2)
                maxTrigger = std::max(maxTrigger, GpuNoiseMatch::GetElevationTrigger((coord.x + ix * 0.5f) * size, (coord.z + iz * 0.5f) * size, seed));
        maxTrigger = std::max(maxTrigger, GpuNoiseMatch::GetElevationTrigger((coord.x + 0.5f) * size, (coord.z + 0.5f) * size, seed));

        float minY, maxY;
        if (maxTrigger < 0.22f)      { minY = -8.0f;  maxY = 22.0f;  } // gentle biomes and lakes only
        else if (maxTrigger < 0.42f) { minY = -16.0f; maxY = 36.0f;  } // up to hills
        else                         { minY = -16.0f; maxY = 130.0f; } // mountains
        glm::vec3 center((coord.x + 0.5f) * size, (minY + maxY) * 0.5f, (coord.z + 0.5f) * size);
        constexpr float CANOPY_OVERHANG = 4.0f;   // tree crowns reach past the chunk edge
        float halfWidth = size * 0.5f + CANOPY_OVERHANG;
        return glm::vec4(center, glm::length(glm::vec3(halfWidth, (maxY - minY) * 0.5f, halfWidth)));
    }
}

ChunkCoord ChunkManager::WorldToChunkCoord(glm::vec3 worldPos) {
    return {
        static_cast<int>(std::floor(worldPos.x / CHUNK_WORLD_SIZE)),
        static_cast<int>(std::floor(worldPos.z / CHUNK_WORLD_SIZE))
    };
}

void ChunkManager::Update(glm::vec3 center, glm::vec3 cameraForward, float isoDistance, TerrainRenderer *terrainRenderer,
                          TreeRenderer *treeRenderer) {
    float zoomFactor = glm::clamp(isoDistance / BASELINE_ISO_DISTANCE, 1.0f, MAX_ZOOM_FACTOR);
    m_LastCenterChunk = WorldToChunkCoord(center);
    std::vector<ChunkCoord> desired = ComputeDesiredChunks(m_LastCenterChunk, cameraForward, zoomFactor);

    // Allocate GPU slots for newly desired chunks and queue them for generation
    for (auto &coord : desired) {
        if (m_LoadedChunks.count(coord)) continue;

        auto terrainSlot = terrainRenderer->AllocateChunkSlot();
        if (!terrainSlot) continue; // pool full this frame, try again next frame

        auto treeSlot = treeRenderer->AllocateChunkSlot();
        if (!treeSlot) {
            terrainRenderer->FreeChunkSlot(*terrainSlot); // keep terrain and tree slots paired
            continue;
        }

        Chunk chunk;
        chunk.coord = coord;
        chunk.terrainSlot = *terrainSlot;
        chunk.treeSlot = *treeSlot;
        m_LoadedChunks[coord] = chunk;
        m_PendingGpuGeneration.push_back(coord);
    }

    // Unload chunks that are no longer desired
    std::unordered_set<ChunkCoord, ChunkCoordHash> desiredSet(desired.begin(), desired.end());
    std::vector<ChunkCoord> toUnload;
    for (auto &[coord, chunk] : m_LoadedChunks)
        if (!desiredSet.count(coord)) toUnload.push_back(coord);
    for (auto &coord : toUnload) UnloadChunk(coord, terrainRenderer, treeRenderer);
}

void ChunkManager::UnloadChunk(ChunkCoord coord, TerrainRenderer *terrainRenderer, TreeRenderer *treeRenderer) {
    auto it = m_LoadedChunks.find(coord);
    if (it == m_LoadedChunks.end()) return;

    if (it->second.terrainSlot != UINT32_MAX) terrainRenderer->FreeChunkSlot(it->second.terrainSlot);
    if (it->second.treeSlot != UINT32_MAX) treeRenderer->FreeChunkSlot(it->second.treeSlot);
    m_LoadedChunks.erase(it);
}

void ChunkManager::UnloadAll(TerrainRenderer *terrainRenderer, TreeRenderer *treeRenderer) {
    std::vector<ChunkCoord> coords;
    coords.reserve(m_LoadedChunks.size());
    for (auto &[coord, chunk] : m_LoadedChunks) coords.push_back(coord);
    for (auto &coord : coords) UnloadChunk(coord, terrainRenderer, treeRenderer);

    m_LoadedChunks.clear();
    m_PendingGpuGeneration.clear();
}

void ChunkManager::BeginInitialLoad(glm::vec3 playerPos, glm::vec3 cameraForward) {
    // Same shape Update() loads at normal zoom, so the loading screen finishes once those chunks exist
    m_InitialLoadTarget = ComputeDesiredChunks(WorldToChunkCoord(playerPos), cameraForward, 1.0f).size();
}

size_t ChunkManager::CountGeneratedChunks() const {
    size_t n = 0;
    for (auto &[coord, chunk] : m_LoadedChunks)
        if (chunk.isGenerated) n++;
    return n;
}

// Generation is spread over several frames, so count generated chunks, not just allocated ones
bool ChunkManager::IsInitialLoadComplete() const {
    return CountGeneratedChunks() >= m_InitialLoadTarget;
}

float ChunkManager::GetInitialLoadProgress() const {
    if (m_InitialLoadTarget == 0) return 1.0f;
    return glm::clamp((float)CountGeneratedChunks() / (float)m_InitialLoadTarget, 0.0f, 1.0f);
}

void ChunkManager::RecordPendingGeneration(VkCommandBuffer commandBuffer, ChunkGenerator *generator,
                                           TerrainRenderer *terrainRenderer, TreeRenderer *treeRenderer,
                                           const TerrainSettings &settings, const DepletionMap &depletionMap,
                                           const RemovedTreesMap &removedTreesMap) {
    // Nearest chunks first; anything past this frame's budget waits for the next frame
    const ChunkCoord c = m_LastCenterChunk;
    auto distSq = [c](const ChunkCoord &a) { int dx = a.x - c.x, dz = a.z - c.z; return dx * dx + dz * dz; };
    std::sort(m_PendingGpuGeneration.begin(), m_PendingGpuGeneration.end(),
              [&](const ChunkCoord &a, const ChunkCoord &b) { return distSq(a) < distSq(b); });

    std::vector<ChunkCoord> deferred;
    size_t generatedThisFrame = 0;
    for (auto &coord : m_PendingGpuGeneration) {
        auto it = m_LoadedChunks.find(coord);
        if (it == m_LoadedChunks.end() || it->second.isGenerated) continue;   // unloaded meanwhile, or a duplicate
        if (generatedThisFrame >= MAX_GENERATIONS_PER_FRAME) {
            deferred.push_back(coord);
            continue;
        }
        generatedThisFrame++;

        float chunkOriginX = coord.x * CHUNK_WORLD_SIZE;
        float chunkOriginZ = coord.z * CHUNK_WORLD_SIZE;

        // Depleted ore cells inside this chunk, so the shader can fade their color
        std::vector<glm::vec4> depletionEntries;
        for (auto &[gridCoord, fraction] : depletionMap.GetAll()) {
            float wx = static_cast<float>(gridCoord.x);
            float wz = static_cast<float>(gridCoord.z);
            if (wx >= chunkOriginX && wx < chunkOriginX + CHUNK_WORLD_SIZE && wz >= chunkOriginZ && wz < chunkOriginZ + CHUNK_WORLD_SIZE) {
                depletionEntries.push_back(glm::vec4(wx, wz, fraction, 0.0f));
                if (depletionEntries.size() >= MAX_DEPLETION_ENTRIES) break;
            }
        }

        // Trees chopped down in this chunk, so the shader skips them
        auto removedIt = removedTreesMap.GetAll().find(coord);
        auto removedIndices = removedIt != removedTreesMap.GetAll().end() ? removedIt->second : std::unordered_set<int>{};

        generator->RecordGenerateChunk(commandBuffer, it->second.terrainSlot, it->second.treeSlot, chunkOriginX, chunkOriginZ,
                                       MESH_CELL_SIZE, (float)settings.seed, depletionEntries, removedIndices);

        glm::vec4 bounds = ChunkBoundingSphere(coord, (float)settings.seed);
        terrainRenderer->UploadChunkBounds(it->second.terrainSlot, glm::vec3(bounds), bounds.w);
        treeRenderer->UploadChunkBounds(it->second.treeSlot, glm::vec3(bounds), bounds.w);
        it->second.isGenerated = true;
    }
    m_PendingGpuGeneration = std::move(deferred);
}

void ChunkManager::RequestChunkRegeneration(ChunkCoord coord) {
    auto it = m_LoadedChunks.find(coord);
    if (it == m_LoadedChunks.end()) return; // not loaded; it'll generate with current data when it loads

    it->second.isGenerated = false;
    m_PendingGpuGeneration.push_back(coord);
}

std::optional<uint32_t> ChunkManager::GetTreeSlotForChunk(ChunkCoord coord) const {
    auto it = m_LoadedChunks.find(coord);
    if (it == m_LoadedChunks.end() || !it->second.isGenerated) return std::nullopt;
    return it->second.treeSlot;
}
