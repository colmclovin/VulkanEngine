// Shaders/Include/terrain.glsl
#ifndef TERRAIN_GLSL
#define TERRAIN_GLSL

#include "biome.glsl"
#include "ore.glsl"

vec3 getBiomeColor(int biomeId) {
    if (biomeId == BIOME_PLAINS)    return vec3(0.35, 0.6, 0.25);
    if (biomeId == BIOME_DESERT)    return vec3(0.85, 0.75, 0.45);
    if (biomeId == BIOME_TUNDRA)    return vec3(0.85, 0.87, 0.9);
    if (biomeId == BIOME_HILLS)     return vec3(0.4, 0.55, 0.3);
    if (biomeId == BIOME_MOUNTAINS) return vec3(0.5, 0.48, 0.45);
    if (biomeId == BIOME_LAKE)      return vec3(0.2, 0.3, 0.5);
    return vec3(1.0, 0.0, 1.0);
}

// ---- Height tuning. MUST match the same constants in src/Utils/GpuNoiseMatch.cpp ----
const float GENTLE_FREQUENCY = 0.004;         // plains/desert/tundra: broad swells (~250 unit wavelength)
const float GENTLE_DETAIL_FREQUENCY = 0.035;  // small bumps on top (~30 units)
const float GENTLE_DETAIL_HEIGHT = 0.2;
const float RUGGED_FREQUENCY = 0.012;         // hills, and the rough surface of mountains
const float MOUNTAIN_FREQUENCY = 0.0035;      // ridgelines (~300 units between ridges)
const float MOUNTAIN_RIDGE_SOFTNESS = 0.03;   // rounds off the ridge crests (0 = knife-edge)
const float MOUNTAIN_ROUGHNESS = 2.0;
const float GENTLE_BASE_HEIGHT = 2.0;         // plains/desert/tundra sit this far above the water...
const float HILLS_BASE_HEIGHT = 4.0;          // ...and hills a bit higher, so only lakes (and rare dips) hold water
const float WATER_LEVEL = -1.0;               // MUST match GpuNoiseMatch::WATER_LEVEL
const float MOUNTAIN_RAMP_END = 0.80;         // elevation trigger where mountains reach full height (they start at 0.45)

