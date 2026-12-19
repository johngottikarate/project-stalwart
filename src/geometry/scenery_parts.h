// scenery_parts.h - how BuildScenery (scenery.cpp) is split between three owners.
// Interface fixed by the coordinator. All positions are WORLD space, metres, +Y up, ground at y = 0.
//   scenery.cpp        (ground agent): ComputeSite, ground grid, verges, curbs, footpaths, drain,
//                                      the "block_center" marker, extra.x post-pass, and BuildScenery itself
//                                      (ComputeSite -> ground -> BuildTrees -> BuildProps).
//   scenery_trees.cpp  (trees agent):  BuildTrees
//   scenery_props.cpp  (props agent):  BuildProps - lamps + PointLights, playground + "playground" marker,
//                                      benches, garage row / fence, mounds
//   scenery_square.cpp, scenery_statue.cpp, scenery_life.cpp: see the declarations below.
// BuildScenery order: ComputeSite (+PlanSquare) -> ground -> BuildSquare -> BuildStatue -> trees -> props -> life.
#pragma once
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sw::geo {

struct StreetPlan; // street.h (street track)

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

    // Neighbourhood square and footpath network (filled by PlanSquare, at the end of ComputeSite).
    Area square;                      // paved square; zero size if none
    V3 squareCentre;                  // the statue stands here
    struct Walkway { std::vector<V3> pts; float width = 1.6f; bool worn = false; };  // worn = trodden earth shortcut
    std::vector<Walkway> walkways;    // centre polylines on the ground (y = 0)

    // Street track (street.h, additive). Null / empty when [street] enabled = 0.
    std::shared_ptr<const StreetPlan> street; // engineered drive, street, sidewalks, porch and their design heights
    struct ParkingBay { std::string name; V3 centre; float yawDeg = 0; float halfLen = 2.5f, halfWid = 1.25f; };
    std::vector<ParkingBay> parking;  // marked bays (yawDeg: Frame yaw of a car parked nose-in); courtyard life parks here
    struct BinPad { V3 centre; float yawDeg = 0; bool valid = false; }; // open side (local +Z) faces the truck
    BinPad binPad;                    // refuse container pad; courtyard life builds the enclosure on it
    // Ground surface height at (x, z) once the ground is built (BuildScenery sets it before the street, props
    // and life run); empty before that, and callers then assume the old flat ground.
    std::function<float(float, float)> groundAt;
};

// True if p (x, z) lies inside any footprint, path, the square or a walkway, grown by margin metres.
bool SiteBlocked(const ScenerySite& site, float x, float z, float margin);

// scenery.cpp
ScenerySite ComputeSite(const Config& cfg, const std::vector<BlockInfo>& blocks);
// scenery_trees.cpp: [scenery] trees, tree_seed. MAT_BARK tubes. Must not place trunks where SiteBlocked(.., 1.5).
void BuildTrees(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene);
// scenery_props.cpp: lamps (+ lights, exactly one flickerChannel = 1), playground (+ marker), benches, edge row, mounds.
void BuildProps(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene);

// scenery_square.cpp (square agent): PlanSquare runs at the end of ComputeSite (layout only, no geometry);
// BuildSquare builds the paving, walkways, flower beds, square benches and the "square" marker.
void PlanSquare(const Config& cfg, const std::vector<BlockInfo>& blocks, ScenerySite& site);
void BuildSquare(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene);
// scenery_statue.cpp (statue agent): the monument and its plinth at site.squareCentre, marker "statue".
void BuildStatue(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene);
// scenery_life.cpp: geometry ranges and placement data for courtyard objects.
struct CourtyardObject
{
    std::string name;
    V3 position, halfExtent;
    float yaw = 0; // degrees
    uint32_t firstVertex = 0, vertexCount = 0;
    uint32_t firstIndex = 0, indexCount = 0;
    uint32_t flags = 0; // 1 = drive lane, 2 = movable, 4 = wall-mounted
};
struct CarBuild;
void BuildCourtyardLife(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene,
                        std::vector<CourtyardObject>* objects = nullptr, std::vector<CarBuild>* cars = nullptr);

} // namespace sw::geo
