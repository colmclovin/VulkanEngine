// TerrainRaycast.cpp
#include "TerrainRaycast.h"
#include "../Utils/GpuNoiseMatch.h"
#include <cmath>
#include <unordered_map>
#include <algorithm>
//glm::vec3 TerrainRaycast::RaycastToTerrain(glm::vec3 rayOrigin, glm::vec3 rayDir, const TerrainSettings &terrainSettings) {
//	const float stepSize = 0.25f;
//	const float maxDistance = 600.0f;
//
//	glm::vec3 pos = rayOrigin;
//	for (float t = 0.0f; t < maxDistance; t += stepSize) {
//		pos = rayOrigin + rayDir * t;
//		if (pos.y <= terrainY) {
//			return glm::vec3(pos.x, terrainY, pos.z);
//		}
//	}
//	return rayOrigin + rayDir * maxDistance;
//}
glm::vec3 TerrainRaycast::RaycastToTerrain(glm::vec3 origin, glm::vec3 dir, const TerrainSettings &s) {
    const float seed = (float)s.seed;
    const float maxDist = 600.0f;
    const float coarseStep = 2.0f;
    const float fineStep = 0.25f;

    // Placement uses the rendered mesh height, so the hit must too: any mismatch shifts the hit sideways.
    // The mesh height interpolates full terrain samples at the mesh vertices, which are expensive and shared by
    // every step inside the same triangle, so remember them for the length of this ray.
    std::unordered_map<uint64_t, float> vertexCache;
    vertexCache.reserve(128);
    const float cs = GpuNoiseMatch::TERRAIN_MESH_CELL_SIZE;
    auto vertex = [&](int ix, int iz) {
        const uint64_t key = ((uint64_t)(uint32_t)ix << 32) | (uint32_t)iz;
        auto it = vertexCache.find(key);
        if (it != vertexCache.end()) return it->second;
        const float h = GpuNoiseMatch::SampleHeight(ix * cs, iz * cs, seed);
        vertexCache.emplace(key, h);
        return h;
    };
    auto surface = [&](float x, float z) {   // same triangles as GpuNoiseMatch::SampleMeshHeight
        const float fx = x / cs, fz = z / cs;
        const float gx = std::floor(fx), gz = std::floor(fz);
        const float u = fx - gx, v = fz - gz;
        const int ix = (int)gx, iz = (int)gz;
        const float tl = vertex(ix, iz), tr = vertex(ix + 1, iz), bl = vertex(ix, iz + 1), br = vertex(ix + 1, iz + 1);
        if (u + v <= 1.0f) return tl + u * (tr - tl) + v * (bl - tl);
        return br + (1.0f - u) * (bl - br) + (1.0f - v) * (tr - br);
    };
    auto gap = [&](float t) {   // height of the ray above the ground at t (negative = under it)
        const glm::vec3 p = origin + dir * t;
        return p.y - surface(p.x, p.z);
    };
    auto below = [&](float t) { return gap(t) <= 0.0f; };

    // 1) Coarse: cheap height plus a safety margin finds where the ray gets near the ground
    float t = 0.0f;
    float nearT = -1.0f;
    for (float prev = 0.0f; t < maxDist; prev = t, t += coarseStep) {
        glm::vec3 p = origin + dir * t;
        if (p.y <= GpuNoiseMatch::SampleHeightFast(p.x, p.z, seed) + 3.0f) {
            nearT = prev;
            break;
        }
    }
    if (nearT < 0.0f) return origin + dir * maxDist;

    // 2) Fine: march on from there with the exact surface until the ray actually goes under it.
    //    (The margin means the coarse stop can be well above the ground; the real hit is further along.)
    //    Steps grow with the height above the ground, so a big gap closes in a few steps instead of hundreds.
    float lo = nearT;
    float hi = -1.0f;
    for (float ft = nearT; ft < maxDist;) {
        const float g = gap(ft);
        if (g <= 0.0f) {
            hi = ft;
            break;
        }
        lo = ft;
        ft += std::max(fineStep, g * 0.5f);
    }
    if (hi < 0.0f) return origin + dir * maxDist;

    // 3) Bisect the last step
    for (int i = 0; i < 10; i++) {
        float mid = 0.5f * (lo + hi);
        (below(mid) ? hi : lo) = mid;
    }
    return origin + dir * (0.5f * (lo + hi));
}
