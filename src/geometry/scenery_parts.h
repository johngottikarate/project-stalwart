// scenery_parts.h - how BuildScenery (scenery.cpp) is split between three owners.
// Interface fixed by the coordinator. All positions are WORLD space, metres, +Y up, ground at y = 0.
//   scenery.cpp        (ground agent): ComputeSite, ground grid, verges, curbs, footpaths, drain,
//                                      the "block_center" marker, extra.x post-pass, and BuildScenery itself
//                                      (ComputeSite -> ground -> BuildTrees -> BuildProps).
//   scenery_trees.cpp  (trees agent):  BuildTrees
//   scenery_props.cpp  (props agent):  BuildProps - lamps + PointLights, playground + "playground" marker,
//                                      benches, garage row / fence, mounds
#pragma once
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <vector>

namespace sw::geo {

struct Area { float x0 = 0, z0 = 0, x1 = 0, z1 = 0; };   // axis-aligned rectangle on the ground, x0 < x1, z0 < z1

struct Footprint
{
    Area area;            // building footprint
    V3   courtyardDir;    // unit, horizontal: direction the courtyard facade faces
    float roofY = 0;
};

struct ScenerySite
{
    Area courtyard;                   // whole asphalt extent ([scenery] courtyard_size, centred between blocks)
    std::vector<Footprint> footprints;// one per block, blocks[0] = main
    std::vector<Area> verges;         // packed-earth strips along facades (trees go here mostly)
    std::vector<Area> paths;          // footpaths to entrances and the courtyard road: keep props/trees off these
    std::vector<V3> entrances;        // world position of each entrance door (courtyard side, at ground)
    V3 playground;                    // [scenery] playground
    float groundY = 0;                // ground height (always 0 for now)
};

// True if p (x, z) lies inside any footprint or path, grown by margin metres.
bool SiteBlocked(const ScenerySite& site, float x, float z, float margin);

// scenery.cpp
ScenerySite ComputeSite(const Config& cfg, const std::vector<BlockInfo>& blocks);
// scenery_trees.cpp: [scenery] trees, tree_seed. MAT_BARK tubes. Must not place trunks where SiteBlocked(.., 1.5).
void BuildTrees(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene);
// scenery_props.cpp: lamps (+ lights, exactly one flickerChannel = 1), playground (+ marker), benches, edge row, mounds.
void BuildProps(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene);

} // namespace sw::geo
