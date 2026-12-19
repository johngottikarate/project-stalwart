// car_model.h - parked Soviet cars of the 1970s as real geometry (street track).
//
// One parametric generator builds three real models from their published dimensions (docs/agent-reports/street.md,
// "Parked cars", C1-C9): VAZ-2101, Moskvich-412 and GAZ-24. Each body is lofted from cross-sections along the car
// (stations) with the panel gaps cut into the same closed surface as 4 mm grooves, so the shell stays watertight.
// The glasshouse is lofted from plan loops between the beltline and the roof; its windows are holes with glass,
// rubber or chrome reveals and an inner trim surface, so you see the seats and dash through them.
//
// The car stands on the real ground: every tyre is deflected onto the ground under its own contact point, and the
// body takes the pose of the four contacts (pitch, roll and height from a plane fit, the rest as suspension travel).
//
// Data a car leaves for others (CarBuild): its pose, the four wheels with their contact patches, the named parts with
// mesh ranges and closure, the panel gaps, the height field of its top (snow, cover, a later snow-deposit system) and
// per-vertex paint data (shaders/street_mat.hlsli, car paint):
//   windowRect.rgb/.a  paint albedo / roughness (VF_ALBEDO_OVERRIDE)
//   panelPos.x         rust exposure 0..1 from the geometry: sills, arch lips, door bottoms, lower valances, seams
//   panelPos.y         age 0..1 of this car's paint
//   panelSize.x        panel id (CarPanel; -1 wheels and plates) + 0.9 x road spray 0..1: id = floor(x), spray =
//                      frac(x) / 0.9. The id lets a replaced door differ in shade (and physics detach it); the spray
//                      is the slush thrown by the tyres (car_model.cpp RoadSpray), dried into the grit crust
//   panelSize.y        1 = car body paint (the shader's switch away from the generic painted-metal look)
#pragma once
#include "geometry/mesh_builder.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sw::geo {

enum class CarModelId : int { Vaz2101 = 0, Moskvich412 = 1, Gaz24 = 2, Count = 3 };

// Published figures (metres) and their sources, as cited in docs/agent-reports/street.md.
struct CarReference
{
    const char* name;
    float length, width, height, wheelbase, trackFront, trackRear;
    float tyreRadius;   // free (unloaded) outer radius from the cited tyre size
    float tyreWidth;    // section width
    float rimRadius;    // bead seat radius (13" or 14")
    const char* tyre;   // cited size
};
const CarReference& CarRef(CarModelId m);

enum CarPanel : int
{
    PANEL_BODY = 0, PANEL_BONNET = 1, PANEL_BOOT = 2, PANEL_DOOR_FL = 3, PANEL_DOOR_FR = 4, PANEL_DOOR_RL = 5,
    PANEL_DOOR_RR = 6, PANEL_ROOF = 7
};

enum class CarState : int { Parked = 0, Wreck = 1, Covered = 2, SnowedIn = 3, FlatTyre = 4 };

struct CarParams
{
    CarModelId model = CarModelId::Vaz2101;
    CarState state = CarState::Parked;
    V3 paint{0.4f, 0.1f, 0.08f};   // linear albedo
    float paintRough = 0.35f;
    float age = 0.4f;              // 0 showroom .. 1 rotten
    float seed = 0.5f;             // per-car vertex seed (scan variation, paint), distinct per car
    float snowDepth = 0.03f;       // settled snow on flat tops (m)
    int flatWheel = 0;             // CarState::FlatTyre: 0 front-left, 1 front-right, 2 rear-left, 3 rear-right
    int replacedPanel = -1;        // a panel resprayed in a slightly different shade (-1 none)
    // Clear glass (MAT_GLASS + VF_REAL_INTERIOR: transparent, the seats and dash show through; lamp lenses over their
    // reflectors). Off: dark glossy glazing and pale lenses ([street] car_clear_glass, default 0). Off until geomtest's
    // glass_bitangent rule and layoutcheck's window points (both: every MAT_GLASS is a building window) learn to tell
    // vehicle glass apart; see street.md "Parked cars".
    bool clearGlass = false;
};

struct CarWheel
{
    V3 centre;        // world
    V3 axle;          // world, unit, pointing out of the car
    V3 contact;       // world: centre of the contact patch
    float radius = 0; // free radius
    float deflection = 0;
    float width = 0;
    float groundAtContact = 0;   // ground height under the contact patch centre (from the ground function)
};

struct CarPart
{
    std::string name;
    uint32_t firstVertex = 0, vertexCount = 0, firstIndex = 0, indexCount = 0;
    uint32_t material = 0;
    bool closed = false;   // a watertight shell (cartest: no open edge after welding)
};

struct CarGap { std::string name; float width = 0, depth = 0; float x = 0; };

struct CarBuild
{
    CarModelId model = CarModelId::Vaz2101;
    CarState state = CarState::Parked;
    V3 origin, ax, ay, az;          // body frame: origin at the wheelbase centre on the ground plane, ax forward
    bool hasWheels = true;
    CarWheel wheels[4];             // FL, FR, RL, RR (left = +az)
    std::vector<CarPart> parts;
    std::vector<CarGap> gaps;
    // Measured from the emitted body in the body frame (bumpers and mirrors included in the footprint).
    float length = 0, width = 0, height = 0, wheelbase = 0, trackFront = 0, trackRear = 0;
    float footMinX = 0, footMaxX = 0, footHalfZ = 0;   // plan footprint incl. mirrors (body frame)
    uint32_t firstVertex = 0, vertexCount = 0, firstIndex = 0, indexCount = 0;
    // Top height field (body frame, above the body origin): x0 + i * cell, z0 + j * cell; -1 where nothing.
    float hfX0 = 0, hfZ0 = 0, hfCell = 0;
    int hfNx = 0, hfNz = 0;
    std::vector<float> hfTop;
};

using GroundFn = std::function<float(float, float)>;

// Builds the car with its plan centre at (pos.x, pos.z), heading yawDeg (Frame convention of scenery_life.cpp:
// local +X forward maps to (cos a, 0, -sin a)), standing on ground(x, z). b.xf must be identity.
CarBuild BuildCar(MeshBuilder& b, const CarParams& p, V3 pos, float yawDeg, const GroundFn& ground);

// A spare wheel lying flat on the ground (beside the wreck): tyre, rim and hubcap of the model.
void BuildLooseWheel(MeshBuilder& b, CarModelId model, V3 pos, float yawDeg, float seed, const GroundFn& ground);

} // namespace sw::geo
