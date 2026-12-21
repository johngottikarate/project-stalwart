// block_gen.h - the precast panel block generator ([block.*] sections).
#pragma once
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <string>
#include <vector>

namespace sw::geo {

// One window / loggia / stairwell cell on a long facade, recorded for the facade-life pass (data only).
// Point in the cell: panelOrigin + right * x + up * y - normal * d (x, y in panel metres, d = depth behind
// the facade plane, positive into the building; up = +Y). All vectors are world space.
struct FacadeSlot
{
    enum Kind : int { kWindow = 0, kLoggia = 1, kStair = 2 };
    int kind = kWindow;
    int wall = 0, column = 0, floor = 0; // wall 0 courtyard (local -Z), 1 back; column = bay index along `right`
    V3 panelOrigin, right, normal;       // panel bottom-left on its facade plane (stair: the tower face)
    float panelW = 0, panelH = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // opening: window glazing / loggia recess above the parapet / landing window
    float frameD = 0;                     // window, stair: front of the frame; loggia: back wall (loggia depth)
    float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0; // loggia: the flat's window in the back wall (interior rect)
    float flatSeed = 0;
    bool glazed = false, lit = false, curtain = false, hero = false;
    bool pvc = false;                     // window: PVC replacement; block_gen left the opening empty, facade_life fits it
    // Loggia contents the block generated. Glazing frames sit between glazeD0..glazeD1.
    float glazeD0 = 0, glazeD1 = 0;
    int rackRods = 0;                     // cords at d = 0.25 + 0.2 k, x0..x1, y = rackY, sagging by rackSag (hung_cloth.h CordPoints)
    float rackY = 0, rackSag = 0;
    bool downPipe = false, crate = false; // pipe at (x1 - 0.1, d = frameD - 0.1); crate x crateX0..+0.5, d frameD-0.6..-0.08
    float crateX0 = 0, crateTop = 0;
    float parapetY = 0, parapetT = 0;     // loggia: parapet top (panel metres) and thickness
};

struct LocalBox { V3 mn, mx; }; // block-local axis-aligned box

struct BlockInfo
{
    std::string name;
    Xform xf;
    float length = 0, depth = 0;
    float roofY = 0, parapetTopY = 0;
    std::vector<float> entranceX; // local x of each stair bay centre (courtyard side)
    // Recorded for the facade-life pass (additive; nothing above depends on them).
    int floors = 0;
    float floorHeight = 0, plinth = 0, panelWidth = 0, loggiaDepth = 0;
    std::vector<FacadeSlot> slots;
    std::vector<LocalBox> solids;  // stair towers, entrance steps/canopies, roof machine rooms, vents, antennas (local)
};

// Generates one block into the builder (sets b.xf), appends lights and markers.
BlockInfo BuildBlock(const Config& cfg, const std::string& section, bool isMain, MeshBuilder& b, SceneGeometry& scene);

// The stair-tower entrance every block builds (StairTower in block_gen.cpp uses exactly these numbers).
// As on a real panel block the entrance floor sits just above the pavement (SNiP 2.08.01-89 1.16: at least
// 0.15 m) while the first floor stands on the 1.2 m plinth of the technical basement, so the doorway cuts
// through the plinth: the band stops at the tower jambs and the door opens from the porch slab.
namespace entrance {
constexpr float kTowerOut = 0.30f;  // tower face in front of the facade plane
constexpr float kHalfWidth = 0.65f; // clear opening 1.3 m (two steel leaves)
constexpr float kSill = 0.45f;      // threshold above local ground (three 0.15 m risers)
constexpr float kHead = 2.55f;      // head of the opening
constexpr float kLeafD = 0.10f;     // door leaf behind the facade plane: the recess is kTowerOut + kLeafD deep
} // namespace entrance

// One entrance doorway in world space, computed from the config alone (no mesh needed). For tests that keep
// the doorway open, porch and camera code, and anything that needs to walk a person or a body through it.
struct EntranceFrame
{
    std::string block;           // config section, e.g. "block.main"
    int section = 0;             // entrance_<section> on the main block
    bool streetPorch = false;    // the street track builds this porch ([block.*] street_porch)
    V3 sill;                     // centre of the threshold on the tower face plane (world)
    V3 right, out;               // along the facade as seen from outside, outward normal (world, unit)
    float halfWidth = 0, sillY = 0, headY = 0; // opening, heights relative to the block origin
    float recess = 0;            // tower face to the door leaf
    float jamb = 0;              // tower side faces at +-jamb along `right` from the doorway centre
    float plinth = 0;            // plinth height of this block
};
std::vector<EntranceFrame> EntranceFrames(const Config& cfg);

} // namespace sw::geo
