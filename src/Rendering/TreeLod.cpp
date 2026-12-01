// TreeLod.cpp
#include "TreeLod.h"
#include "Mesh.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numeric>
#include <random>
#include <unordered_map>

namespace {
    // ---- Tuning ----
    // Fraction of leaf cards kept at LOD 1 / LOD 2 (LOD 0 keeps all of them)
    constexpr float LEAF_KEEP[TREE_LOD_COUNT] = { 1.0f, 0.30f, 0.10f };
    // Kept cards grow by sqrt(1 / keep) so the canopy stays about as dense, but never more than this
    constexpr float MAX_CARD_SCALE = 2.75f;
    // Fraction of bark surface area kept at LOD 1 / LOD 2 (largest pieces first; twigs go first)
    constexpr float BARK_KEEP_AREA[TREE_LOD_COUNT] = { 1.0f, 0.75f, 0.45f };

    // A connected group of triangles (one leaf card, one branch...)
    struct Piece {
        std::vector<uint32_t> triStarts;   // offsets into Mesh::Indices of each triangle's first index
        std::vector<uint32_t> verts;       // unique vertex indices
        float area = 0.0f;
    };

    uint32_t Find(std::unordered_map<uint32_t, uint32_t> &parent, uint32_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }

    std::vector<Piece> FindPieces(const Mesh &mesh, uint32_t firstIndex, uint32_t indexCount) {
        std::unordered_map<uint32_t, uint32_t> parent;
        for (uint32_t i = firstIndex; i < firstIndex + indexCount; i++) parent[mesh.Indices[i]] = mesh.Indices[i];
        for (uint32_t t = firstIndex; t + 2 < firstIndex + indexCount; t += 3) {
            uint32_t a = Find(parent, mesh.Indices[t]);
            parent[Find(parent, mesh.Indices[t + 1])] = a;
            parent[Find(parent, mesh.Indices[t + 2])] = a;
        }

        std::unordered_map<uint32_t, size_t> rootToPiece;
        std::vector<Piece> pieces;
        for (uint32_t t = firstIndex; t + 2 < firstIndex + indexCount; t += 3) {
            uint32_t root = Find(parent, mesh.Indices[t]);
            auto [it, inserted] = rootToPiece.try_emplace(root, pieces.size());
            if (inserted) pieces.emplace_back();
            Piece &p = pieces[it->second];
            p.triStarts.push_back(t);
            const glm::vec3 &a = mesh.Vertices[mesh.Indices[t]].position;
            const glm::vec3 &b = mesh.Vertices[mesh.Indices[t + 1]].position;
            const glm::vec3 &c = mesh.Vertices[mesh.Indices[t + 2]].position;
            p.area += 0.5f * glm::length(glm::cross(b - a, c - a));
            for (int k = 0; k < 3; k++) {
                uint32_t v = mesh.Indices[t + k];
                if (std::find(p.verts.begin(), p.verts.end(), v) == p.verts.end()) p.verts.push_back(v);
            }
        }
        return pieces;
    }

    // Leaf cards: every piece is a separate quad (2 triangles, 4 corners)
    bool IsCardSubmesh(const std::vector<Piece> &pieces) {
        if (pieces.empty()) return false;
        for (const Piece &p : pieces)
            if (p.triStarts.size() != 2 || p.verts.size() != 4) return false;
        return true;
    }

    void AppendCardLod(Mesh &mesh, const std::vector<Piece> &cards, float keepFraction, uint32_t seed) {
        std::vector<size_t> order(cards.size());
        std::iota(order.begin(), order.end(), 0);
        std::mt19937 rng(seed);
        std::shuffle(order.begin(), order.end(), rng);

        size_t keep = std::max<size_t>(1, static_cast<size_t>(std::round(cards.size() * keepFraction)));
        float scale = std::min(std::sqrt(static_cast<float>(cards.size()) / keep), MAX_CARD_SCALE);

        for (size_t n = 0; n < keep; n++) {
            const Piece &card = cards[order[n]];
            glm::vec3 center(0.0f);
            for (uint32_t v : card.verts) center += mesh.Vertices[v].position;
            center /= static_cast<float>(card.verts.size());

            // Each kept card gets its own scaled copy of its corners (LOD 0 still uses the originals)
            std::unordered_map<uint32_t, uint32_t> remap;
            for (uint32_t v : card.verts) {
                Vertex copy = mesh.Vertices[v];
                copy.position = center + (copy.position - center) * scale;
                remap[v] = static_cast<uint32_t>(mesh.Vertices.size());
                mesh.Vertices.push_back(copy);
            }
            for (uint32_t t : card.triStarts)
                for (int k = 0; k < 3; k++) mesh.Indices.push_back(remap[mesh.Indices[t + k]]);
        }
    }

    void AppendLargestPiecesLod(Mesh &mesh, std::vector<Piece> pieces, float keepAreaFraction) {
        std::sort(pieces.begin(), pieces.end(), [](const Piece &a, const Piece &b) { return a.area > b.area; });
        float total = 0.0f;
        for (const Piece &p : pieces) total += p.area;

        float kept = 0.0f;
        for (const Piece &p : pieces) {
            if (kept >= total * keepAreaFraction) break;
            kept += p.area;
            for (uint32_t t : p.triStarts)
                for (int k = 0; k < 3; k++) mesh.Indices.push_back(mesh.Indices[t + k]);
        }
    }
}

std::vector<TreeSubmeshLods> BuildTreeLods(Mesh &mesh) {
    std::vector<TreeSubmeshLods> result;
    result.reserve(mesh.SubMeshes.size());

    for (size_t s = 0; s < mesh.SubMeshes.size(); s++) {
        const SubMesh sub = mesh.SubMeshes[s];
        TreeSubmeshLods lods{};
        lods[0] = { sub.indexCount, sub.indexOffset };

        std::vector<Piece> pieces = FindPieces(mesh, sub.indexOffset, sub.indexCount);
        bool cards = IsCardSubmesh(pieces);

        for (uint32_t lod = 1; lod < TREE_LOD_COUNT; lod++) {
            uint32_t first = static_cast<uint32_t>(mesh.Indices.size());
            if (cards) AppendCardLod(mesh, pieces, LEAF_KEEP[lod], 1337u + static_cast<uint32_t>(s) * 31u + lod);
            else       AppendLargestPiecesLod(mesh, pieces, BARK_KEEP_AREA[lod]);
            lods[lod] = { static_cast<uint32_t>(mesh.Indices.size()) - first, first };
        }

        std::cout << "Tree LODs, submesh " << s << (cards ? " (leaf cards)" : " (solid)") << ": "
                  << lods[0].indexCount / 3 << " / " << lods[1].indexCount / 3 << " / " << lods[2].indexCount / 3
                  << " triangles" << std::endl;
        result.push_back(lods);
    }
    return result;
}
