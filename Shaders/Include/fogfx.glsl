#ifndef FOGFX_GLSL
#define FOGFX_GLSL

#include "noise.glsl"

// Ground-level fog-of-war tint for lit surfaces. The pillowy clouds themselves are drawn by fog_layer.frag;
// this covers anything that rises above that cloud slab (hills, mountain slopes) and dims explored ground.
const vec3 FOG_LIGHT  = vec3(0.92, 0.94, 0.98);
const vec3 FOG_SHADOW = vec3(0.62, 0.68, 0.80);

// fogColor: what fully unexplored surfaces turn into
vec3 applyFogColored(vec3 lit, float f, vec3 fogColor) {
    float unexplored = 1.0 - smoothstep(0.0, 0.5, f);
    float explored   = 1.0 - smoothstep(0.5, 1.0, f);

    vec3 gray = vec3(dot(lit, vec3(0.299, 0.587, 0.114)));
    // Explored but not currently seen: slightly desaturated and dimmed
    const float EXPLORED_DESATURATION = 0.3;   // 0 = full color, 1 = grayscale
    const float EXPLORED_DIMMING = 0.1;
    vec3 col = mix(lit, mix(lit, gray, EXPLORED_DESATURATION), explored) * mix(1.0, 1.0 - EXPLORED_DIMMING, explored);
    return mix(col, fogColor, smoothstep(0.3, 0.7, unexplored));
}

vec3 applyFog(vec3 lit, vec3 worldPos, float f, float time) {
    return applyFogColored(lit, f, mix(FOG_SHADOW, FOG_LIGHT, 0.5));
}

#endif
