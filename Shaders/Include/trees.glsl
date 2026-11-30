// Shaders/Include/trees.glsl
// Where trees grow. Shared by tree_generate.comp (the real trees) and minimap_trees.comp (their minimap dots),
// so both always agree.
//
// Trees are candidates on a TREE_CELL_SIZE grid, each jittered inside its cell. Whether a candidate grows comes
// from a low-frequency "forest" noise: inside forest patches nearly every cell has a tree, outside only a few
// scattered ones do, with a soft fringe between.
#ifndef TREES_GLSL
#define TREES_GLSL

#include "terrain.glsl"

const float TREE_CELL_SIZE = 8.0;          // must match ChunkGenerator's tree sampleSpacing

// ---- Forest tuning ----
const float FOREST_FREQUENCY = 0.004;      // forest patches are ~150-250 units across
const float FOREST_EDGE_LOW = 0.30;        // forest noise where the fringe starts...
const float FOREST_EDGE_HIGH = 0.55;       // ...and where it's full forest. Raise both for fewer forests
const float FOREST_WETNESS_BIAS = 0.35;    // wetter ground (low aridity) grows more forest

float hashJitter(vec2 pos, float salt) {
    vec2 wrapped = mod(pos, 1000.0);   // keep magnitude bounded, avoiding sin() precision loss at large inputs
    float h = dot(wrapped, vec2(12.9898, 78.233)) + salt;
    return fract(sin(h) * 43758.5453);
}

// 0 = open ground, 1 = deep forest
float forestAmount(vec2 p, float seed, float aridity) {
    float n = fbm(p * FOREST_FREQUENCY + vec2(hashSeed(seed + 8000.0)), 3, 1.0, 2.0, 0.5);
    n += (0.5 - aridity) * FOREST_WETNESS_BIAS;
    return smoothstep(FOREST_EDGE_LOW, FOREST_EDGE_HIGH, n);
}

// Chance that one grid cell holds a tree
float treeChance(float worldX, float worldZ, float seed) {
    int biomeId = determineBiome(worldX, worldZ, seed);

    float forestDensity, scatterDensity;   // chance per cell inside a forest / out in the open
    if (biomeId == BIOME_PLAINS)      { forestDensity = 0.85; scatterDensity = 0.03; }
    else if (biomeId == BIOME_HILLS)  { forestDensity = 0.90; scatterDensity = 0.05; }
    else if (biomeId == BIOME_TUNDRA) { forestDensity = 0.45; scatterDensity = 0.01; }
    else return 0.0;   // lakes, deserts, mountains

    if (getOreDepositAt(worldX, worldZ, seed).oreType != ORE_NONE) return 0.0;

    float forest = forestAmount(vec2(worldX, worldZ), seed, getAridity(worldX, worldZ, seed));
    return mix(scatterDensity, forestDensity, forest);
}

// The tree for the grid cell whose corner is (cellX, cellZ), if one grows there
bool placeTree(float cellX, float cellZ, float seed, out vec2 treePos) {
    vec2 cell = vec2(cellX, cellZ);
    treePos = cell;
    if (hashJitter(cell, 1.0) >= treeChance(cellX, cellZ, seed)) return false;

    treePos = cell + (vec2(hashJitter(cell, 2.0), hashJitter(cell, 3.0)) - 0.5) * TREE_CELL_SIZE;
    return true;
}

#endif
