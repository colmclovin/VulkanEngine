// terrain.frag — blends PBR texture sets (TerrainMaterials) by biome, slope, height, forest and ore
#version 450

#extension GL_GOOGLE_include_directive : require
#include "Include/fogfx.glsl"   // applyFogColored, and noise.glsl for fbm/simplex
#include "Include/ore.glsl"     // getOreDepositAt
#include "Include/cloudshadow.glsl"

layout(set = 0, binding = 0) uniform LightingData {
    mat4 viewProj;
    vec4 sunDirection;
    vec4 sunColor;          // rgb = sun color, a = ambient intensity
    mat4 lightSpaceMatrix;
    int numPointLights;
} lighting;

layout(set = 0, binding = 1) uniform sampler2D shadowMap;
layout(set = 0, binding = 2) uniform sampler2D fogMap;
layout(set = 0, binding = 3) uniform sampler2DArray matAlbedo;    // sRGB color
layout(set = 0, binding = 4) uniform sampler2DArray matNormal;    // OpenGL-style normal map
layout(set = 0, binding = 5) uniform sampler2DArray matSurface;   // R = roughness, G = AO, B = metalness

// Must match TerrainRenderer's FogPush (and terrain.vert)
layout(push_constant) uniform Fog {
    vec2 origin;
    float invSize;
    float time;
    float floorY;
    vec4 camPos;    // xyz = camera eye, w = world seed
    vec4 ripples[4];   // used by water.frag only
} fog;

layout(location = 0) in vec3 fragNormal;
layout(location = 1) in vec3 fragMaterialA;   // (desert - tundra, lake, ore remaining)
layout(location = 2) in vec4 fragPosLightSpace;
layout(location = 3) in vec3 fragWorldPos;
layout(location = 4) in vec2 fragMaterialB;   // (mountain weight, forest amount)

layout(location = 0) out vec4 outColor;

// Texture array layers — MUST match TerrainMaterials::Layer
const int MAT_GRASS = 0, MAT_FOREST = 1, MAT_SHORE = 2, MAT_SAND = 3, MAT_GRAVEL = 4, MAT_ROCK = 5, MAT_SNOW = 6;
const int MAT_IRON = 7, MAT_COAL = 8, MAT_COPPER = 9;
const int MAT_COUNT = 10;

// ---- Look tuning ----
const float TEXTURE_WORLD_SIZE = 6.0;          // world units covered by one repeat of a ground texture
// Anti-tiling: each ground material is also sampled at a second, larger, rotated scale, and slow noise picks
// between the two, so the same tile never lines up in a visible grid
const float ANTI_TILE_SCALE = 2.7;             // second sample covers this many times more ground
const float ANTI_TILE_ANGLE = 0.65;            // ...and is rotated this much (radians)
const float ANTI_TILE_PATCH = 0.02;            // patches where one or the other shows are ~1 / this = 50 units
const float MACRO_VARIATION = 0.18;            // large-scale brightness variation across every material
const float ROCK_WORLD_SIZE = 12.0;            // rock is projected from three sides, at a larger scale
const float NORMAL_MAP_STRENGTH = 1.0;
const float NORMAL_EXAGGERATION = 2.5;         // lighting-only: steepens gentle slopes so they read
const vec3  SKY_AMBIENT    = vec3(0.55, 0.65, 0.85);
const vec3  GROUND_AMBIENT = vec3(0.35, 0.30, 0.25);
const float SNOW_LINE = 55.0;                  // world height where snow starts on mountains
const float FOREST_FLOOR_AMOUNT = 0.9;         // how fully forest floor replaces grass inside forests
const float MAX_METALNESS = 0.4;               // ore is metal-in-rock, not polished metal (no reflections to show it)
const float MIN_ROUGHNESS = 0.5;               // keeps normal-mapped highlights from sparkling

// 3x3 PCF: averages nine depth comparisons so shadow edges are soft instead of stair-stepped
float CalculateShadow(vec4 posLightSpace, float bias) {
    vec3 proj = posLightSpace.xyz / posLightSpace.w;
    proj.xy = proj.xy * 0.5 + 0.5;
    if (proj.z > 1.0 || any(lessThan(proj.xy, vec2(0.0))) || any(greaterThan(proj.xy, vec2(1.0)))) return 1.0;

    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    float lit = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            lit += proj.z - bias > texture(shadowMap, proj.xy + vec2(x, y) * texel).r ? 0.0 : 1.0;
    return lit / 9.0;
}

vec2 decodeNormal(vec4 t) { return (t.xy * 2.0 - 1.0) * NORMAL_MAP_STRENGTH; }

