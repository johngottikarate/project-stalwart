// interior_plan.h - the modelled hero flat: dimensions and room layout (interior track, private header).
//
// Everything here is derived from data/scene.cfg ([interior] and the block section it names), so the
// generator (interior*.cpp), block_gen.cpp (which panes become VF_REAL_INTERIOR) and tools/interiortest.cpp
// agree on one plan without sharing state. Coordinates are block-local metres (see block_gen.cpp):
// x along the block, y up from the ground, z into the building from the courtyard facade (z = 0).
//
// The flat (researched in docs/agent-reports/interior.md): a two-room flat of a nine-storey 1970s-80s
// large-panel section, occupied into the 2000s. Bay `kitchen_bay` holds the kitchen behind a window
// panel; bay `living_bay` holds the living room behind the loggia. Bearing cross walls sit on the bay
// lines, the hall / bathroom zone lies behind the kitchen partition, and both rooms end at closed doors.
#pragma once
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <string>
#include <utility>
#include <vector>

namespace sw::geo::interior {

struct Box3 { V3 mn, mx; };

// An opening through the room shell (window, balcony door, interior door) as a box spanning the
// wall thickness. Rays leaving a room may only pass through these.
struct Opening
{
    std::string name;
    int room = 0;          // index into FlatPlan::rooms
    Box3 box;              // block-local, from the facade-side joinery to the room-side wall face
    bool glazed = false;   // panes in it must be VF_REAL_INTERIOR
    int wall = 0;          // 0: the room's window wall (z = inner.mn.z), 1: its back wall (z = inner.mx.z)
    float revealFrom = 0;  // z where block_gen's own reveal ends; the room's inner reveal runs from here
    bool floorLevel = false; // a door: no bottom reveal, a threshold instead
};

struct Room
{
    std::string name;      // "kitchen", "living"
    Box3 inner;            // finished interior volume (floor to ceiling, wall face to wall face)
    float windowZ = 0;     // z of the inner face of the external wall (window wall)
};

struct FlatPlan
{
    bool enabled = false;
    std::string block = "block.main";
    int section = 2, floor = 6, kitchenBay = 3, livingBay = 4;
    uint64_t seed = 1984;
    Xform xf;              // block-local -> world
    float facingDegrees = 0;

    // Construction (metres), researched ranges in the report.
    float extWall = 0.32f;        // three-layer external panel, inner face of the window wall
    float bearingWall = 0.14f;    // reinforced-concrete cross wall on each bay line
    float partition = 0.08f;      // gypsum-concrete partition with the doors
    float ceiling = 2.64f;        // finished floor to ceiling
    float kitchenDepth = 2.95f;   // window wall to the hall partition
    float livingDepth = 4.65f;    // inner face behind the loggia to the longitudinal wall
    float livingWidth = 3.46f;    // between cross walls on a 3.6 m step: the room reaches past the loggia bay

    // Facade geometry copied from block_gen.cpp (window panel and loggia cell).
    float panelW = 3.0f, floorH = 2.8f, plinth = 1.2f, loggiaDepth = 1.2f, blockLength = 72.0f;
    float floorY = 0;             // finished floor (block-local y)
    float bayX0K = 0, bayX0L = 0; // left edge (local x) of the kitchen and living bays

    std::vector<Room> rooms;          // 0 kitchen, 1 living
    std::vector<Opening> openings;
};

// Reads [interior] and the block section it names. enabled = false when [interior] flat is missing or 0.
FlatPlan PlanFlat(const Config& cfg);

// Pairs of LayoutBox names (prefix match on the second element too) whose boxes may overlap: one rests
// in, on or through the other by design (a stool tucked under the table, a pipe through the radiator
// bracket). Used by tools/interiortest.cpp.
const std::vector<std::pair<std::string, std::string>>& DeclaredContacts();

// Pattern ids carried in Vertex.seed for the interior materials: seed = (id + 0.5) / kPatternSlots.
// shaders/interior_mat.hlsli decodes them with the same constants.
constexpr float kPatternSlots = 16.0f;
inline float PatternSeed(int id) { return (static_cast<float>(id) + 0.5f) / kPatternSlots; }
enum Pattern : int
{
    // MAT_WALLPAPER
    kPaperPlain = 0, kPaperStripe = 1, kPaperSprig = 2, kPaperDamask = 3,
    // MAT_FLOORING
    kFloorLinoCheck = 0, kFloorLinoPlank = 1, kFloorParquet = 2, kFloorBoards = 3,
    // MAT_FABRIC
    kFabricPlain = 0, kFabricCheck = 1, kFabricCarpet = 2, kFabricFloral = 3, kFabricBoucle = 4,
    // MAT_PLASTIC
    kPlasticPlain = 0, kPlasticOilcloth = 1, kPlasticGrille = 2, kPlasticBookPages = 3,
    // MAT_WOOD
    kWoodVeneer = 0, kWoodPainted = 1, kWoodLacquer = 2,
    // MAT_PLASTER
    kPlasterWhitewash = 0, kPlasterOilPaint = 1,
    // others
    kPatternNone = 0,
};

// MAT_GLASSWARE sub-kinds in windowRect.a (the roughness slot of VF_ALBEDO_OVERRIDE):
//   [0, 0.25)  thin clear or tinted glass (value = roughness)
//   [0.25, 0.5) a coloured liquid or pickles seen through glass (dense, mostly opaque)
//   [0.5, 0.9) sheer net curtain (tulle): lace pattern, lit from both sides
//   [0.9, 1]   opal (milk) glass lampshade: glows with the light inside it (no lamp-shadow occlusion)
constexpr float kGlasswareClear = 0.04f;
constexpr float kGlasswareLiquid = 0.35f;
constexpr float kGlasswareTulle = 0.75f;
constexpr float kGlasswareOpal = 0.95f;
constexpr float kGlasswareTulip = 0.99f;

} // namespace sw::geo::interior
