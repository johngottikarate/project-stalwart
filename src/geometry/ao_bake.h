// ao_bake.h - baked per-vertex ambient visibility (the study's "occlusion stored with the mesh" idea).
// Owned by the AO agent. Interface fixed by the coordinator; BuildScene() calls it last.
#pragma once
#include "interfaces.h"
#include <cstddef>

namespace sw::geo {

struct AoSettings
{
    int   rays = 48;            // cosine-weighted hemisphere rays per vertex ([weather] ao_rays)
    float maxDistance = 8.0f;   // metres; a ray reaching this is unoccluded
    float normalOffset = 0.02f; // origin offset along the vertex normal (m)
    int   threads = 0;          // 0 = std::thread::hardware_concurrency()
};

struct AoStats
{
    double seconds = 0;          // wall-clock time of the whole bake (BVH build included)
    double bvhSeconds = 0;
    size_t vertices = 0, triangles = 0, bvhNodes = 0;
    float  meanAo = 0;
};

// Fills Vertex.ao (0 = fully enclosed, 1 = open sky) for every vertex in `mesh`, ray casting against
// all triangles of `mesh`. Deterministic for a given mesh and settings (no time-based seeds).
// Triangles of MAT_GLASS and MAT_LAMP still occlude. Rays that leave below the horizon of the
// ground (y < 0 plane) count as occluded only if they hit geometry; there is no implicit ground.
AoStats BakeAmbientVisibility(Mesh& mesh, const AoSettings& settings);

} // namespace sw::geo
