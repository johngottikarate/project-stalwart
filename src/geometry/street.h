// street.h - the street track: one complete, engineered route from a public street to the hero entrance
// ([street] section). Owned by the street track; see docs/agent-reports/street.md for the references.
//
// PlanStreet lays out (no geometry):
//   - a public residential street along the east side of the site (crowned two-lane carriageway, curbs, a lawn
//     strip with lamp posts on the west side, sidewalks on both sides, storm inlets at the gutter low points);
//   - the courtyard drive in front of the main block's courtyard facade (5.5 m, one-way cross-fall to the far
//     gutter, inlets at the gutter lows), its mouth on the street with curb fillets, a dead end with an
//     18 x 16 m turning area at the west end, perpendicular parking pockets on the far side, a concrete refuse
//     container pad beside the turning area;
//   - the frontage sidewalk (raised 0.15 m) between the front lawn and the drive, joined to the street sidewalk;
//   - dropped curbs and parallel ramps where the accessible route crosses the drive mouth;
//   - the hero porch (entrance_2: landing, steps, canopy, light, bench, litter bin, intercom);
//   - snow stores (ploughed banks and corner piles), puddles in settled asphalt, asphalt patches;
//   - validation records: SceneGeometry::LayoutBox / LayoutPath entries (walk, accessible, car, refuse_truck,
//     fire_access, parking_bay, bin_area, snow_store, clearance).
// The design heights are analytic (StreetPlan::DriveY / SidewalkY / CurbTopY) so the ground grid
// (scenery.cpp), the street geometry (street_build.cpp) and tools/streettest.cpp agree exactly.
#pragma once
#include "geometry/scenery_parts.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sw::geo {

// Settled water dips ("birdbaths", street.md): the bowl's radius wanders with the angle, r(theta) = r S(theta),
// S = 1 + sum_k a_k cos(k theta + phi_k) for k = 2..4 (lobes a third to a half of the rim), seeded from the dip's
// position so it does not change with its id. The water's shoreline is where the bowl meets the water level, so the
// lobes become the puddle's outline.
struct PuddleShape
{
    static constexpr int kHarmonics = 3;
    float amp[kHarmonics] = {};
    float phase[kHarmonics] = {};
    float S(float theta) const;
    float MaxS() const;
};
PuddleShape PuddleShapeFor(V3 centre);

// Polar curves r(theta) about a centre: the largest distance of the curve from the chords of an n-vertex polygon
// on it (8 samples per chord), and the smallest n (a multiple of 4) that keeps it within maxError.
float PolarChordError(const std::function<float(float)>& R, int n);
int PolarSegments(const std::function<float(float)>& R, float maxError);
constexpr float kPuddleChordError = 0.0005f;  // 0.5 mm: a pixel at 1600 x 900, 60 deg FOV is 0.5 mm at 0.39 m and
                                              // 2.2 mm at the nearest ground a 1.7 m eye sees (1.7 m away)
constexpr float kPuddleRimRise = 0.0015f;     // the water mesh ends where the bowl is this far above the water
constexpr float kPuddleFineCell = 0.05f;      // ground grid cell over a water bowl (scenery.cpp)
constexpr float kSnowFineCell = 1.0f;         // ground grid cell where the slush around a snow store reaches
constexpr float kSnowSkirtReach = 0.45f;      // how far past a snow store's footprint its slush can reach (m)
constexpr float kPuddleSmoothQIn = 0.6f;      // ground is the exact bowl inside q = (rho / r S)^2 < this,
constexpr float kPuddleSmoothQOut = 0.95f;    // the coarse grid's surface beyond this (scenery.cpp)

struct StreetPlan
{
    bool enabled = false;

    // ---- engineered carriageway surfaces ---------------------------------------------------------------
    // Height of a surface at (x, z): base - crossFall * |lat - highLat| + Sag(along), with lat clamped to
    // [latLo, latHi] (extrapolation limit). axis 0: runs along x (lat = z); axis 1: runs along z (lat = x).
    // crossFall < 0 makes the surface rise away from highLat (parking pockets draining back to the drive).
    struct Surface
    {
        std::string name;
        Area area;
        int axis = 0;
        float highLat = 0, base = 0, crossFall = 0.015f;
        float latLo = 0, latHi = 0;
        std::vector<float> lows;  // along-coordinates of the gutter low points (storm inlets); sorted
        float sag = 0;            // rise of the profile midway between two lows (m)
        bool curbed = true;       // false: crumbling edge straight into the lawn (no curb)
    };
    std::vector<Surface> surfaces;

