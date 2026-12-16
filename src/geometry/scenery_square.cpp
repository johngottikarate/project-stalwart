// scenery_square.cpp - PLACEHOLDER written by the coordinator; the square agent replaces it.
// PlanSquare already reads [square] so the other agents see the real square while they work.
#include "geometry/scenery_parts.h"

namespace sw::geo {

void PlanSquare(const Config& cfg, const std::vector<BlockInfo>&, ScenerySite& site)
{
    const float3 c = cfg.Vec3("square", "centre", {26, 0, -30});
    const float2 s = cfg.Vec2("square", "size", {20, 20});
    site.squareCentre = {c.x, 0.0f, c.z};
    site.square = {c.x - 0.5f * s.x, c.z - 0.5f * s.y, c.x + 0.5f * s.x, c.z + 0.5f * s.y};
}

void BuildSquare(const Config&, const ScenerySite&, MeshBuilder&, SceneGeometry&) {}

} // namespace sw::geo
