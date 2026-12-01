// TreeLod.h
#pragma once
#include <array>
#include <cstdint>
#include <vector>

class Mesh;

// Number of detail levels the tree renderer picks between: 0 = the full model, 1 = mid distance, 2 = far.
// MUST match TREE_LOD_COUNT in tree_cull.comp.
constexpr uint32_t TREE_LOD_COUNT = 3;

struct TreeLodRange {
    uint32_t indexCount = 0;
    uint32_t firstIndex = 0;
};

// One entry per submesh (bark, leaf cards...): the index range to draw for each detail level.
using TreeSubmeshLods = std::array<TreeLodRange, TREE_LOD_COUNT>;

// Builds the lower detail levels of the tree on the CPU, before the mesh is uploaded. New indices (and,
// for leaf cards, new vertices) are appended to the mesh, so every level lives in the same vertex/index
// buffers and the indirect draws only need a different firstIndex/indexCount per chunk.
//   - Leaf submeshes (made of separate 2-triangle cards) keep a random subset of cards, each scaled up
//     about its own center so the canopy keeps roughly the same coverage.
//   - Other submeshes (bark) keep their largest connected pieces (trunk, big branches) and drop twigs.
// Call before Mesh::UploadToGPU.
std::vector<TreeSubmeshLods> BuildTreeLods(Mesh &mesh);