    // Curb fillet at a drive mouth: inside `box` and within `r` of `c` is the lawn corner (not carriageway).
    struct Fillet { V3 c; float r = 0; Area box; };
    std::vector<Fillet> fillets;

    // ---- curbs ----------------------------------------------------------------------------------------------
    // Polyline on the ground along the curb's carriageway face; `lawnSide` is the horizontal unit normal toward
    // the raised side (sidewalk, lawn). type 0 road curb (BR 100.30.15), 1 garden curb (BR 100.20.8, placed on
    // the sidewalk's lawn edge; its face line is the sidewalk edge and lawnSide points into the lawn).
    struct Curb { std::string name; std::vector<V3> pts; V3 lawnSide; int type = 0; };
    std::vector<Curb> curbs;

    // Dropped-curb cores (a segment along the curb face). Within `core` metres of it the curb and any sidewalk
    // come down to the local gutter + droppedExposure, then rise back linearly over `ramp` metres. n points from
    // the core onto the carriageway (filled by the planner); depth is the drop at the core's middle (report).
    struct DropCurb { std::string name; V3 a, b; float ramp = 3.5f; float depth = 0; float core = 0.3f; V3 n; };
    std::vector<DropCurb> drops;

    // ---- raised walking surfaces ---------------------------------------------------------------------------
    // A sidewalk patch is rect, optionally clipped to the disc (clipC, clipR) (the lawn side of a fillet).
    // walls: bit 0 x0 side, 1 x1, 2 z0, 3 z1 - which rect sides get an exposed side face.
    struct Sidewalk { std::string name; Area rect; bool clip = false; V3 clipC; float clipR = 0; uint32_t walls = 15; };
    std::vector<Sidewalk> sidewalks;

    // ---- the hero porch (entrance_2) -------------------------------------------------------------------
    struct Porch
    {
        bool valid = false;
        V3 door;            // world point on the door threshold (recess floor centre, y = sill)
        V3 out;             // horizontal unit vector out of the facade
        V3 along;           // horizontal unit vector along the facade (right as seen from outside)
        float towerFront = 0.3f; // stair tower protrusion (out distance of its face)
        float sill = 0.45f;      // door threshold height (block_gen door v0)
        float landingDepth = 1.5f, width = 2.6f;
        int risers = 2;
        float riser = 0, tread = 0.35f;
        float footOut = 0;       // out distance of the lowest riser (start of the porch path)
        float pathTop = 0;       // porch path height at the foot of the steps
        float sidewalkOut = 0;   // out distance where the porch path meets the sidewalk
        float canopyUnder = 2.65f, canopyThick = 0.12f, canopyOut = 2.0f, canopyWidth = 2.9f;
    } porch;

    // ---- parking, bins, snow, puddles, lamps ---------------------------------------------------------------
    struct Bay { std::string name; V3 c; float yawDeg = 0; float halfLen = 2.5f, halfWid = 1.25f; bool lawn = false; };
    std::vector<Bay> bays;
    struct BinPad { V3 c; float yawDeg = 0; float halfW = 3.6f, halfD = 1.6f; bool valid = false; } binPad;
    // low: a ridge the turning blade spilled, without a cut face, its ends running out.
    // shovel0 / shovel1: the end at a / b was cut through by a shovel (a path, a pocket, an inlet), not left by the plough.
    struct Pile { std::string name; V3 a, b; float width = 1.5f, height = 0.6f; bool corner = false, low = false, shovel0 = false, shovel1 = false; };
    std::vector<Pile> snow;                  // ploughed banks (a-b along the bank) and corner piles (a = centre)
    // id names a water dip for SceneGeometry::PuddlePlane: stable for the same data/scene.cfg (FinishStreetPlan).
    // Water dips also carry their bowl shape, the design height at the centre (the bowl's floor is levelled toward
    // it), the water level (FinishStreetPlan: below the bowl's spill height) and the hidden rim of the water mesh
    // (where the bowl is kPuddleRimRise above the water), sampled at kRimSamples angles; RimR interpolates them.
    struct Dip
    {
        V3 c; float r = 1.5f, depth = 0.035f; bool water = true; std::string id;
        PuddleShape shape; float designC = 0, level = 0;
        std::vector<float> rim;
        static constexpr int kRimSamples = 2048;
        float RimR(float theta) const;   // periodic Catmull-Rom through rim
        float Q(float x, float z) const; // (rho / r S(theta))^2
    };
    std::vector<Dip> dips;                   // settled asphalt (puddle where water = true)
    struct Patch { V3 c; float hx = 1, hz = 1, yawDeg = 0; };
    std::vector<Patch> patches;              // asphalt repairs (thin raised boxes)
    struct Inlet { V3 c; V3 alongCurb; };    // storm inlet grate centre (y ignored) and the curb direction
    std::vector<Inlet> inlets;
    struct Lamp { V3 base; V3 armDir; bool lit = true; };
    std::vector<Lamp> lamps;                 // public street lamps (concrete poles)
    std::vector<std::vector<V3>> desireLines; // trodden snow across a lawn corner

