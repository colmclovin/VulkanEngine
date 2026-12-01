#version 450
#extension GL_GOOGLE_include_directive : require
#include "Include/fogfx.glsl"        // applyFogColored, noise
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

// Must match TerrainRenderer's FogPush
layout(push_constant) uniform Push {
    vec2 origin;
    float invSize;
    float time;
    float floorY;
    vec4 camPos;       // xyz = camera eye, w = world seed
    vec4 ripples[4];   // xy = world XZ of something in the water, z = strength (0 = none)
} pc;

layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in float fragDepth;
layout(location = 2) in vec4 fragPosLightSpace;
layout(location = 3) in float fragLake;

layout(location = 0) out vec4 outColor;

// ---- Look tuning ----
const vec3  SHALLOW_COLOR = vec3(0.10, 0.42, 0.42);
const vec3  DEEP_COLOR    = vec3(0.02, 0.10, 0.18);
const float LAKE_WATER_MIN = 0.2;          // lake weight needed for water. MUST match GpuNoiseMatch::LAKE_WATER_MIN
const float DEEP_AT = 3.0;                 // depth where the water reaches its deep color / full opacity
const float FOAM_DEPTH = 0.45;             // shoreline foam band
const float SHORE_FADE_DEPTH = 0.2;        // the water fades in over this depth: where the surface and the ground
                                           // nearly coincide they'd fight over the depth buffer and flicker
const float RIPPLE_RADIUS = 12.0;          // how far a wading unit's rings spread
const float RIPPLE_WAVELENGTH = 1.6;
const float RIPPLE_SPEED = 3.0;

// 3x3 PCF, same as terrain, so shadows don't crawl along their edges
float CalculateShadow(vec4 posLightSpace) {
    vec3 proj = posLightSpace.xyz / posLightSpace.w;
    proj.xy = proj.xy * 0.5 + 0.5;
    if (proj.z > 1.0 || any(lessThan(proj.xy, vec2(0.0))) || any(greaterThan(proj.xy, vec2(1.0)))) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    float lit = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            lit += proj.z - 0.003 > texture(shadowMap, proj.xy + vec2(x, y) * texel).r ? 0.0 : 1.0;
    return lit / 9.0;
}

// Slope (d height / dx, d height / dz) of a sum of small directional waves
vec2 waveSlope(vec2 p, float t) {
    const vec4 waves[5] = vec4[5](   // xy = direction * spatial frequency, z = amplitude, w = speed
        vec4(0.55, 0.30, 0.040, 1.6),
        vec4(-0.35, 0.62, 0.030, 1.9),
        vec4(0.90, -0.80, 0.015, 2.7),
        vec4(-1.30, -0.45, 0.010, 3.3),
        vec4(1.70, 1.25, 0.006, 4.1));
    vec2 slope = vec2(0.0);
    for (int i = 0; i < 5; i++) {
        float phase = dot(p, waves[i].xy) + t * waves[i].w;
        slope += waves[i].xy * waves[i].z * cos(phase);
    }
    return slope;
}

// Rings spreading out from units/the player standing in the water
vec2 rippleSlope(vec2 p, float t, out float crest) {
    vec2 slope = vec2(0.0);
    crest = 0.0;
    for (int i = 0; i < 4; i++) {
        float strength = pc.ripples[i].z;
        if (strength <= 0.0) continue;
        vec2 d = p - pc.ripples[i].xy;
        float r = length(d);
        if (r > RIPPLE_RADIUS || r < 0.001) continue;
        float k = 6.2831 / RIPPLE_WAVELENGTH;
        float falloff = (1.0 - r / RIPPLE_RADIUS);
        falloff *= falloff;
        float phase = r * k - t * RIPPLE_SPEED * k;
        slope += (d / r) * cos(phase) * k * 0.05 * strength * falloff;
        crest = max(crest, smoothstep(0.85, 1.0, sin(phase)) * strength * falloff);
    }
    return slope;
}

void main() {
    if (fragDepth <= 0.0 || fragLake < LAKE_WATER_MIN) discard;   // dry land, or a low spot outside a lake
    vec3 p = fragWorldPos;
    float t = pc.time;

    float crest;
    vec2 slope = waveSlope(p.xz, t) + rippleSlope(p.xz, t, crest);
    vec3 N = normalize(vec3(-slope.x, 1.0, -slope.y));
    vec3 V = normalize(pc.camPos.xyz - p);
    vec3 L = normalize(lighting.sunDirection.xyz);
    vec3 H = normalize(L + V);

    float sunLight = CalculateShadow(fragPosLightSpace) * cloudShadow(p, L, t);
    float sunUp = smoothstep(-0.05, 0.2, L.y);
    float ambient = clamp(lighting.sunColor.a * 2.5, 0.08, 0.6);

    // Body color: lighter and clearer where shallow
    float deep = smoothstep(0.0, DEEP_AT, fragDepth);
    vec3 body = mix(SHALLOW_COLOR, DEEP_COLOR, deep) * (ambient + lighting.sunColor.rgb * max(dot(N, L), 0.0) * 0.35 * sunLight);

    // Sky reflection, stronger at grazing angles (Fresnel)
    vec3 R = reflect(-V, N);
    vec3 sky = mix(vec3(0.62, 0.70, 0.80), vec3(0.30, 0.48, 0.78), clamp(R.y, 0.0, 1.0)) * (ambient + lighting.sunColor.rgb * 0.6 * sunUp);
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    vec3 col = mix(body, sky, fresnel);

    // Sun glint
    col += lighting.sunColor.rgb * pow(max(dot(N, H), 0.0), 220.0) * 2.5 * sunLight * sunUp;

    // Foam: along the shore (broken up by moving noise) and on ripple crests
    float foamNoise = simplexNoise2D(p.xz * 0.6 + vec2(t * 0.3, -t * 0.2)) * 0.5 + 0.5;
    float foam = (1.0 - smoothstep(0.0, FOAM_DEPTH, fragDepth)) * smoothstep(0.3, 0.7, foamNoise);
    foam = max(foam, crest * 0.6);
    col = mix(col, vec3(0.9, 0.95, 1.0) * (ambient + lighting.sunColor.rgb * 0.7 * sunLight), foam);

    float alpha = mix(0.45, 0.92, deep);
    alpha = max(alpha, foam);
    alpha *= smoothstep(0.0, SHORE_FADE_DEPTH, fragDepth);   // soft edge where the water meets the shore
    alpha *= smoothstep(LAKE_WATER_MIN, LAKE_WATER_MIN + 0.1, fragLake);   // and where the lake biome fades out

    float f = texture(fogMap, (p.xz - pc.origin) * pc.invSize).r;
    vec3 cloudShade = vec3(0.50, 0.58, 0.76) * clamp(lighting.sunColor.a * 3.0, 0.15, 0.6) * 1.6;
    col = applyFogColored(col, f, cloudShade);
    outColor = vec4(col, alpha);
}
