// scenery.h - courtyard and surroundings ([scenery] section). Owned by the scenery agent.
// Interface fixed by the coordinator; the block agent calls this from BuildScene().
#pragma once
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <vector>

namespace sw::geo {

struct CarBuild;

// Emits the ground (asphalt grid, verges, curbs, footpaths), bare trees, street lamps (+ PointLights),
// the playground frame, benches and edge props into `b` in WORLD space (it resets b.xf to identity
// and restores nothing: callers set what they need afterwards). Uses `blocks` (already generated)
// to keep props out of building footprints and to run verges and paths along the facades.
// Appends markers "playground" and "block_center" to scene.markers and lights to scene.lights.
// `cars` (optional, tests): receives the measurements of every parked car (car_model.h).
void BuildScenery(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene,
                  std::vector<CarBuild>* cars = nullptr);

} // namespace sw::geo
