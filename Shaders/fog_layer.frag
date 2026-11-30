#version 450
// Fog-of-war clouds: a sea of rounded, pillowy cloud puffs over unexplored ground.
// The cloud's top surface is a heightfield of overlapping domes (two sizes), raised where the fog map says
// "unexplored" and sinking away at the explored edge so the border is made of individual puffs.
// Each pixel marches its view ray down through the cloud slab to find that surface, then shades it.

layout(set = 0, binding = 0) uniform sampler2D fogMap;
layout(set = 0, binding = 1) uniform FogParams { vec4 fog; } fogUbo;   // xy = origin, z = invSize, w = time

layout(push_constant) uniform PC {
    mat4 viewProj;
    vec4 camPos;     // xyz = camera eye, w = cloud base height
    vec4 sunDir;     // xyz = direction toward the sun, w = cloud thickness
    vec4 sunColor;   // rgb = sun color, a = ambient intensity
} pc;

layout(location = 0) in vec3 worldPos;
layout(location = 0) out vec4 outColor;

// ---- Look tuning ----
const float PUFF_LARGE = 24.0;   // world size of a big puff's cell
const float PUFF_SMALL = 9.0;    // small puffs that bubble on top of the big ones
const float PUFF_BLEND = 0.25;   // how softly neighbouring puffs merge (0 = hard creases)
const float DRIFT_SPEED = 0.6;   // world units per second
const int   MARCH_STEPS = 24;
const vec3  CLOUD_LIT    = vec3(1.0, 0.99, 0.96);
const vec3  CLOUD_SHADOW = vec3(0.50, 0.58, 0.76);

vec2 hash22(vec2 p) {
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

float smoothMax(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(a, b, h) + k * h * (1.0 - h);
}

// Field of round domes: 1 at a puff's center, falling off like a sphere to 0 at its rim, merged softly.
// One puff per cell; radius < 0.95 cells so a puff never reaches past the 3x3 cells checked.
float puffs(vec2 p, float time) {
    vec2 cell = floor(p), f = fract(p);
    float best = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            vec2 o = vec2(x, y);
            vec2 h = hash22(cell + o);
            vec2 center = o + 0.2 + 0.6 * h + 0.12 * sin(time * 0.25 + h * 6.2831);   // slow wobble
            float radius = 0.6 + 0.3 * h.x;
            float d = length(f - center) / radius;
            best = smoothMax(best, sqrt(max(0.0, 1.0 - d * d)), PUFF_BLEND);
        }
    }
    return best;
}

float unexploredAt(vec2 xz) {
    float f = texture(fogMap, (xz - fogUbo.fog.xy) * fogUbo.fog.z).r;
    return 1.0 - smoothstep(0.0, 0.5, f);
}

// Height of the cloud's top surface as a fraction of the slab thickness (0 = no cloud here)
float cloudTop(vec2 xz) {
    float u = unexploredAt(xz);
    if (u <= 0.001) return 0.0;
    float t = fogUbo.fog.w;
    vec2 drift = vec2(1.0, 0.4) * t * DRIFT_SPEED;
    float big = puffs((xz + drift) / PUFF_LARGE, t);
    float small = puffs((xz + drift * 1.3 + 37.0) / PUFF_SMALL, t * 1.7);
    float shape = big * 0.8 + small * 0.2;
    return clamp(shape * 0.65 + u * 0.55 - 0.25, 0.0, 1.0) * smoothstep(0.0, 0.3, u);
}

bool insideCloud(vec3 q, float base, float thick) {
    float h = cloudTop(q.xz);
    return h > 0.02 && q.y <= base + thick * h;
}

void main() {
    vec3 ro = pc.camPos.xyz;
    vec3 rd = normalize(worldPos - ro);
    float base = pc.camPos.w, thick = pc.sunDir.w;
    if (rd.y > -0.01) discard;

    float tEntry = max((base + thick - ro.y) / rd.y, 0.0);
    float tExit = (base - ro.y) / rd.y;
    vec2 a = (ro + rd * tEntry).xz, b = (ro + rd * tExit).xz;
    if (unexploredAt(a) < 0.001 && unexploredAt(b) < 0.001 && unexploredAt((a + b) * 0.5) < 0.001) discard;   // clear sky

    // March down through the slab, then bisect for a smooth surface
    float dt = (tExit - tEntry) / float(MARCH_STEPS);
    float lo = tEntry, hi = -1.0;
    for (int i = 1; i <= MARCH_STEPS; i++) {
        float tc = tEntry + dt * float(i);
        if (insideCloud(ro + rd * tc, base, thick)) { hi = tc; break; }
        lo = tc;
    }
    if (hi < 0.0) discard;
    for (int i = 0; i < 5; i++) {
        float mid = (lo + hi) * 0.5;
        if (insideCloud(ro + rd * mid, base, thick)) hi = mid; else lo = mid;
    }
    vec3 hit = ro + rd * hi;

    // Surface normal from the heightfield's slope
    const float e = 0.8;
    float hC = cloudTop(hit.xz);
    float dx = (cloudTop(hit.xz + vec2(e, 0.0)) - cloudTop(hit.xz - vec2(e, 0.0))) / (2.0 * e);
    float dz = (cloudTop(hit.xz + vec2(0.0, e)) - cloudTop(hit.xz - vec2(0.0, e))) / (2.0 * e);
    vec3 n = normalize(vec3(-dx * thick, 1.0, -dz * thick));

    // Soft wrapped sun light, darker in the crevices low between puffs, bright silver rim on the silhouettes
    vec3 L = normalize(pc.sunDir.xyz);
    float sunUp = smoothstep(-0.1, 0.25, L.y);
    float wrap = clamp(dot(n, L) * 0.6 + 0.4, 0.0, 1.0) * sunUp;
    float crevice = mix(0.7, 1.0, smoothstep(0.0, 0.85, (hit.y - base) / thick));
    float ambient = clamp(pc.sunColor.a * 3.0, 0.15, 0.6);

    vec3 col = mix(CLOUD_SHADOW * ambient * 1.6, CLOUD_LIT * pc.sunColor.rgb, wrap) * crevice;
    float rim = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
    col += rim * 0.25 * pc.sunColor.rgb * sunUp;

    float alpha = smoothstep(0.02, 0.12, hC);   // thin puff edges at the explored border fade out

    vec4 clip = pc.viewProj * vec4(hit, 1.0);
    gl_FragDepth = clamp(clip.z / clip.w, 0.0, 1.0);   // so terrain and units rising above the clouds occlude them
    outColor = vec4(col, alpha);
}
