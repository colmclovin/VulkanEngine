// Shaders/Include/cloudshadow.glsl
// Shadows from a high, drifting cloud layer. The clouds themselves aren't drawn.
// The shadow pattern is projected straight down rather than along the sun: with the fast day/night cycle,
// following the sun made the shadows race across the ground at dawn and dusk.
#ifndef CLOUDSHADOW_GLSL
#define CLOUDSHADOW_GLSL

#include "noise.glsl"

const float CLOUD_SHADOW_SCALE = 0.0025;     // clouds are roughly 1 / this = 400 units across
const vec2  CLOUD_WIND = vec2(1.0, 0.4);     // drift, world units per second
const float CLOUD_COVERAGE = 0.45;           // 0 = clear sky, 1 = overcast
const float CLOUD_SHADOW_DARKNESS = 0.6;     // how much sunlight a thick cloud blocks

// Fraction of direct sunlight reaching worldPos (1 = clear sky). sunDir is unused but kept so callers
// don't change if the projection comes back with a slower day cycle.
float cloudShadow(vec3 worldPos, vec3 sunDir, float time) {
    vec2 p = worldPos.xz + CLOUD_WIND * time;
    float n = fbm(p * CLOUD_SHADOW_SCALE, 4, 1.0, 2.0, 0.5) * 0.5 + 0.5;
    float cloud = smoothstep(1.0 - CLOUD_COVERAGE, 1.0 - CLOUD_COVERAGE + 0.25, n);
    return 1.0 - cloud * CLOUD_SHADOW_DARKNESS;
}

#endif
