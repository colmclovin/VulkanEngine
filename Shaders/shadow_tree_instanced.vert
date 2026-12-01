#version 450
#extension GL_GOOGLE_include_directive : require
#include "Include/treeinstance.glsl"

layout(push_constant) uniform PushConstants {
    mat4 lightSpaceMatrix;
} pc;

layout(std430, set = 0, binding = 0) readonly buffer InstanceBuffer {
    vec4 instances[];
};

layout(location = 0) in vec3 inPosition;
layout(location = 2) in vec2 inTexCoord;

layout(location = 0) out vec2 fragTexCoord;

void main() {
    vec3 worldPos = treeWorldPosition(inPosition, instances[gl_InstanceIndex].xyz);   // same as tree_instanced.vert
    fragTexCoord = inTexCoord;
    gl_Position = pc.lightSpaceMatrix * vec4(worldPos, 1.0);
}
