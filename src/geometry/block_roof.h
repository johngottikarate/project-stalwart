// block_roof.h - roofs and the floors people walk on, for the block generator (block_gen.cpp calls these).
// Shapes come from the fields in src/shared/roof_shared.h, which the shader (shaders/roof_floor.hlsli) reads too.
#pragma once
#include "geometry/mesh_builder.h"
#include "shared/roof_shared.h"
#include <vector>

namespace sw::geo {

// A flight of precast entrance steps ending in a landing at the door, in the builder's local frame.
// Reference: the 1967 I-515/5 entrance in review/shading/refphotos/moscow_i-515_entrance_door.jpg: precast steps
// with an L50x50 steel angle cast into the nosing, the concrete spalled below the angle by rust and knocks, the
// treads walked grey down the middle.
struct PorchSteps
{
    V3 base;               // ground point under the middle of the landing's back edge (the tower face, door axis)
    V3 right;              // along the steps (unit, horizontal)
    V3 out;                // away from the door (unit, horizontal)
    float halfWidth = 1.05f; // the flight; with the 0.2 m cheeks the porch keeps its 2.5 m width
    float rise = 0.15f;    // every riser
    float going = 0.30f;   // every tread except the landing
    float landing = 1.10f; // landing depth in front of the door
    int risers = 3;        // the last riser carries the landing
    float traffic = 1.0f;  // Footfall scale (roof_shared.h)
    float seed = 0.0f;     // 0..1, picks the chips and which nosings carry an angle
    uint32_t angleMask = 0;// bit k: element k's nosing carries a steel angle (0 = choose from the seed)
    float sink = 0.0f;     // the blocks reach this far below `base` (into the path)
    float cheek = 0.20f;   // cast cheek walls outside +-halfWidth (0: none, and no handrail)
    float cheekProud = 0.30f; // the cheek beside the landing stands this far above it
};

// Emits the steps (MAT_TREAD, steel angles MAT_RUST_METAL). Leaves the builder's state as it found it except for
// material, seed, panel and flags, which it resets to MAT_CONCRETE / 0 / nullptr / 0. Returns the elements' outer box.
void BuildPorchSteps(MeshBuilder& b, const PorchSteps& s, V3* boxMin = nullptr, V3* boxMax = nullptr);

// The nosing profile of one column (for tests): the arris loss (m, horizontal and vertical) at `across` on element k.
struct NosingWear { float chip = 0, round = 0, dish = 0, spall = 0; };
NosingWear PorchNosingWear(const PorchSteps& s, int k, float across);
uint32_t PorchAngleMask(const PorchSteps& s);

// A flat roof inside its parapets, in the builder's local frame (before b.xf). Obstacles stand on the membrane and
// shelter snow in their lee or melt it round them; the parapets are obstacles along the four edges.
struct RoofObstacle
{
    float x0, z0, x1, z1;  // plan box (local m)
    float h;               // height above the membrane (m)
    float heat = 0;        // 0..1: warm air leaking out (vent stacks over the flats); melts a ring round it
    float doorU0 = 0, doorU1 = 0;   // a door's span (local x) in the +z face: no apron there, the threshold instead
};
struct RoofSite
{
    float x0, x1, z0, z1;  // membrane rectangle, local
    float y;               // membrane height, local
    float parapetH;        // parapet height above the membrane
    V3 windLocal;          // SCENE_WIND_TO in this frame (unit, y = 0)
    std::vector<RoofObstacle> obstacles;
    struct Walk { float ax, az, bx, bz; };
    std::vector<Walk> walks;   // trodden lines (the exit door to the antennas the technicians tend)
    struct Drain { float x, z; };
    std::vector<Drain> drains; // internal funnels: the membrane dips into a sump round each (RoofSumpDip)
    float cell = 0.5f;     // grid spacing (m): drift and melt gradients live at this scale
    float seed = 0;
};

// The snow causes (roof_shared.h SnowDepthFromCauses inputs) at local plan point (x, z).
struct RoofSnowCauses
{
    float shelter = 0, exposure = 0, melt = 0, wear = 0;   // the combined causes
    float bakedShelter = 0, keep = 1;                      // the room / stack terms the grid carries
    RoofParapet parapet{0, 0};                             // the parapet's, exact (roof_shared.h)
    float relDepth = 0;                                    // RoofRelDepth, what the shader computes
};
RoofSnowCauses RoofCausesAt(const RoofSite& r, float x, float z);

// The drain sump (SP 17.13330.2017 5.1.25: the membrane lowered 15-20 mm within 0.5-1 m of an internal funnel): a
// cosine dish 20 mm deep, 0.75 m in radius. Returns how far below r.y the membrane lies at (x, z); slope (optional)
// gets d(height)/dx, d(height)/dz for the normal.
float RoofSumpDip(const RoofSite& r, float x, float z, float* slopeX = nullptr, float* slopeZ = nullptr);

// Each drain's cast-iron clamping ring and ribbed dome grate, seated in its sump.
void BuildRoofDrains(MeshBuilder& b, const RoofSite& r);

// Emits the membrane (MAT_ROOF) as a restricted quadtree whose vertices carry the smooth snow terms (panelPos = (room /
// stack shelter, keep), panelSize = (parapet height, 1 = baked), windowRect = the roof rect, extra = the local wind,
// uv = roof-local x, z); snow.hlsli adds the parapet's exactly per pixel. Cells split where interpolating the baked
// terms would miss the exact depth; leaves next to a split neighbour are fanned through its hanging middle, so the
// membrane has no T-junctions. Leaves material / seed / flags reset as BuildPorchSteps.
void BuildRoofMembrane(MeshBuilder& b, const RoofSite& r, bool fanHanging = true);   // false: rooftest's mutation

// The quadtree's leaves (roof-local rects), for rooftest's statistics.
struct RoofLeaf { float x0, z0, x1, z1; };
void RoofMembraneLeaves(const RoofSite& r, std::vector<RoofLeaf>& leaves);

// The membrane's built-up detail (block_roof.cpp: laps, repair patches, the parapet's cant, upstand, pressure bar and
// sealant), its MAT_ROOF vertices carrying the same snow terms as the membrane's.
// The lap beads split where a straight run would miss the baked terms (false: rooftest's mutation, plain 1 m runs).
void BuildRoofDetails(MeshBuilder& b, const RoofSite& r, bool splitBeads = true);

// A sheet-metal box whose top carries its own plan for the snow (RoofLedgeRelDepth): panelPos = metres from its corner,
// panelSize = its size, windowRect.xy = the local wind. joinX / joinZ: the sheet butts others at both ends along that
// axis, so those ends are not edges.
void RoofLedgeBox(MeshBuilder& b, V3 p, V3 q, V3 windLocal, bool joinX = false, bool joinZ = false);

// ---- Snow lying on narrow ledges: window sills, loggia rails, entrance canopies (real caps, not the shader's cover).
// Settled depth (m) on a ledge at the foot of a wall, from the roof's causes. facing: 1 the wind blows straight onto the
// wall, -1 straight away from it (the building then takes most of the slanting fall itself). height01: 0 at the ground,
// 1 at the roof (more wind). cover: share of the fall a slab above keeps off. melt: heat through the window. snow:
// [weather] snow. nook: 1 a sill set back in its opening, where drifting snow is caught too, 0 an open ledge.
float LedgeSnowDepth(float facing, float height01, float cover, float melt, float snow, float nook = 0.0f);

struct SnowLedge
{
    V3 back;                      // the ledge's top plane at its left end, against the wall or sash
    V3 right, out;                // unit; along the ledge, and from the wall to the drip edge
    float width = 0, depth = 0;   // along right, along out (m)
    float settled = 0;            // LedgeSnowDepth; the cap's crown is lower where the ledge is too narrow to hold it
    float gap0 = 0, gap1 = 0;     // a span along `right` cleared by an opened sash (none when equal)
    float over = 0;               // how far the crown may bulge past the drip edge, tucked back under itself (m)
    float wander = 0;             // a wide slab: the edges wander this far in, and one or two bites have fallen off (m)
    bool openBack = false;        // a rail: the snow rounds off on both long sides
    bool coarse = false;          // seen across the yard only: 16 triangles
    float seed = 0;
};
// One rounded cap (MAT_SNOW): full height at the wall, thinner toward the drip edge, down to the ledge at every open edge.
// Nothing under 8 mm of crown. Returns its triangles; leaves material / seed / flags as they were.
size_t BuildLedgeCap(MeshBuilder& b, const SnowLedge& l);

} // namespace sw::geo
