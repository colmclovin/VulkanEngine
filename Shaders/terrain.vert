#version 450

layout(set = 0, binding = 0) uniform LightingData {
    mat4 viewProj;
    vec4 sunDirection;
    vec4 sunColor;
    mat4 lightSpaceMatrix;
    int numPointLights;
    // padding + point lights array follow, matching your existing LightingUBO layout exactly
} lighting;

layout(set = 0, binding = 2) uniform sampler2D fogMap;
// Must match TerrainRenderer's FogPush (and terrain.frag)
layout(push_constant) uniform Fog {
    vec2 origin;
    float invSize;
    float time;
    float floorY;   // unexplored ground is pulled down to here, under the fog-of-war clouds
    vec4 camPos;    // xyz = camera eye, w = world seed
    vec4 ripples[4];   // used by water.frag only
} fog;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord;   // terrain: (mountain weight, forest amount) — see chunk_generate_pass2
layout(location = 3) in vec3 inColor;      // terrain: (desert - tundra, lake, ore remaining)

layout(location = 0) out vec3 fragNormal;
layout(location = 1) out vec3 fragMaterialA;
layout(location = 2) out vec4 fragPosLightSpace;
layout(location = 3) out vec3 fragWorldPos;
layout(location = 4) out vec2 fragMaterialB;

void main() {
    vec4 worldPos = vec4(inPosition, 1.0);   // already absolute world position — no model matrix needed

    // Unexplored ground sinks below the fog-of-war clouds so nothing (mountains, hills) pokes out of them.
    // The fog map is soft, so the ground slopes down into the cloud bank at the border.
    float f = textureLod(fogMap, (worldPos.xz - fog.origin) * fog.invSize, 0.0).r;
    float sink = 1.0 - smoothstep(0.05, 0.45, f);
    worldPos.y = mix(worldPos.y, min(worldPos.y, fog.floorY), sink);

    gl_Position = lighting.viewProj * worldPos;

    fragNormal = inNormal;
    fragMaterialA = inColor;
    fragMaterialB = inTexCoord;
    fragPosLightSpace = lighting.lightSpaceMatrix * worldPos;
    fragWorldPos = worldPos.xyz;
}