// One material sampled straight down (UVs = world XZ). Normal map detail is added onto N ("UDN" blend).
// Texture rows run toward +Z, so the map's "up" (green) points along -Z. Two samples (see ANTI_TILE_*) are
// blended to hide repetition.
void sampleTopDown(int layer, vec3 p, vec3 N, out vec3 albedo, out vec3 normal, out vec3 surface) {
    // Sample A: plain world-aligned
    vec3 uvA = vec3(p.xz / TEXTURE_WORLD_SIZE, float(layer));
    // Sample B: bigger and rotated, with a per-material offset so materials don't share the same pattern
    float c = cos(ANTI_TILE_ANGLE), s = sin(ANTI_TILE_ANGLE);
    mat2 rot = mat2(c, s, -s, c);
    vec2 xzB = rot * p.xz / (TEXTURE_WORLD_SIZE * ANTI_TILE_SCALE) + vec2(float(layer) * 0.37, float(layer) * 0.71);
    vec3 uvB = vec3(xzB, float(layer));

    // Mostly one or the other, with soft transitions between patches
    float pick = smoothstep(0.3, 0.7, simplexNoise2D(p.xz * ANTI_TILE_PATCH + float(layer) * 7.3) * 0.5 + 0.5);

    albedo = mix(texture(matAlbedo, uvA).rgb, texture(matAlbedo, uvB).rgb, pick);
    surface = mix(texture(matSurface, uvA).rgb, texture(matSurface, uvB).rgb, pick);

    // Normal map offsets in world XZ. B's map is rotated, so rotate its offset back (transpose = inverse).
    vec2 tnA = decodeNormal(texture(matNormal, uvA));
    vec2 tnB = decodeNormal(texture(matNormal, uvB));
    vec2 offset = mix(vec2(tnA.x, -tnA.y), transpose(rot) * vec2(tnB.x, -tnB.y), pick);
    normal = normalize(vec3(N.x + offset.x, N.y, N.z + offset.y));
}

// One material projected from all three axes and blended by how much the surface faces each one,
// so steep cliffs don't show the stretched streaks a straight-down projection gives them
void sampleTriplanar(int layer, vec3 p, vec3 N, out vec3 albedo, out vec3 normal, out vec3 surface) {
    vec3 w = pow(abs(N), vec3(4.0));
    w /= (w.x + w.y + w.z);
    vec3 q = p / ROCK_WORLD_SIZE;
    vec3 uvX = vec3(q.z, -q.y, float(layer));   // seen from +-X: u = Z, up = Y
    vec3 uvY = vec3(q.x, q.z, float(layer));    // seen from above
    vec3 uvZ = vec3(q.x, -q.y, float(layer));   // seen from +-Z: u = X, up = Y

    albedo = texture(matAlbedo, uvX).rgb * w.x + texture(matAlbedo, uvY).rgb * w.y + texture(matAlbedo, uvZ).rgb * w.z;
    surface = texture(matSurface, uvX).rgb * w.x + texture(matSurface, uvY).rgb * w.y + texture(matSurface, uvZ).rgb * w.z;
    vec2 nX = decodeNormal(texture(matNormal, uvX));
    vec2 nY = decodeNormal(texture(matNormal, uvY));
    vec2 nZ = decodeNormal(texture(matNormal, uvZ));
    normal = normalize(N + vec3(0.0, nX.y, nX.x) * w.x + vec3(nY.x, 0.0, -nY.y) * w.y + vec3(nZ.x, nZ.y, 0.0) * w.z);
}

