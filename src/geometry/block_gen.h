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
    // Loggia contents the block generated. Glazing frames sit between glazeD0..glazeD1.
    float glazeD0 = 0, glazeD1 = 0;
    int rackRods = 0;                     // rods at d = 0.25 + 0.2 k, x0..x1, y = rackY, parabolic sag at mid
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

} // namespace sw::geo
