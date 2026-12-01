#version 450
// Tree shadow pass: cut out the transparent parts of leaf cards so shadows have leaf shapes, not rectangles

layout(set = 1, binding = 0) uniform sampler2D treeTexture;

layout(location = 0) in vec2 fragTexCoord;

const float ALPHA_CUTOFF = 0.5;   // MUST match tree_instanced.frag

void main() {
    if (texture(treeTexture, fragTexCoord).a < ALPHA_CUTOFF) discard;
}
