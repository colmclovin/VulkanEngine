#version 450

// Must match FogLayerRenderer::Record's push struct
layout(push_constant) uniform PC {
    mat4 viewProj;
    vec4 camPos;     // xyz = camera eye, w = cloud base height
    vec4 sunDir;     // xyz = direction toward the sun, w = cloud thickness
    vec4 sunColor;   // rgb = sun color, a = ambient intensity
} pc;

layout(set = 0, binding = 1) uniform FogParams { vec4 fog; } fogUbo;   // xy = origin, z = invSize, w = time

layout(location = 0) out vec3 worldPos;

void main() {
    // One quad over the whole fog window at the top of the cloud slab; the fragment shader marches down from it
    vec2 c = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    float worldSize = 1.0 / fogUbo.fog.z;
    vec2 xz = fogUbo.fog.xy + c * worldSize;
    worldPos = vec3(xz.x, pc.camPos.w + pc.sunDir.w, xz.y);
    gl_Position = pc.viewProj * vec4(worldPos, 1.0);
}