// Plains/Desert/Tundra/Hills: amplitude of the noise. Mountains: peak height of the ridges. Lake: depth.
float getBiomeHeightScale(int biomeId) {
    if (biomeId == BIOME_PLAINS)    return 3.0;
    if (biomeId == BIOME_DESERT)    return 2.5;
    if (biomeId == BIOME_TUNDRA)    return 3.5;
    if (biomeId == BIOME_HILLS)     return 7.0;
    if (biomeId == BIOME_MOUNTAINS) return 150.0;
    if (biomeId == BIOME_LAKE)      return 4.0;
    return 1.0;
}
float smoothStepGLSL(float edge0, float edge1, float x) {
    float t = clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
// Like ridgedNoise, but each ridge's crest is rounded (sqrt(s^2 + k) instead of abs(s)), so mountains
// rise in broad ridges rather than knife-edged spikes
float softRidges(vec2 p, float seed) {
    float sum = 0.0, amplitude = 0.5;
    vec2 q = p * MOUNTAIN_FREQUENCY + vec2(hashSeed(seed + 5000.0));
    for (int i = 0; i < 3; i++) {
        float s = simplexNoise2D(q);
        float n = 1.0 - sqrt(s * s + MOUNTAIN_RIDGE_SOFTNESS);
        sum += n * n * amplitude;
        q *= 2.0;
        amplitude *= 0.45;
    }
    return sum;
}

float sampleRawHeightForBiome(float worldX, float worldZ, int biomeId, float seed) {
    float heightScale = getBiomeHeightScale(biomeId);
    vec2 p = vec2(worldX, worldZ);

    if (biomeId == BIOME_MOUNTAINS) {
        // Rounded ridgelines and tall peaks; a little fbm on top keeps the slopes from looking smooth
        float ridge = softRidges(p, seed);
        float rough = fbm(p * RUGGED_FREQUENCY + vec2(hashSeed(seed + 3000.0)), 4, 1.0, 2.0, 0.5);
        return ridge * heightScale + rough * MOUNTAIN_ROUGHNESS;
    }
    if (biomeId == BIOME_HILLS) {
        float n = fbm(p * RUGGED_FREQUENCY + vec2(hashSeed(seed + 3000.0)), 5, 1.0, 2.0, 0.5);
        return HILLS_BASE_HEIGHT + n * heightScale;
    }
    if (biomeId == BIOME_LAKE) {
        float n = simplexNoise2D(p * 0.01 + vec2(hashSeed(seed + 4000.0)));
        return -heightScale + n * 0.3;
    }
    // Gentle: low-frequency rolling ground plus a faint small-scale bump
    float swell = fbm(p * GENTLE_FREQUENCY + vec2(hashSeed(seed + 1000.0)), 3, 1.0, 2.0, 0.5);
    float detail = simplexNoise2D(p * GENTLE_DETAIL_FREQUENCY + vec2(hashSeed(seed + 6000.0)));
    return GENTLE_BASE_HEIGHT + swell * heightScale + detail * GENTLE_DETAIL_HEIGHT;
}

void sampleBiomeWeights(float worldX, float worldZ, float seed, out float weights[6]) {
    const float sampleRadius = 20.0;
    const int ringCount = 3;
    const int samplesPerRing = 12;

    for (int i = 0; i < 6; i++) weights[i] = 0.0;

    weights[determineBiome(worldX, worldZ, seed)] += 1.0;

    for (int r = 1; r <= ringCount; r++) {
        float ringRadius = sampleRadius * (float(r) / float(ringCount));
        float ringWeight = 1.0 - (float(r) / float(ringCount + 1));

        for (int i = 0; i < samplesPerRing; i++) {
            float angle = (float(i) / float(samplesPerRing)) * 6.28318530718;   // 2*PI
            float sx = worldX + cos(angle) * ringRadius;
            float sz = worldZ + sin(angle) * ringRadius;
            int b = determineBiome(sx, sz, seed);
            weights[b] += ringWeight;
        }
    }
}

struct TerrainSample {
    float height;
    // Per-vertex material weights for terrain.frag (layout in terrain_materials.glsl's unpackMaterials):
    //   x = desert weight minus tundra weight (they never touch, so one signed channel holds both)
    //   y = lake weight
    //   z = ore remaining (1 = untouched, fades toward 0 as it's mined)
    //   w = mountain weight
    vec4 material;
};

TerrainSample sampleTerrain(float worldX, float worldZ, float seed, uint depletionCount, vec4 depletionEntries[4]) {
    // --- Climate biome, ring-blended ---
    float weights[6];
    sampleBiomeWeights(worldX, worldZ, seed, weights);

    float totalWeight = 0.0;
    float climateHeight = 0.0;
    for (int b = 0; b < 6; b++) {
        if (weights[b] <= 0.0) continue;
        climateHeight += sampleRawHeightForBiome(worldX, worldZ, b, seed) * weights[b];
        totalWeight += weights[b];
    }
    climateHeight /= totalWeight;

    // --- Elevation trigger, smooth three-way blend ---
    float elevationTrigger = getElevationTrigger(worldX, worldZ, seed);

    float hillsWeight = smoothStepGLSL(0.25, 0.45, elevationTrigger) * (1.0 - smoothStepGLSL(0.55, 0.75, elevationTrigger));
    float mountainsWeight = smoothStepGLSL(0.45, MOUNTAIN_RAMP_END, elevationTrigger);
    float baseWeight = clamp(1.0 - max(hillsWeight, mountainsWeight), 0.0, 1.0);

    float totalElevWeight = baseWeight + hillsWeight + mountainsWeight;
    baseWeight /= totalElevWeight;
    hillsWeight /= totalElevWeight;
    mountainsWeight /= totalElevWeight;

    float hillsHeight = sampleRawHeightForBiome(worldX, worldZ, BIOME_HILLS, seed);
    float mountainsHeight = sampleRawHeightForBiome(worldX, worldZ, BIOME_MOUNTAINS, seed);

    float finalHeight = climateHeight * baseWeight + hillsHeight * hillsWeight + mountainsHeight * mountainsWeight;

    // Climate materials only show where the ground isn't hills/mountains
    float desert = weights[BIOME_DESERT] / totalWeight * baseWeight;
    float tundra = weights[BIOME_TUNDRA] / totalWeight * baseWeight;
    float lake = weights[BIOME_LAKE] / totalWeight * baseWeight;

    // Ore remaining at this vertex: depleted cells fade their deposit back toward the ground underneath
    float oreRemaining = 1.0;
    if (getOreDepositAt(worldX, worldZ, seed).oreType != ORE_NONE) {
        int cellX = int(round(worldX));
        int cellZ = int(round(worldZ));
        for (uint i = 0; i < depletionCount; i++) {
            if (int(depletionEntries[i].x) == cellX && int(depletionEntries[i].y) == cellZ) {
                oreRemaining = depletionEntries[i].z;
                break;
            }
        }
    }

    TerrainSample result;
    result.height = finalHeight;
    result.material = vec4(desert - tundra, lake, oreRemaining, mountainsWeight);
    return result;
}


#endif