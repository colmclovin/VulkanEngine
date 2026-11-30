#pragma once
#include <glm/glm.hpp>

namespace GpuNoiseMatch {
    float HashSeed(float seed);
    float SimplexNoise2D(glm::vec2 v);
    float Fbm(glm::vec2 pos, int octaves, float frequency, float lacunarity, float gain);
    float RidgedNoise(glm::vec2 pos, int octaves, float frequency, float lacunarity, float gain);

    float GetAridity(float worldX, float worldZ, float seed);
    float GetElevationTrigger(float worldX, float worldZ, float seed);
    float GetLatitude(float worldZ);
    int DetermineBiome(float worldX, float worldZ, float seed);   // returns BIOME_* int constant

    float GetBiomeHeightScale(int biomeId);
    float SampleRawHeightForBiome(float worldX, float worldZ, int biomeId, float seed);
    void SampleBiomeWeights(float worldX, float worldZ, float seed, float weights[6]);
    // Exact noise height at a point. The rendered terrain only matches this AT mesh vertices;
    // between them the mesh is flat triangles, so use SampleSurfaceHeight to stand things on the ground.
    float SampleHeight(float worldX, float worldZ, float seed);
    float SampleMeshHeight(float worldX, float worldZ, float seed, float cellSize);
    float SampleHeightFast(float worldX, float worldZ, float seed);

    // Spacing between terrain mesh vertices: ChunkManager::CHUNK_WORLD_SIZE / (CHUNK_VERTEX_RESOLUTION - 1).
    // ChunkManager static_asserts that these stay in sync.
    constexpr float TERRAIN_MESH_CELL_SIZE = 32.0f / 15.0f;

    // Height of the water surface in lakes. MUST match WATER_LEVEL in Shaders/Include/terrain.glsl.
    constexpr float WATER_LEVEL = -1.0f;

    // Height of the rendered terrain surface (interpolated across the mesh triangle) — use for placing units/players.
    inline float SampleSurfaceHeight(float worldX, float worldZ, float seed) {
        return SampleMeshHeight(worldX, worldZ, seed, TERRAIN_MESH_CELL_SIZE);
    }

    // Water only fills lake biomes: where the blended lake weight is at least this. MUST match
    // LAKE_WATER_MIN in Shaders/water.frag.
    constexpr float LAKE_WATER_MIN = 0.2f;
    // Lake share of the terrain blend at a point (same as the material weight terrain.glsl gives the GPU)
    float GetLakeWeight(float worldX, float worldZ, float seed);

    // Standing on ground this far below the water surface counts as wading
    constexpr float WADE_DEPTH = 0.3f;
    constexpr float WATER_MOVE_SPEED_MULTIPLIER = 0.5f;   // movement speed while wading
    // groundY: the height something is standing at (units/players are kept on the surface).
    // The height test is cheap and rules out almost everything; the lake test only runs below the waterline.
    inline bool IsWading(float worldX, float worldZ, float groundY, float seed) {
        return groundY < WATER_LEVEL - WADE_DEPTH && GetLakeWeight(worldX, worldZ, seed) >= LAKE_WATER_MIN;
    }
}

// Match biome.glsl's constants exactly
constexpr int BIOME_PLAINS = 0;
constexpr int BIOME_DESERT = 1;
constexpr int BIOME_TUNDRA = 2;
constexpr int BIOME_HILLS = 3;
constexpr int BIOME_MOUNTAINS = 4;
constexpr int BIOME_LAKE = 5;