// interior_parts.h - reusable pieces of the modelled flat (interior track, private header):
// room shell, doors, window boards, radiators, curtains, lamps and small household objects.
// All positions are block-local metres; every function emits through Kit (indoor flags, per-object look).
#pragma once
#include "geometry/interior_kit.h"
#include "config.h"

namespace sw::geo::interior {

// Colour from [interior] (linear albedo "r, g, b"), falling back to `def`.
V3 Colour(const Config& cfg, const char* key, V3 def);
Look MakeLook(uint32_t mat, V3 albedo, float rough = 0.0f, int pattern = 0);

struct ShellLooks
{
    Look walls, ceiling, floor, reveal, skirting;
};

// Floor, ceiling and four walls of `room` facing inward, with holes for every opening of that room,
// inner window / door reveals from the facade joinery to the inner wall face, skirting boards.
void BuildShell(Kit& k, const FlatPlan& plan, int room, const ShellLooks& looks);

// Interior windowsill board under a window opening [x0, x1] whose bottom is at yBottom (local),
// running from the frame (zFrame) past the inner wall face (zWall) by `overhang`. Returns the board top y.
float WindowBoard(Kit& k, const std::string& name, float x0, float x1, float yBottom, float zFrame, float zWall,
                  const Look& look);

// Hinged interior door in a wall of thickness [zWall, zWall + thick] (z increasing away from the room
// when `roomSide` = -1, i.e. the room is at smaller z). Leaf closed; lining, architraves on the room side,
// lever handle. hingeX is the hinge jamb.
struct DoorSpec
{
    std::string name;
    float x0, x1;          // opening (structural), x
    float y0, height;      // finished floor and opening height
    float zFace;           // room-side wall face
    float thick;           // wall thickness (away from the room)
    float roomDir;         // -1: the room lies at z < zFace; +1: at z > zFace
    bool hingeAtX1;        // hinge on the x1 jamb
    Look leaf, frame, handle, glass;
    bool glazed = false;   // frosted glass panel in the upper leaf (kitchen doors)
};
void InteriorDoor(Kit& k, const DoorSpec& d);

// Cast-iron sectional radiator (MS-140 type) against the wall plane z = zWall (room at z > zWall),
// centred at xc, bottom at yBottom. Returns its local AABB.
Box3 Radiator(Kit& k, const std::string& name, float xc, float yBottom, float zWall, int sections, const Look& look);

// Pendant ceiling fixture: rose, flex, bakelite fitter, opal glass bell shade (`shade` is MAT_GLASSWARE with
// kGlasswareOpal), bulb (MAT_BULB). Returns the bulb centre.
V3 PendantLamp(Kit& k, const std::string& name, V3 ceilingPoint, float drop, const Look& shade, const Look& flex);

// Three-arm chandelier with glass tulips and bulbs. Returns the light centre.
V3 Chandelier(Kit& k, const std::string& name, V3 ceilingPoint, float drop, const Look& metal, const Look& glass, uint64_t seed);

// Curtain hanging from y = yTop to yBottom along x in [x0, x1], folds around z = zc.
// gather 0 = almost flat, 1 = tightly bunched. fabric: MAT_FABRIC (two-sided) or MAT_GLASSWARE tulle.
void Drape(Kit& k, float x0, float x1, float yTop, float yBottom, float zc, float gather, float foldWidth,
           const Look& look, uint64_t seed);
// Curtain rod with end brackets fixed to the wall z = zWall.
// standoff: rod axis distance from the wall (long curtains clear the radiator and pipes).
// innerStandoff > 0 adds a second, thinner rod on the same brackets for the net curtain (a two-row rod).
void CurtainRod(Kit& k, const std::string& name, float x0, float x1, float y, float zWall, const Look& look,
                float standoff = 0.07f, float innerStandoff = 0.0f);

// Small objects standing on a surface at height y (base centre (x, y, z)).
void Jar(Kit& k, const std::string& name, V3 base, float radius, float height, const Look& glass, const Look& contents,
         const Look& lid, float fill);
void PotPlantAloe(Kit& k, const std::string& name, V3 base, const Look& pot, const Look& soil, const Look& leaf, uint64_t seed);
void PotPlantGeranium(Kit& k, const std::string& name, V3 base, const Look& pot, const Look& soil, const Look& leaf,
                      const Look& flower, uint64_t seed);
void Cup(Kit& k, const std::string& name, V3 base, const Look& look, float yawDeg);
void Teapot(Kit& k, const std::string& name, V3 base, const Look& body, float scale, float yawDeg);

// Four-legged kitchen stool (seat on four legs with stretchers), centre on the floor, rotated about Y.
void Stool(Kit& k, const std::string& name, V3 floorCentre, float seatH, float seat, float yawDeg, const Look& wood,
           const Look& seatTop);

} // namespace sw::geo::interior
