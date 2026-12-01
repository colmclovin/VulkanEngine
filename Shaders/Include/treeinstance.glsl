// Shaders/Include/treeinstance.glsl
// Per-tree variation, shared by tree_instanced.vert and shadow_tree_instanced.vert so trees and their
// shadows always match. Every tree gets a random (but fixed, from its position) turn and size.
#ifndef TREEINSTANCE_GLSL
#define TREEINSTANCE_GLSL

const float TREE_MIN_SCALE = 0.8;
const float TREE_MAX_SCALE = 1.25;
const float TREE_SINK = 0.25;   // pushed slightly into the ground so roots don't float on slopes

float treeHash(vec2 p, float salt) {
    return fract(sin(dot(mod(p, 1000.0), vec2(12.9898, 78.233)) + salt) * 43758.5453);
}

// Model-space position/normal -> world, for the tree standing at instancePos
vec3 treeWorldPosition(vec3 local, vec3 instancePos) {
    float angle = treeHash(instancePos.xz, 11.0) * 6.2831853;
    float scale = mix(TREE_MIN_SCALE, TREE_MAX_SCALE, treeHash(instancePos.xz, 12.0));
    float c = cos(angle), s = sin(angle);
    vec3 p = local * scale;
    return vec3(c * p.x + s * p.z, p.y - TREE_SINK, -s * p.x + c * p.z) + instancePos;
}

vec3 treeWorldNormal(vec3 n, vec3 instancePos) {
    float angle = treeHash(instancePos.xz, 11.0) * 6.2831853;
    float c = cos(angle), s = sin(angle);
    return vec3(c * n.x + s * n.z, n.y, -s * n.x + c * n.z);
}

#endif
