#version 450
#extension GL_GOOGLE_include_directive : require
#include "Include/fogfx.glsl"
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
layout(set = 0, binding = 3) uniform FogParams { vec4 fog; } fogUbo;   // xy = origin, z = invSize, w = time
layout(set = 2, binding = 0) uniform sampler2D treeTexture;

layout(location = 0) in vec3 fragNormal;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) in vec4 fragPosLightSpace;
layout(location = 3) in vec3 fragWorldPos;

layout(location = 0) out vec4 outColor;

// ---- Look tuning ----
const float ALPHA_CUTOFF = 0.5;             // leaf cards: below this alpha the pixel is cut out. MUST match shadow_tree_instanced.frag
const float LEAF_TRANSLUCENCY = 0.35;       // sunlight glowing through a leaf lit from behind
const vec3  SKY_AMBIENT    = vec3(0.55, 0.65, 0.85);
const vec3  GROUND_AMBIENT = vec3(0.30, 0.28, 0.22);

// 3x3 PCF, same as terrain
float CalculateShadow(vec4 posLS) {
    vec3 proj = posLS.xyz / posLS.w;
    proj.xy = proj.xy * 0.5 + 0.5;
    if (proj.z > 1.0 || any(lessThan(proj.xy, vec2(0.0))) || any(greaterThan(proj.xy, vec2(1.0)))) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    float lit = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            lit += proj.z - 0.004 > texture(shadowMap, proj.xy + vec2(x, y) * texel).r ? 0.0 : 1.0;
    return lit / 9.0;
}

void main() {
    vec4 texColor = texture(treeTexture, fragTexCoord);
    if (texColor.a < ALPHA_CUTOFF) discard;

    float f = texture(fogMap, (fragWorldPos.xz - fogUbo.fog.xy) * fogUbo.fog.z).r;
    if (f < 0.2) discard;   // unexplored: hidden under the fog-of-war clouds

    // Leaves are single cards drawn from both sides: face the normal toward the viewer's side
    vec3 normal = normalize(fragNormal);
    if (!gl_FrontFacing) normal = -normal;

    vec3 L = normalize(lighting.sunDirection.xyz);
    float sun = CalculateShadow(fragPosLightSpace) * cloudShadow(fragWorldPos, L, fogUbo.fog.w);
    float front = max(dot(normal, L), 0.0);
    float back = max(dot(-normal, L), 0.0) * LEAF_TRANSLUCENCY;
    float diffuse = (front + back) * sun;

    vec3 ambient = mix(GROUND_AMBIENT, SKY_AMBIENT, normal.y * 0.5 + 0.5) * lighting.sunColor.a * 2.5;
    vec3 litColor = texColor.rgb * (ambient + lighting.sunColor.rgb * diffuse * 0.85);

    litColor = applyFog(litColor, fragWorldPos, f, fogUbo.fog.w);
    outColor = vec4(litColor, 1.0);
}
