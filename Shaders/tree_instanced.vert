// Shaders/tree_instanced.vert
#version 450
#extension GL_GOOGLE_include_directive : require
#include "Include/treeinstance.glsl"

layout(set = 0, binding = 0) uniform LightingData {
    mat4 viewProj;
    vec4 sunDirection;
    vec4 sunColor;
    mat4 lightSpaceMatrix;
    int numPointLights;
} lighting;

layout(std430, set = 1, binding = 0) readonly buffer InstanceBuffer {
    vec4 instances[];   // xyz = position, w = grid index (used for chopping)
};

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord;

layout(location = 0) out vec3 fragNormal;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) out vec4 fragPosLightSpace;
layout(location = 3) out vec3 fragWorldPos;

void main() {
    vec3 instancePos = instances[gl_InstanceIndex].xyz;
    vec3 worldPos = treeWorldPosition(inPosition, instancePos);

    fragWorldPos = worldPos;
    gl_Position = lighting.viewProj * vec4(worldPos, 1.0);
    fragNormal = treeWorldNormal(inNormal, instancePos);
    fragTexCoord = inTexCoord;
    fragPosLightSpace = lighting.lightSpaceMatrix * vec4(worldPos, 1.0);
}