    // Cast slabs on the lawn: the porch path, the other entrances' paths, the refuse container pad. The top runs
    // linearly in z from (zA, yA) to (zB, yB) and is constant beyond. The ground keeps the lawn under them.
    struct Slab { std::string name; Area rect; float zA = 0, yA = 0, zB = 1, yB = 0; };
    std::vector<Slab> slabs;
    float SlabTop(const Slab& s, float z) const;

    // ---- validation records (copied into SceneGeometry by BuildStreet) ---------------------------------
    std::vector<SceneGeometry::LayoutBox> boxes;
    std::vector<SceneGeometry::LayoutPath> paths;

    // ---- parameters ---------------------------------------------------------------------------------
    float curbExposure = 0.15f;      // road curb above the gutter
    float droppedExposure = 0.015f;  // dropped curb above the gutter (accessible crossing)
    float sidewalkRise = 0.15f;      // sidewalk top above the carriageway datum
    float gardenCurbProud = 0.02f;   // garden curb above the sidewalk
    float lawnLift = 0.05f;          // lawn behind a curb sits this much above the carriageway datum
    Area frontLawn;                  // main block front lawn (verge) between facade and frontage sidewalk
    float streetX = 0;               // public street centreline
    std::vector<Area> hardAreas;     // every area added to ScenerySite::paths (for the ground grid lines)

    // ---- queries (all world metres) -------------------------------------------------------------------
    bool IsHard(float x, float z) const;                  // on an engineered carriageway (incl. mouth flares)
    float HardDist(float x, float z) const;               // horizontal distance to the carriageway (0 on it)
    // Blended design height of the carriageways around (x, z) with falloff radius R; returns false where no
    // surface is within R.
    bool DesignY(float x, float z, float R, float& y) const;
    float DriveY(float x, float z) const;                 // carriageway surface (design + settled dips)
    float Drop(float x, float z) const;                   // dropped-curb field (m)
    float SidewalkY(float x, float z) const;              // top of a sidewalk at (x, z)
    float CurbTopY(float x, float z, int type) const;     // top of a curb stone centred at (x, z)
    float DipDepth(float x, float z) const;              // depression below the design surface
    float WaterShore(const Dip& d, float theta, float rise = 0) const;   // first rho where DriveY >= level + rise
    // Ground grid over water bowls (scenery.cpp): whether a cell needs the fine grid, and the blend from the exact
    // bowl (0) to the coarse grid's surface (1) at (x, z).
    bool NeedsFineGround(const Area& cell) const;
    // Slush around the snow stores (scenery.cpp writes it to the ground's extra.y; shaders/snow.hlsli shapes it): a linear
    // ramp, 1 at a store's footprint, 0 at kSnowSkirtReach outside it, up to 3 under it. NeedsSnowGround: the cell reaches it.
    float SnowSkirt(float x, float z) const;
    bool NeedsSnowGround(const Area& cell) const;
    float FineGroundBlend(float x, float z) const;
private:
    float DipDrop(float x, float z, float design) const;
};

// Lays out the street from [street] and the main block (blocks[0]); `ground` is the extent of the ground grid
// (the street runs its full length). Returns enabled = false when [street] enabled = 0 or there is no block.
std::shared_ptr<StreetPlan> PlanStreet(const Config& cfg, const std::vector<BlockInfo>& blocks, const Area& ground);
// After PlanSquare: snow banks broken where walkways cross, puddles and patches, validation records.
void FinishStreetPlan(const Config& cfg, const std::vector<BlockInfo>& blocks, const ScenerySite& site, StreetPlan& plan);

// Emits the street geometry, its lights, and appends the plan's LayoutBox / LayoutPath records.
// groundY(x, z) is the ground grid's surface (lawns), used to seat snow banks and furniture.
// Builder state is set per part; callers reset it afterwards.
void BuildStreet(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene,
                 const std::function<float(float, float)>& groundY);

} // namespace sw::geo
