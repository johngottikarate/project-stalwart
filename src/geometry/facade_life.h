// facade_life.h - the lived-in clutter on the facades (facade-life agent owns facade_life.cpp).
// Called from BuildScene right after every block is built: satellite dishes, laundry, glazed-in
// loggias, flower boxes, antennas, cables, boarded windows... all in world space, using BlockInfo.
#pragma once
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <vector>

namespace sw::geo {

void BuildFacadeLife(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene);

} // namespace sw::geo
