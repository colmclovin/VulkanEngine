#version 450
// Water is drawn by re-drawing the terrain chunks with this shader: each terrain vertex is moved up to the
// water surface and remembers how deep the ground below it is. Where the ground is above the water, the
// terrain (already drawn) hides it via the depth test; water.frag also discards those parts.

layout(set = 0, binding = 0) uniform LightingData {
    mat4 viewProj;
    vec4 sunDirection;
    vec4 sunColor;
    mat4 lightSpaceMatrix;
    int numPointLights;
} lighting;

layout(set = 0, binding = 2) uniform sampler2D fogMap;

// Must match TerrainRenderer's FogPush
layout(push_constant) uniform Push {
    vec2 origin;
    float invSize;
    float time;
    float floorY;
    vec4 camPos;       // xyz = camera eye, w = world seed
    vec4 ripples[4];   // xy = world XZ of something in the water, z = strength (0 = none)
} pc;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inColor;

layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out float fragDepth;   // water depth (surface - ground); <= 0 means dry land
layout(location = 2) out vec4 fragPosLightSpace;
layout(location = 3) out float fragLake;    // lake biome weight (terrain vertex color.y)

const float WATER_LEVEL = -1.0;   // MUST match terrain.glsl / GpuNoiseMatch::WATER_LEVEL

// Long, gentle swells that move the surface itself (the small ripples are only in the normals, in water.frag)
float swellHeight(vec2 p, float t) {
    return 0.06 * sin(dot(p, vec2(0.21, 0.13)) + t * 1.1)
         + 0.04 * sin(dot(p, vec2(-0.17, 0.25)) + t * 1.4);
}

void main() {
    vec3 p = vec3(inPosition.x, WATER_LEVEL, inPosition.z);
    fragDepth = WATER_LEVEL - inPosition.y;
    fragLake = inColor.y;   // only lake biomes hold water; other low ground stays dry
    p.y += swellHeight(p.xz, pc.time) * clamp(fragDepth, 0.0, 1.0);   // calm at the shore

    // Same as terrain.vert: unexplored areas sink below the fog-of-war clouds
    float f = textureLod(fogMap, (p.xz - pc.origin) * pc.invSize, 0.0).r;
    float sink = 1.0 - smoothstep(0.05, 0.45, f);
    p.y = mix(p.y, min(p.y, pc.floorY), sink);

    fragWorldPos = p;
    fragPosLightSpace = lighting.lightSpaceMatrix * vec4(p, 1.0);
    gl_Position = lighting.viewProj * vec4(p, 1.0);
}
