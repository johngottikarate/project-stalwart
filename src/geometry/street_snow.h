// street_snow.h - the ground's snow from its causes (street track; contract approved by the coordinator 2026-12-21).
//
// One bake at BuildScene, after everything on the ground exists, into SceneGeometry::snowGround (SLOT_SNOW_GROUND):
//   - the scene's own opaque meshes rasterised from above at 0.25 m: what stands on the ground (blocks, cars, fences,
//     bins, canopies, tree crowns) needs no registration to shelter, scour or intercept;
//   - wind: Winstral, Elder & Davis 2002 (J. Hydrometeorology 3:524) upwind shelter index Sx over that height field
//     along the scene wind (roof_shared.h SCENE_WIND_TO_X/Z), plus the horseshoe-vortex scour strip at the foot of a
//     windward face (O'Rourke, STRUCTURE Aug 2021);
//   - heat: a melt strip along every plinth (warm basement) and the district-heating mains, which are routed here and
//     also recorded as LayoutPath kind "heating_main";
//   - wear: shovelled paving, ploughed and driven asphalt, trodden desire lines across the lawn, parked cars (a car that
//     has moved since the snowfall leaves a packed rectangle, one that has not leaves bare ground);
//   - cover: canopies and crowns intercept the fall, displaced downwind by the slant of the falling snow.
// The causes meet in roof_shared.h's SnowDepthFromCauses / SnowDepthUnderCover, the same functions the roof calls.
#pragma once
#include "interfaces.h"
#include <cstddef>
#include <vector>

namespace sw::geo {

struct BlockInfo;
struct CarBuild;
struct ScenerySite;

constexpr float kSnowGroundCellsPerM = 4.0f;   // 0.25 m texels
// panelSize.x of a ground step's vertical face (scenery.cpp Skirts); panelPos.y = height above the lower side. Same value
// as GROUND_STEP_FACE in shaders/snow.hlsli (snowtest compares them).
constexpr float kGroundStepFace = -7.0f;
// panelSize.x of a kerb stone's top: the shovel and the plough pass beside it, so most of its snow stays (snow.hlsli KERB_TOP).
constexpr float kKerbTop = -8.0f;
// panelSize.x of a flower bed's earth: inside its curbs nothing was shovelled or trodden (snow.hlsli BED_EARTH).
constexpr float kBedEarth = -9.0f;
constexpr float kSnowGroundDepthScale = 3.0f;  // r channel = relative depth / 3 (SnowDepthFromCauses tops out at 2.8)

struct SnowGroundStats
{
    double seconds = 0, groundSeconds = 0, rasterSeconds = 0, windSeconds = 0, combineSeconds = 0;
    size_t groundVerts = 0, rasterTris = 0, heatingMains = 0, desireLines = 0, carsBare = 0, carsMoved = 0;
};

// Marks VF_GROUND on the ground's vertices among [firstVertex, end), bakes scene.snowGround and appends the heating
// mains to scene.layoutPaths. `cars` are the parked cars courtyard life built (their footprints and states).
SnowGroundStats BakeGroundSnow(const ScenerySite& site, const std::vector<BlockInfo>& blocks, const std::vector<CarBuild>& cars,
                               size_t firstVertex, SceneGeometry& scene);

// Channels of the baked map at world (x, z), bilinear on mip 0: relative depth (x the open-ground fall), wear, melt,
// wind (0.5 calm). Outside the map: open ground (1, 0, 0, 0.5). For the CPU side (props, tests).
struct SnowGroundSample { float relDepth = 1, wear = 0, melt = 0, wind = 0.5f; };
SnowGroundSample SampleSnowGround(const SceneGeometry::SnowGround& map, float x, float z);

// A parked car that has moved since the last fall (seeded from where it stands, half of the drivable ones): it left a
// packed rectangle; a car that has not (a wreck, a covered one, a snowed-in one, the other half) has bare ground under it.
bool CarMovedSinceSnow(const CarBuild& c);

// True for a vertex that belongs to the ground (VF_GROUND rule, shared with streettest).
bool IsGroundVertex(const Vertex& v, float groundY);

} // namespace sw::geo