void main() {
    vec3 geoNormal = normalize(fragNormal);
    vec3 N = normalize(vec3(geoNormal.x * NORMAL_EXAGGERATION, geoNormal.y, geoNormal.z * NORMAL_EXAGGERATION));
    float slope = 1.0 - geoNormal.y;   // 0 = flat, 1 = vertical
    vec3 p = fragWorldPos;

    float blotch = fbm(p.xz * 0.02, 3, 1.0, 2.0, 0.5);   // ~50 unit patches, used to vary everything a little
    float grain = simplexNoise2D(p.xz * 0.35);

    // ---- Material weights ----
    float desert = max(fragMaterialA.x, 0.0);
    float tundra = max(-fragMaterialA.x, 0.0);
    float lake = fragMaterialA.y;
    float oreRemaining = fragMaterialA.z;
    float mountain = fragMaterialB.x;
    float forest = fragMaterialB.y;

    float w[MAT_COUNT];
    for (int i = 0; i < MAT_COUNT; i++) w[i] = 0.0;

    float green = max(1.0 - desert - tundra - lake - mountain, 0.0);   // plains and hills
    w[MAT_FOREST] = green * forest * FOREST_FLOOR_AMOUNT;
    w[MAT_GRASS] = green - w[MAT_FOREST];
    w[MAT_SAND] = desert;
    w[MAT_SNOW] = tundra;
    w[MAT_SHORE] = lake;
    // Mountains: gravel on the gentler parts, rock where it steepens
    float mountainRock = smoothstep(0.12, 0.35, slope + blotch * 0.08);
    w[MAT_GRAVEL] = mountain * (1.0 - mountainRock);
    w[MAT_ROCK] = mountain * mountainRock;

    // Any biome: steep faces turn to rock...
    float cliff = smoothstep(0.30, 0.55, slope + grain * 0.05);
    // ...and high ground that isn't too steep is snowed over
    float snowHeight = SNOW_LINE + blotch * 8.0;
    float snowCap = smoothstep(snowHeight, snowHeight + 6.0, p.y) * (1.0 - smoothstep(0.35, 0.55, slope));
    for (int i = 0; i < MAT_COUNT; i++) w[i] *= (1.0 - cliff) * (1.0 - snowCap);
    w[MAT_ROCK] += cliff * (1.0 - snowCap);
    w[MAT_SNOW] += snowCap;

    // Ore deposits paint over the ground (fading as they're mined); the edge is warped so they aren't perfect circles
    vec2 warp = vec2(simplexNoise2D(p.xz * 0.08), simplexNoise2D(p.xz * 0.08 + 31.7)) * 5.0;
    OreInfo ore = getOreDepositAt(p.x + warp.x, p.z + warp.y, fog.camPos.w);
    if (ore.oreType != ORE_NONE) {
        int oreLayer = ore.oreType == ORE_COPPER ? MAT_COPPER
                     : ore.oreType == ORE_IRON   ? MAT_IRON
                     : ore.oreType == ORE_COAL   ? MAT_COAL
                     : MAT_ROCK;   // uranium has no texture yet
        float oreW = clamp(oreRemaining, 0.0, 1.0);
        for (int i = 0; i < MAT_COUNT; i++) w[i] *= 1.0 - oreW;
        w[oreLayer] += oreW;
    }

    // ---- Sample and blend the materials that are actually present ----
    float total = 0.0;
    for (int i = 0; i < MAT_COUNT; i++) total += w[i];
    vec3 albedo = vec3(0.0), normal = vec3(0.0), surface = vec3(0.0);
    for (int i = 0; i < MAT_COUNT; i++) {
        float wi = w[i] / total;
        if (wi < 0.02) continue;
        vec3 a, n, s;
        if (i == MAT_ROCK) sampleTriplanar(i, p, N, a, n, s);
        else sampleTopDown(i, p, N, a, n, s);
        // The copper texture is polished metal with blue-green patina; push it toward raw, orange copper ore
        if (i == MAT_COPPER) a = mix(a, dot(a, vec3(0.299, 0.587, 0.114)) * vec3(1.5, 0.85, 0.55), 0.6);
        albedo += a * wi;
        normal += n * wi;
        surface += s * wi;
    }
    normal = normalize(normal);
    // Large-scale variation: brighter/darker and slightly warmer/cooler patches across every material
    float macro = fbm(p.xz * 0.006 + 17.0, 3, 1.0, 2.0, 0.5);
    albedo *= 1.0 + (blotch * 0.6 + macro * 0.4) * MACRO_VARIATION;
    albedo *= mix(vec3(0.96, 1.0, 1.05), vec3(1.05, 1.0, 0.92), smoothstep(-0.5, 0.5, macro));

    // ---- Lighting: Lambert diffuse + hemisphere ambient + a simple roughness-driven specular ----
    float roughness = clamp(surface.r, MIN_ROUGHNESS, 1.0);
    float ao = surface.g;
    float metal = surface.b * MAX_METALNESS;

    vec3 L = normalize(lighting.sunDirection.xyz);
    vec3 V = normalize(fog.camPos.xyz - p);
    vec3 H = normalize(L + V);
    float NdotL = max(dot(normal, L), 0.0);
    float shadow = CalculateShadow(fragPosLightSpace, 0.003) * cloudShadow(p, L, fog.time);

    vec3 diffuseColor = albedo * (1.0 - metal * 0.7);   // capped so metals don't go black without reflections
    vec3 specColor = mix(vec3(0.04), albedo, metal);
    float gloss = exp2(11.0 * (1.0 - roughness) + 1.0);
    float spec = pow(max(dot(normal, H), 0.0), gloss) * (gloss + 8.0) / 25.0;

    float ambientStrength = lighting.sunColor.a * 2.5;
    vec3 ambient = mix(GROUND_AMBIENT, SKY_AMBIENT, normal.y * 0.5 + 0.5) * ambientStrength * ao;
    ambient *= 1.0 - slope * 0.35;

    vec3 litColor = diffuseColor * (ambient + lighting.sunColor.rgb * NdotL * shadow * 0.9)
                  + specColor * spec * lighting.sunColor.rgb * NdotL * shadow
                  + specColor * ambient * metal * 0.6;

    float f = texture(fogMap, (p.xz - fog.origin) * fog.invSize).r;
    vec3 cloudShade = vec3(0.50, 0.58, 0.76) * clamp(lighting.sunColor.a * 3.0, 0.15, 0.6) * 1.6;
    litColor = applyFogColored(litColor, f, cloudShade);
    outColor = vec4(litColor, 1.0);
}
