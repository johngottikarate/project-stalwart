// ao_bake.h - baked per-vertex ambient visibility (the study's "occlusion stored with the mesh" idea).
// Owned by the AO agent. Interface fixed by the coordinator; BuildScene() calls it last.
#pragma once
#include "geometry/geo_util.h"
#include "interfaces.h"
#include "geometry/light_bake.h"
#include <cstddef>
#include <memory>

namespace sw::geo {

struct MeshRayHit
{
    float distance = 0;
    float u = 0, v = 0;       // weights of the second and third indexed vertices
    uint32_t triangle = 0;   // index of the triangle in Mesh::indices (in groups of three)
};

// Immutable copy of the mesh acceleration data. Use unit ray directions and distances in metres.
class MeshRayCaster
{
public:
    explicit MeshRayCaster(const Mesh& mesh, bool omitEmitters = false);
    ~MeshRayCaster();
    bool Closest(V3 origin, V3 direction, float maxDistance, MeshRayHit& hit) const;
    bool Occluded(V3 origin, V3 direction, float maxDistance) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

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
//
// Implementation notes (ao_bake.cpp): binned-SAH BVH, cosine-weighted Cranley-Patterson-rotated
// Hammersley rays seeded by a hash of the vertex's quantised (pos, normal), so the result does not
// depend on vertex order or thread count. ao = 1 - mean(w(t)), w(t) = 1 - (t/maxDistance)^2 for the
// closest hit t (0 for a miss): near occluders count fully, distant ones fade out. Vertices with
// identical position and normal (0.1 mm / 1e-4) are ray cast once and share the value.
// Test-only hook (defined in ao_bake.cpp, declared in tools/aotest.cpp):
//   AoStats BakeAmbientVisibilityTest(Mesh&, const AoSettings&, bool distanceFalloff, size_t* uniqueKeysOut);
AoStats BakeAmbientVisibility(Mesh& mesh, const AoSettings& settings);

} // namespace sw::geo
