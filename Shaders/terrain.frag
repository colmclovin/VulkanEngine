// terrain.frag
#version 450

#extension GL_GOOGLE_include_directive : require
#include "Include/fogfx.glsl"   // applyFog, and noise.glsl for fbm

layout(set = 0, binding = 0) uniform LightingData {
    mat4 viewProj;
    vec4 sunDirection;
    vec4 sunColor;          // rgb = sun color, a = ambient intensity
    mat4 lightSpaceMatrix;
    int numPointLights;
} lighting;

layout(set = 0, binding = 1) uniform sampler2D shadowMap;
layout(set = 0, binding = 2) uniform sampler2D fogMap;
// Must match TerrainRenderer's FogPush
layout(push_constant) uniform Fog {
    vec2 origin;
    float invSize;
    float time;
    float floorY;   // unexplored ground is pulled down to here, under the fog-of-war clouds
} fog;

layout(location = 0) in vec3 fragNormal;
layout(location = 1) in vec3 fragColor;
layout(location = 2) in vec4 fragPosLightSpace;
layout(location = 3) in vec3 fragWorldPos;

layout(location = 0) out vec4 outColor;

// ---- Look tuning ----
const float NORMAL_EXAGGERATION = 2.5;              // lighting-only: steepens gentle slopes so they read
const vec3  SKY_AMBIENT    = vec3(0.55, 0.65, 0.85); // fill light from above
const vec3  GROUND_AMBIENT = vec3(0.35, 0.30, 0.25); // bounce light on faces turned away from the sky
const vec3  ROCK_COLOR = vec3(0.42, 0.40, 0.38);
const vec3  SNOW_COLOR = vec3(0.92, 0.94, 0.98);
const float SNOW_LINE = 55.0;                        // world height where snow starts on mountains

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

void main() {
    vec3 normal = normalize(fragNormal);
    vec3 shapeNormal = normalize(vec3(normal.x * NORMAL_EXAGGERATION, normal.y, normal.z * NORMAL_EXAGGERATION));
    vec3 lightDir = normalize(lighting.sunDirection.xyz);
    float slope = 1.0 - normal.y;   // 0 = flat, 1 = vertical

    // ---- Surface color: biome color with large and small blotches, rock on steep faces, snow up high ----
    vec2 p = fragWorldPos.xz;
    float blotch = fbm(p * 0.02, 3, 1.0, 2.0, 0.5);   // ~50 unit patches
    float grain  = simplexNoise2D(p * 0.35);          // ~3 unit speckle
    vec3 albedo = fragColor * (1.0 + blotch * 0.12 + grain * 0.04);
    albedo = mix(albedo, albedo * vec3(1.05, 1.0, 0.85), clamp(blotch, 0.0, 1.0) * 0.5);   // drier patches

    float rock = smoothstep(0.25, 0.5, slope + grain * 0.05);
    albedo = mix(albedo, ROCK_COLOR * (1.0 + grain * 0.08), rock);

    float snowHeight = SNOW_LINE + blotch * 8.0;
    float snow = smoothstep(snowHeight, snowHeight + 6.0, fragWorldPos.y) * (1.0 - smoothstep(0.35, 0.55, slope));
    albedo = mix(albedo, SNOW_COLOR, snow);

    // ---- Lighting ----
    float shadow = CalculateShadow(fragPosLightSpace, 0.003);
    float diffuse = max(dot(shapeNormal, lightDir), 0.0) * shadow;

    // Hemisphere ambient keeps shape visible in shade and at noon. Its strength follows the day/night ambient.
    float ambientStrength = lighting.sunColor.a * 2.5;
    vec3 ambient = mix(GROUND_AMBIENT, SKY_AMBIENT, shapeNormal.y * 0.5 + 0.5) * ambientStrength;
    ambient *= 1.0 - slope * 0.35;   // steep faces see less sky

    vec3 litColor = albedo * (ambient + lighting.sunColor.rgb * diffuse * 0.9);

    float f = texture(fogMap, (fragWorldPos.xz - fog.origin) * fog.invSize).r;
    // Ground sinking into the fog (the walls at the explored edge) takes the colour of the clouds' shaded
    // sides, so it reads as the inside of the cloud bank rather than a bright band
    vec3 cloudShade = vec3(0.50, 0.58, 0.76) * clamp(lighting.sunColor.a * 3.0, 0.15, 0.6) * 1.6;
    litColor = applyFogColored(litColor, f, cloudShade);
    outColor = vec4(litColor, 1.0);
}
