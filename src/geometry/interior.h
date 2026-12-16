// interior.h - modelled 3D apartment interiors behind the facade (interior track).
// Interface fixed by the coordinator; the interior track owns interior*.cpp and this file's comments.
#pragma once
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <vector>

namespace sw::geo {

// Builds the flats named in [interior] (world space, after the blocks and facade life). Window panes in
// front of modelled rooms must carry VF_REAL_INTERIOR (set by block_gen for those flats); every interior
// surface carries VF_INDOOR and VF_NO_SNOW; indoor lamps use PointLight.indoor = 1. Adds LayoutBox entries
// (rooms, furniture, appliances, clearances) to scene.layoutBoxes and the "interior_*" markers.
void BuildInteriors(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene);

} // namespace sw::geo
