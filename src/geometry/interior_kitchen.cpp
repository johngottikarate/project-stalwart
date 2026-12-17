// interior_kitchen.cpp - the hero kitchen (rooms[0]), modelled piece by piece.
//
// Plan (block-local, x along the facade, z into the building; see docs/agent-reports/interior.md):
//   window wall z = z0 (courtyard), hall partition z = z1 with the door near the living-room wall.
//   Work wall x = x0 (the stair side), from the window: gas riser and meter, stove, base cabinet,
//   sink unit with drainboard, pedal bin, refrigerator; wall cupboards above the counter.
//   Opposite wall x = x1: the table with an oilcloth, two stools at it and one tucked under it;
//   wall clock and the radio-point speaker above. Radiator under the window, heating riser in the
//   corner. Pendant lamp over the middle of the room.
#include "geometry/interior_rooms.h"
#include <cmath>

namespace sw::geo::interior {

namespace {
// Built-in kitchen furniture (GOST-era sizes, see report): counter 850 mm, carcass 560 + 18 mm fronts.
constexpr float kCounterH = 0.85f;
constexpr float kWorktopT = 0.03f;
constexpr float kBaseFront = 0.60f;        // wall to the cabinet fronts
constexpr float kWorktopNose = 0.02f;      // worktop overhang past the fronts
constexpr float kCarcassWallGap = 0.02f;
constexpr float kFrontT = 0.018f;
constexpr float kGap = 0.003f;             // between fronts
constexpr float kPlinthH = 0.08f, kPlinthSetback = 0.05f;
constexpr float kDrawerH = 0.13f;
constexpr float kTileT = 0.006f;           // 150 mm glazed tiles on adhesive
constexpr float kTileTopOverStove = 1.60f;
constexpr float kCupDepth = 0.30f, kCupH = 0.70f, kCupAboveCounter = 0.55f;

// Appliances
constexpr float kStoveW = 0.50f, kStoveD = 0.53f, kStoveH = 0.85f, kStoveWallGap = 0.07f; // gas pipe behind
constexpr float kFridgeW = 0.60f, kFridgeH = 1.45f, kFridgeWallGap = 0.03f, kFridgeBody = 0.555f, kFridgeDoorT = 0.04f;

// Table and seats (GOST 13025.3: table top to seat 290-310 mm)
constexpr float kTableH = 0.75f, kTableDepth = 0.60f, kTableLen = 1.00f;
constexpr float kStoolH = 0.45f, kStoolSeat = 0.34f;

// Services
constexpr float kGasRiserR = 0.017f, kGasPipeR = 0.0135f, kHeatPipeR = 0.0135f;
constexpr int kRadiatorSections = 8;
constexpr float kRadiatorBottom = 0.12f;
constexpr float kLampDrop = 0.46f;         // ceiling to bulb centre
constexpr float kSillItemsFromWall = 0.03f; // sill objects stand this far out from the room face of the wall
constexpr float kPullOutDepth = 0.60f;     // free floor behind a seat to pull it out and sit (R-21)
constexpr float kPullOutWidth = 0.65f;     // along the table: the seat plus elbow room

// Layout along the work wall (metres from the window wall z0)
constexpr float kRiserZ = 0.06f;
constexpr float kStoveZ0 = 0.20f;          // clear of the radiator: the oven door opens flat over the floor
constexpr float kCab1Len = 0.50f, kSinkLen = 0.80f, kBinGap = 0.25f;
} // namespace

RoomResult BuildKitchen(Kit& k, const FlatPlan& plan, const Config& cfg)
{
    const Room& R = plan.rooms[0];
    const float x0 = R.inner.mn.x, x1 = R.inner.mx.x, z0 = R.inner.mn.z, z1 = R.inner.mx.z;
    const float F = R.inner.mn.y, C = R.inner.mx.y;
    const float xm = 0.5f * (x0 + x1);
    const Opening& win = plan.openings[0];
    const uint64_t seed = HashU(plan.seed, 1);
    const float baseCell = k.CellSize();

    // ---- looks (colours from [interior], linear albedo)
    const Look paper = MakeLook(MAT_WALLPAPER, Colour(cfg, "kitchen_wallpaper", {0.58f, 0.56f, 0.45f}), 0, kPaperSprig);
    const Look ceiling = MakeLook(MAT_PLASTER, Colour(cfg, "ceiling", {0.74f, 0.73f, 0.69f}), 0, kPlasterWhitewash);
    const Look floor = MakeLook(MAT_FLOORING, Colour(cfg, "kitchen_floor", {0.30f, 0.19f, 0.11f}), 0, kFloorLinoCheck);
    const Look reveal = MakeLook(MAT_PLASTER, Colour(cfg, "reveal", {0.70f, 0.70f, 0.66f}), 0, kPlasterOilPaint);
    const Look skirting = MakeLook(MAT_WOOD, Colour(cfg, "skirting", {0.22f, 0.12f, 0.06f}), 0.4f, kWoodPainted);
    const Look tile = MakeLook(MAT_TILE, Colour(cfg, "kitchen_tile", {0.70f, 0.72f, 0.68f}));
    const Look units = MakeLook(MAT_WOOD, Colour(cfg, "kitchen_units", {0.66f, 0.62f, 0.50f}), 0.35f, kWoodPainted);
    const Look carcass = MakeLook(MAT_WOOD, Colour(cfg, "kitchen_units", {0.66f, 0.62f, 0.50f}) * 0.85f, 0.6f, kWoodPainted);
    const Look worktop = MakeLook(MAT_PLASTIC, Colour(cfg, "kitchen_worktop", {0.40f, 0.38f, 0.34f}), 0.4f, kPlasticPlain);
    const Look alu = MakeLook(MAT_METAL, {0.80f, 0.80f, 0.78f}, 0.35f);
    const Look steel = MakeLook(MAT_METAL, {0.70f, 0.70f, 0.68f}, 0.3f);
    const Look darkMetal = MakeLook(MAT_METAL, {0.10f, 0.10f, 0.10f}, 0.5f);
    const Look stoveE = MakeLook(MAT_ENAMEL, Colour(cfg, "stove_enamel", {0.78f, 0.77f, 0.72f}));
    const Look blackE = MakeLook(MAT_ENAMEL, {0.04f, 0.04f, 0.04f}, 0.3f);
    const Look fridgeE = MakeLook(MAT_ENAMEL, Colour(cfg, "fridge_enamel", {0.80f, 0.80f, 0.78f}));
    const Look bakelite = MakeLook(MAT_PLASTIC, {0.05f, 0.04f, 0.035f}, 0.3f);
    const Look ovenGlass = MakeLook(MAT_PLASTIC, {0.02f, 0.02f, 0.02f}, 0.08f);
    const Look grille = MakeLook(MAT_PLASTIC, {0.55f, 0.53f, 0.48f}, 0.5f, kPlasticGrille);
    const Look radPaint = MakeLook(MAT_ENAMEL, Colour(cfg, "radiator", {0.70f, 0.70f, 0.66f}), 0.45f);
    const Look gasPaint = MakeLook(MAT_ENAMEL, {0.62f, 0.50f, 0.12f}, 0.4f);   // gas pipes are painted yellow
    const Look meterBody = MakeLook(MAT_PLASTIC, {0.45f, 0.46f, 0.45f}, 0.4f);
    const Look tableWood = MakeLook(MAT_WOOD, {0.34f, 0.21f, 0.11f}, 0.45f, kWoodVeneer);
    const Look oilcloth = MakeLook(MAT_PLASTIC, Colour(cfg, "oilcloth", {0.55f, 0.16f, 0.12f}), 0.3f, kPlasticOilcloth);
    const Look stoolWood = MakeLook(MAT_WOOD, Colour(cfg, "stool", {0.36f, 0.24f, 0.13f}), 0.5f, kWoodVeneer);
    const Look stoolTop = MakeLook(MAT_WOOD, Colour(cfg, "stool_top", {0.25f, 0.30f, 0.22f}), 0.4f, kWoodPainted);
    const Look porcelain = MakeLook(MAT_ENAMEL, {0.80f, 0.79f, 0.75f}, 0.15f);
    const Look kettleE = MakeLook(MAT_ENAMEL, Colour(cfg, "kettle", {0.50f, 0.12f, 0.08f}), 0.2f);
    const Look curtain = MakeLook(MAT_FABRIC, Colour(cfg, "kitchen_curtain", {0.56f, 0.40f, 0.16f}), 0, kFabricFloral);
    const Look tulle = MakeLook(MAT_GLASSWARE, Colour(cfg, "tulle", {0.80f, 0.80f, 0.77f}), kGlasswareTulle);
    const Look rod = MakeLook(MAT_WOOD, {0.30f, 0.18f, 0.09f}, 0.4f, kWoodVeneer);
    const Look board = MakeLook(MAT_WOOD, Colour(cfg, "window_board", {0.72f, 0.71f, 0.67f}), 0.35f, kWoodPainted);
    const Look glass = MakeLook(MAT_GLASSWARE, {0.86f, 0.92f, 0.88f}, kGlasswareClear);
    const Look pickles = MakeLook(MAT_GLASSWARE, {0.28f, 0.33f, 0.10f}, kGlasswareLiquid);
    const Look compote = MakeLook(MAT_GLASSWARE, {0.45f, 0.06f, 0.07f}, kGlasswareLiquid);
    const Look tin = MakeLook(MAT_METAL, {0.75f, 0.72f, 0.60f}, 0.3f);
    const Look clay = MakeLook(MAT_PLASTER, {0.42f, 0.17f, 0.08f}, 0.85f, kPlasterWhitewash);
    const Look soil = MakeLook(MAT_PLASTER, {0.07f, 0.05f, 0.035f}, 1.0f, kPlasterWhitewash);
    const Look aloe = MakeLook(MAT_PLASTIC, {0.13f, 0.20f, 0.09f}, 0.5f);
    const Look leaf = MakeLook(MAT_FABRIC, {0.07f, 0.17f, 0.05f}, 0.7f, kFabricPlain);
    const Look bloom = MakeLook(MAT_FABRIC, {0.55f, 0.04f, 0.05f}, 0.7f, kFabricPlain);
    const Look lampShade = MakeLook(MAT_GLASSWARE, Colour(cfg, "kitchen_shade", {0.86f, 0.84f, 0.78f}), kGlasswareOpal);
    const Look doorPaint = MakeLook(MAT_WOOD, Colour(cfg, "door_paint", {0.74f, 0.73f, 0.68f}), 0.4f, kWoodPainted);
    const Look frosted = MakeLook(MAT_PLASTIC, {0.62f, 0.64f, 0.62f}, 0.25f, kPlasticPlain);

    // ---- shell
    BuildShell(k, plan, 0, {paper, ceiling, floor, reveal, skirting});
    {
        const Opening& d = plan.openings[1];
        DoorSpec ds;
        ds.name = "kitchen_door";
        ds.x0 = d.box.mn.x;
        ds.x1 = d.box.mx.x;
        ds.y0 = F;
        ds.height = d.box.mx.y - F;
        ds.zFace = z1;
        ds.thick = plan.partition;
        ds.roomDir = -1;
        ds.hingeAtX1 = true;
        ds.leaf = doorPaint;
        ds.frame = doorPaint;
        ds.handle = alu;
        ds.glass = frosted;
        ds.glazed = true;
        InteriorDoor(k, ds);
        // swing of the 0.70 m leaf into the kitchen about the x1 jamb
        const float leafW = ds.x1 - ds.x0 - 0.06f;
        k.Clearance("kitchen_door_swing", {ds.x1 - 0.03f - leafW, F + 0.02f, z1 - leafW}, {ds.x1 - 0.03f, F + 2.0f, z1 - 0.06f});
    }

    // Glazed tiles behind the counter, and higher behind the stove.
    const float zStove0 = z0 + kStoveZ0, zStove1 = zStove0 + kStoveW;
    const float zCab0 = zStove1 + 0.01f, zCab1 = zCab0 + kCab1Len, zSink1 = zCab1 + kSinkLen;
    k.Use(tile);
    k.UvAt({x0, F + kCounterH - kWorktopT, z0});
    k.Box({x0, F + kCounterH - kWorktopT, z0}, {x0 + kTileT, F + kCounterH + kCupAboveCounter, zSink1 + 0.03f}, F_NX | F_NZ);
    k.Box({x0, F + kCounterH + kCupAboveCounter, z0}, {x0 + kTileT, F + kTileTopOverStove, zCab0});

    // ---- window: board, radiator, heating
    const float boardTop =
        WindowBoard(k, "kitchen_window_board", win.box.mn.x, win.box.mx.x, win.box.mn.y, win.revealFrom - 0.03f, z0, board);
    const Box3 rad = Radiator(k, "kitchen_radiator", 0.5f * (win.box.mn.x + win.box.mx.x), F + kRadiatorBottom, z0,
                              kRadiatorSections, radPaint);
    {
        const float rx = x1 - 0.06f, rz = z0 + 0.07f, hz = 0.5f * (rad.mn.z + rad.mx.z);
        k.Begin("kitchen_heating_pipes", "fixture");
        k.Use(radPaint);
        k.Tube({{rx, F, rz}, {rx, C, rz}}, kHeatPipeR, 8);
        for (float y : {rad.mn.y + 0.045f, rad.mx.y - 0.045f})
            k.Tube({{rx, y, rz}, {rx - 0.04f, y, hz}, {rad.mx.x - 0.01f, y, hz}}, kHeatPipeR, 8);
        k.End();
    }

    // ---- gas: riser in the window corner, meter on the window wall, branch and hose to the stove
    {
        const float gx = x0 + 0.045f, gz = z0 + kRiserZ;
        k.Begin("kitchen_gas_pipes", "fixture");
        k.Use(gasPaint);
        k.Tube({{gx, F, gz}, {gx, C, gz}}, kGasRiserR, 10);
        for (float y : {F + 1.50f, F + 1.62f}) k.Tube({{gx, y, gz}, {x0 + 0.09f, y, gz}}, kGasPipeR, 8);
        const float by = F + 1.0f, bz = zStove0 + 0.16f;
        k.Tube({{gx, by, gz}, {gx, by, bz}, {gx, F + 0.62f, bz}}, kGasPipeR, 8);
        // quarter-turn valve with a yellow lever
        k.Box({gx - 0.02f, by - 0.02f, bz - 0.10f}, {gx + 0.02f, by + 0.02f, bz - 0.05f});
        k.Use(MakeLook(MAT_PLASTIC, {0.70f, 0.55f, 0.05f}, 0.4f));
        k.Box({gx + 0.02f, by - 0.008f, bz - 0.085f}, {gx + 0.09f, by + 0.008f, bz - 0.065f});
        // rubber hose into the stove's back
        k.Use(bakelite);
        k.Tube({{gx, F + 0.62f, bz}, {gx + 0.01f, F + 0.58f, bz + 0.03f}, {x0 + kStoveWallGap, F + 0.56f, bz + 0.05f}}, 0.009f, 8);
        k.End();
        k.Begin("kitchen_gas_meter", "fixture");
        k.Use(meterBody);
        const float mx0 = x0 + 0.09f, mx1 = mx0 + 0.21f;
        k.Box({mx0, F + 1.44f, z0}, {mx1, F + 1.68f, z0 + 0.14f}, F_NZ);
        k.Use(ovenGlass);
        k.Box({mx0 + 0.05f, F + 1.57f, z0 + 0.14f}, {mx1 - 0.05f, F + 1.62f, z0 + 0.143f}, F_NZ);
        k.End();
    }

    // ---- stove (four burners, oven with a window, control knobs)
    {
        const float sx0 = x0 + kStoveWallGap, sx1 = sx0 + kStoveD;
        k.Begin("kitchen_stove", "appliance");
        k.Use(stoveE);
        k.UvAt({sx0, F, zStove0});
        k.Box({sx0, F + 0.02f, zStove0}, {sx1, F + kStoveH, zStove1});
        k.Use(darkMetal);
        for (int i = 0; i < 4; ++i)
            k.Box({sx0 + 0.03f + (i & 1) * (kStoveD - 0.09f), F, zStove0 + 0.03f + (i >> 1) * (kStoveW - 0.09f)},
                  {sx0 + 0.06f + (i & 1) * (kStoveD - 0.09f), F + 0.02f, zStove0 + 0.06f + (i >> 1) * (kStoveW - 0.09f)}, F_PY);
        k.Use(stoveE);
        k.Box({sx0, F + kStoveH, zStove0}, {sx0 + 0.03f, F + kStoveH + 0.09f, zStove1});   // back rail
        // burners with pan supports
        for (int i = 0; i < 4; ++i)
        {
            const V3 c{sx0 + 0.16f + (i & 1) * 0.24f, F + kStoveH, zStove0 + 0.125f + (i >> 1) * 0.25f};
            k.Use(alu);
            k.Lathe(c, {{0.045f, 0}, {0.042f, 0.012f}, {0.0f, 0.012f}}, 16);
            k.Use(blackE);
            k.Lathe(c + V3{0, 0.012f, 0}, {{0.032f, 0}, {0.03f, 0.008f}, {0, 0.009f}}, 16);
            for (int f = 0; f < 4; ++f)
            {
                const float a = kPi * 0.25f + kPi * 0.5f * static_cast<float>(f);
                const V3 d{std::cos(a), 0, std::sin(a)};
                k.OBox(c + d * 0.065f + V3{0, 0.012f, 0}, d, {0, 1, 0}, Cross(d, {0, 1, 0}), {0.04f, 0.012f, 0.004f});
            }
        }
        // control strip, knobs, oven door with window and handle, utensil drawer
        k.Use(stoveE);
        k.Box({sx1, F + 0.13f, zStove0 + 0.012f}, {sx1 + 0.02f, F + 0.66f, zStove1 - 0.012f}, F_NX);
        k.Use(ovenGlass);
        k.Box({sx1 + 0.02f, F + 0.32f, zStove0 + 0.09f}, {sx1 + 0.022f, F + 0.56f, zStove1 - 0.09f}, F_NX);
        k.Use(steel);
        k.Tube({{sx1 + 0.02f, F + 0.62f, zStove0 + 0.06f}, {sx1 + 0.045f, F + 0.62f, zStove0 + 0.06f},
                {sx1 + 0.045f, F + 0.62f, zStove1 - 0.06f}, {sx1 + 0.02f, F + 0.62f, zStove1 - 0.06f}},
               0.007f, 8);
        k.Use(stoveE);
        k.Box({sx1, F + 0.035f, zStove0 + 0.012f}, {sx1 + 0.015f, F + 0.12f, zStove1 - 0.012f}, F_NX);
        k.Use(bakelite);
        for (int i = 0; i < 5; ++i)
            k.Lathe({sx1, F + 0.76f, zStove0 + 0.07f + 0.09f * static_cast<float>(i)}, {1, 0, 0}, {0, 1, 0},
                    {{0.018f, 0}, {0.018f, 0.018f}, {0.012f, 0.026f}, {0, 0.026f}}, 10);
        k.End();
        k.Clearance("kitchen_oven_swing", {sx1 + 0.06f, F + 0.13f, zStove0 + 0.02f}, {sx1 + 0.53f, F + 0.60f, zStove1 - 0.02f});
        // enamel kettle on a back burner
        const V3 kc{sx0 + 0.16f, F + kStoveH + 0.024f, zStove0 + 0.375f};
        k.Begin("kitchen_kettle", "furniture");
        k.Use(kettleE);
        k.Lathe(kc, {{0, 0}, {0.085f, 0}, {0.09f, 0.03f}, {0.085f, 0.10f}, {0.055f, 0.15f}, {0.045f, 0.155f}, {0.045f, 0.16f},
                     {0.012f, 0.17f}, {0.012f, 0.18f}, {0, 0.182f}},
                20);
        k.Tube({kc + V3{0.07f, 0.06f, 0}, kc + V3{0.12f, 0.11f, 0}, kc + V3{0.14f, 0.15f, 0}}, 0.01f, 8);
        k.Use(bakelite);
        k.Tube({kc + V3{0, 0.145f, -0.046f}, kc + V3{0, 0.24f, -0.03f}, kc + V3{0, 0.24f, 0.03f}, kc + V3{0, 0.145f, 0.046f}}, 0.008f,
               8);
        k.End();
    }

    // ---- base cabinet, sink unit (built-in, carcass + fronts), worktop with an aluminium edge
    // The carcass stands off the wall and its plinth sections are separately closed.
    auto carcassBox = [&](float za, float zb, float topY) {
        k.Use(carcass);
        k.Box({x0 + kCarcassWallGap, F + kPlinthH, za}, {x0 + kBaseFront - kFrontT, topY, zb});
        k.Box({x0 + kCarcassWallGap, F, za + 0.016f}, {x0 + kBaseFront - kPlinthSetback, F + kPlinthH, zb - 0.016f});
        k.Box({x0 + kCarcassWallGap, F, za}, {x0 + kBaseFront - kFrontT, F + kPlinthH, za + 0.016f});
        k.Box({x0 + kCarcassWallGap, F, zb - 0.016f}, {x0 + kBaseFront - kFrontT, F + kPlinthH, zb});
    };
    auto front = [&](float za, float zb, float ya, float yb, bool knobTop) {
        k.Use(units);
        k.Box({x0 + kBaseFront - kFrontT, ya + kGap, za + kGap}, {x0 + kBaseFront, yb - kGap, zb - kGap});
        k.Use(alu);
        const float hy = knobTop ? yb - 0.06f : 0.5f * (ya + yb);
        const float hz = 0.5f * (za + zb);
        k.Tube({{x0 + kBaseFront, hy, hz - 0.05f}, {x0 + kBaseFront + 0.025f, hy, hz - 0.05f}, {x0 + kBaseFront + 0.025f, hy, hz + 0.05f},
                {x0 + kBaseFront, hy, hz + 0.05f}},
               0.005f, 6);
    };
    const float counterTop = F + kCounterH, carcassTop = counterTop - kWorktopT;
    k.Begin("kitchen_base_cabinet", "furniture");
    carcassBox(zCab0, zCab1, carcassTop);
    front(zCab0, zCab1, carcassTop - kDrawerH, carcassTop, false);
    front(zCab0, zCab1, F + kPlinthH, carcassTop - kDrawerH, true);
    k.Use(worktop);
    k.UvAt({x0, counterTop, zCab0});
    k.Box({x0 + kTileT, carcassTop, zCab0}, {x0 + kBaseFront + kWorktopNose, counterTop, zCab1});
    k.Use(alu);
    k.Box({x0 + kBaseFront + kWorktopNose, carcassTop - 0.002f, zCab0}, {x0 + kBaseFront + kWorktopNose + 0.003f, counterTop + 0.002f, zCab1});
    k.End();
    k.Clearance("kitchen_drawer_pull", {x0 + kBaseFront + 0.04f, carcassTop - kDrawerH, zCab0 + 0.02f},
                {x0 + kBaseFront + 0.50f, carcassTop - 0.01f, zCab1 - 0.02f});

    // sink unit: carcass below the bowl, a pressed stainless sink-top with a ribbed drainboard
    const float bowlD = 0.16f, bx0 = x0 + 0.12f, bx1 = x0 + 0.50f, bz0 = zSink1 - 0.42f, bz1 = zSink1 - 0.06f;
    k.Begin("kitchen_sink_unit", "furniture");
    carcassBox(zCab1, zSink1, counterTop - bowlD - 0.03f);
    k.Use(carcass);
    k.Box({x0 + kCarcassWallGap, counterTop - bowlD - 0.03f, zCab1}, {x0 + kBaseFront - kFrontT, counterTop - 0.02f, zCab1 + 0.016f});
    k.Box({x0 + kCarcassWallGap, counterTop - bowlD - 0.03f, zSink1 - 0.016f}, {x0 + kBaseFront - kFrontT, counterTop - 0.02f, zSink1});
    const float zMid = 0.5f * (zCab1 + zSink1);
    front(zCab1, zMid, F + kPlinthH, counterTop - 0.02f, true);
    front(zMid, zSink1, F + kPlinthH, counterTop - 0.02f, true);
    k.Use(steel);
    const float st = counterTop - 0.02f;
    const float sx0 = x0 + kTileT, sx1 = x0 + kBaseFront + kWorktopNose;
    k.Box({sx0, st, zCab1}, {sx1, counterTop, bz0}, 0);
    k.Box({sx0, st, bz1}, {sx1, counterTop, zSink1}, 0);
    k.Box({sx0, st, bz0}, {bx0, counterTop, bz1});
    k.Box({bx1, st, bz0}, {sx1, counterTop, bz1});
    // bowl lining (faces inward), drain
    const float bb = counterTop - bowlD;
    constexpr float bowlGauge = 0.002f;
    k.Box({bx0 - bowlGauge, bb - bowlGauge, bz0 - bowlGauge}, {bx1 + bowlGauge, bb, bz1 + bowlGauge});
    k.Box({bx0 - bowlGauge, bb, bz0 - bowlGauge}, {bx0, st, bz1 + bowlGauge});
    k.Box({bx1, bb, bz0 - bowlGauge}, {bx1 + bowlGauge, st, bz1 + bowlGauge});
    k.Box({bx0, bb, bz0 - bowlGauge}, {bx1, st, bz0});
    k.Box({bx0, bb, bz1}, {bx1, st, bz1 + bowlGauge});
    k.Use(darkMetal);
    k.Lathe({0.5f * (bx0 + bx1), bb, 0.5f * (bz0 + bz1)}, {{0.035f, 0}, {0.035f, 0.002f}, {0, 0.002f}}, 16);
    // drainboard ribs
    k.Use(steel);
    for (int i = 0; i < 7; ++i)
    {
        const float rz = zCab1 + 0.06f + 0.045f * static_cast<float>(i);
        if (rz + 0.01f > bz0 - 0.02f) break;
        k.Box({x0 + 0.10f, counterTop, rz}, {x0 + 0.52f, counterTop + 0.004f, rz + 0.008f}, F_NY);
    }
    k.End();
    // wall-mounted mixer tap over the bowl
    {
        const float tz = 0.5f * (bz0 + bz1), ty = counterTop + 0.20f, tx = x0 + kTileT + 0.045f;
        k.Begin("kitchen_tap", "fixture");
        k.Use(steel);
        k.Tube({{tx, ty, tz - 0.09f}, {tx, ty, tz + 0.09f}}, 0.013f, 10);
        for (float s : {-1.0f, 1.0f})
        {
            k.Tube({{x0 + kTileT, ty, tz + s * 0.09f}, {tx, ty, tz + s * 0.09f}}, 0.011f, 8);
            k.Lathe({tx, ty + 0.01f, tz + s * 0.07f}, {{0, 0}, {0.012f, 0}, {0.012f, 0.045f}, {0, 0.045f}}, 10);
            k.OBox({tx, ty + 0.06f, tz + s * 0.07f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.03f, 0.005f, 0.005f});
            k.OBox({tx, ty + 0.06f, tz + s * 0.07f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.005f, 0.005f, 0.03f});
        }
        k.Tube({{tx, ty, tz}, {tx + 0.06f, ty - 0.005f, tz}, {tx + 0.17f, ty - 0.03f, tz}, {tx + 0.19f, ty - 0.07f, tz}}, 0.009f, 8);
        k.End();
    }

    // pedal bin in the gap, refrigerator in the corner by the door
    {
        const V3 bc{x0 + 0.30f, F, zSink1 + 0.5f * kBinGap};
        k.Begin("kitchen_bin", "furniture");
        k.Use(MakeLook(MAT_ENAMEL, {0.30f, 0.42f, 0.40f}, 0.3f));
        k.Lathe(bc, {{0, 0}, {0.095f, 0}, {0.105f, 0.30f}, {0.11f, 0.31f}, {0.07f, 0.33f}, {0, 0.335f}}, 20);
        k.End();
    }
    const float zF0 = zSink1 + kBinGap, zF1 = zF0 + kFridgeW;
    {
        const float fx0 = x0 + kFridgeWallGap, fxb = fx0 + kFridgeBody, fxd = fxb + 0.004f + kFridgeDoorT;
        k.Begin("kitchen_fridge", "appliance");
        k.Use(fridgeE);
        k.UvAt({fx0, F, zF0});
        k.Box({fx0, F + 0.025f, zF0}, {fxb, F + kFridgeH, zF1});
        k.Box({fxb, F + 0.07f, zF0 + 0.004f}, {fxd, F + kFridgeH - 0.03f, zF1 - 0.004f});
        k.Use(darkMetal);
        for (int i = 0; i < 4; ++i)
            k.Box({fx0 + 0.04f + (i & 1) * (kFridgeBody - 0.1f), F, zF0 + 0.04f + (i >> 1) * (kFridgeW - 0.1f)},
                  {fx0 + 0.06f + (i & 1) * (kFridgeBody - 0.1f), F + 0.025f, zF0 + 0.06f + (i >> 1) * (kFridgeW - 0.1f)}, F_PY);
        k.Use(grille);
        k.Box({fxb, F + 0.03f, zF0 + 0.03f}, {fxb + 0.02f, F + 0.065f, zF1 - 0.03f}, F_NX);
        // chrome lever handle on the opening edge (hinges on the partition side)
        k.Use(steel);
        const float hz = zF0 + 0.05f;
        k.Tube({{fxd, F + 1.02f, hz}, {fxd + 0.03f, F + 1.04f, hz}, {fxd + 0.03f, F + 1.20f, hz}, {fxd, F + 1.22f, hz}}, 0.008f, 8);
        k.Box({fxd, F + kFridgeH - 0.10f, zF0 + 0.22f}, {fxd + 0.002f, F + kFridgeH - 0.07f, zF0 + 0.38f}, F_NX); // badge
        k.End();
        k.Clearance("kitchen_fridge_swing", {fxd + 0.045f, F + 0.08f, zF0 + 0.02f}, {fxd + kFridgeW - 0.02f, F + kFridgeH - 0.04f, zF1 - 0.02f});
        // crocheted napkin and a transistor radio on top
        k.Begin("kitchen_fridge_top", "furniture");
        k.Use(MakeLook(MAT_FABRIC, {0.78f, 0.76f, 0.70f}, 0, kFabricPlain));
        k.Box({fx0 + 0.08f, F + kFridgeH, zF0 + 0.08f}, {fx0 + 0.46f, F + kFridgeH + 0.003f, zF1 - 0.08f});
        k.Use(MakeLook(MAT_PLASTIC, {0.30f, 0.08f, 0.06f}, 0.35f));
        k.Box({fx0 + 0.16f, F + kFridgeH + 0.003f, zF0 + 0.17f}, {fx0 + 0.24f, F + kFridgeH + 0.163f, zF0 + 0.43f});
        k.Use(grille);
        k.Box({fx0 + 0.24f, F + kFridgeH + 0.03f, zF0 + 0.20f}, {fx0 + 0.242f, F + kFridgeH + 0.13f, zF0 + 0.33f}, F_NX);
        k.End();
    }

    // wall cupboards over the counter and the sink (the one over the sink drains the dishes)
    {
        const float yb = counterTop + kCupAboveCounter, yt = yb + kCupH;
        k.Begin("kitchen_wall_cupboards", "furniture");
        for (int c = 0; c < 2; ++c)
        {
            const float za = c == 0 ? zCab0 : zCab1, zb = c == 0 ? zCab1 : zSink1;
            k.Use(carcass);
            k.Box({x0, yb, za}, {x0 + kCupDepth - kFrontT, yt, zb});
            const float zm = 0.5f * (za + zb);
            for (int d = 0; d < 2; ++d)
            {
                const float da = d == 0 ? za : zm, db = d == 0 ? zm : zb;
                k.Use(units);
                k.Box({x0 + kCupDepth - kFrontT, yb + kGap, da + kGap}, {x0 + kCupDepth, yt - kGap, db - kGap}, F_NX);
                k.Use(alu);
                const float hz = d == 0 ? db - 0.04f : da + 0.04f;
                k.Lathe({x0 + kCupDepth, yb + 0.07f, hz}, {1, 0, 0}, {0, 1, 0}, {{0.006f, 0}, {0.006f, 0.015f}, {0.012f, 0.02f}, {0, 0.025f}},
                        8);
            }
        }
        k.End();
    }

    // bread bin on the counter
    k.Begin("kitchen_bread_bin", "furniture");
    k.Use(MakeLook(MAT_PLASTIC, {0.62f, 0.50f, 0.25f}, 0.35f));
    k.Box({x0 + 0.08f, counterTop, zCab0 + 0.06f}, {x0 + 0.34f, counterTop + 0.17f, zCab0 + 0.42f});
    k.Use(bakelite);
    k.Box({x0 + 0.34f, counterTop + 0.11f, zCab0 + 0.20f}, {x0 + 0.355f, counterTop + 0.125f, zCab0 + 0.28f}, F_NX);
    k.End();

    // ---- table against the opposite wall, oilcloth, three stools
    const float tx0 = x1 - kTableDepth, tz0 = z0 + 0.63f, tz1 = tz0 + kTableLen, tTop = F + kTableH;
    {
        k.Begin("kitchen_table", "furniture");
        k.Use(tableWood);
        k.UvAt({tx0, tTop, tz0});
        k.Box({tx0, tTop - 0.025f, tz0}, {x1 - 0.004f, tTop, tz1});
        const float li = 0.03f, lt = 0.045f;
        for (int i = 0; i < 4; ++i)
        {
            const float lx = (i & 1) ? x1 - 0.004f - li - lt : tx0 + li, lz = (i & 2) ? tz1 - li - lt : tz0 + li;
            k.Box({lx, F, lz}, {lx + lt, tTop - 0.025f, lz + lt}, F_PY);
        }
        const float ai = li + lt;
        k.Box({tx0 + li + 0.005f, tTop - 0.105f, tz0 + ai}, {tx0 + li + 0.023f, tTop - 0.025f, tz1 - ai}, F_PY);
        k.Box({tx0 + ai, tTop - 0.105f, tz0 + li + 0.005f}, {x1 - 0.004f - ai, tTop - 0.025f, tz0 + li + 0.023f}, F_PY);
        k.Box({tx0 + ai, tTop - 0.105f, tz1 - li - 0.023f}, {x1 - 0.004f - ai, tTop - 0.025f, tz1 - li - 0.005f}, F_PY);
        // drawer front and knob on the room side
        k.Box({tx0 + li - 0.002f, tTop - 0.10f, tz0 + 0.30f}, {tx0 + li + 0.005f, tTop - 0.03f, tz1 - 0.30f}, F_PX);
        k.Use(bakelite);
        k.Lathe({tx0 + li - 0.002f, tTop - 0.065f, 0.5f * (tz0 + tz1)}, {-1, 0, 0}, {0, 1, 0}, {{0.008f, 0}, {0.012f, 0.02f}, {0, 0.024f}}, 8);
        // oilcloth over the top with a short drop on the three free sides
        k.Use(oilcloth);
        k.UvAt({tx0, tTop, tz0});
        k.Box({tx0 - 0.0315f, tTop, tz0 - 0.0315f}, {x1 - 0.004f, tTop + 0.0015f, tz1 + 0.0315f});
        // drops: tops under the sheet; the side drops' room-side ends against the front drop
        k.Box({tx0 - 0.0315f, tTop - 0.05f, tz0 - 0.0315f}, {tx0 - 0.03f, tTop, tz1 + 0.0315f});
        k.Box({tx0 - 0.03f, tTop - 0.05f, tz0 - 0.0315f}, {x1 - 0.004f, tTop, tz0 - 0.03f});
        k.Box({tx0 - 0.03f, tTop - 0.05f, tz1 + 0.03f}, {x1 - 0.004f, tTop, tz1 + 0.0315f});
        k.End();
        const float y = tTop + 0.0015f;
        Teapot(k, "kitchen_teapot", {tx0 + 0.36f, y, tz0 + 0.62f}, porcelain, 1.0f, 200.0f);
        Cup(k, "kitchen_cup_1", {tx0 + 0.16f, y, tz0 + 0.30f}, porcelain, 170.0f);
        Cup(k, "kitchen_cup_2", {tx0 + 0.20f, y, tz0 + 0.78f}, porcelain, 150.0f);
        k.Begin("kitchen_sugar_bowl", "furniture");
        k.Use(MakeLook(MAT_PLASTER, {0.80f, 0.79f, 0.76f}, 0.9f, kPlasterWhitewash));   // lump sugar, inside the glass
        k.Lathe({tx0 + 0.42f, y + 0.0045f, tz0 + 0.30f}, {{0, 0}, {0.026f, 0}, {0.038f, 0.03f}, {0.03f, 0.042f}, {0, 0.046f}}, 14);
        k.Use(glass);
        k.Lathe({tx0 + 0.42f, y, tz0 + 0.30f},
                {{0, 0}, {0.03f, 0}, {0.045f, 0.03f}, {0.05f, 0.07f}, {0.047f, 0.07f}, {0.042f, 0.031f}, {0.028f, 0.004f}, {0, 0.004f}}, 20);
        k.End();
    }
    Stool(k, "kitchen_stool_a", {x1 - 0.31f, F, tz0 - 0.24f}, kStoolH, kStoolSeat, 0.0f, stoolWood, stoolTop);
    Stool(k, "kitchen_stool_b", {tx0 - 0.35f, F, tz0 + 0.45f}, kStoolH, kStoolSeat, 8.0f, stoolWood, stoolTop);
    Stool(k, "kitchen_stool_c", {tx0 + 0.07f, F, tz0 + 0.67f}, kStoolH, kStoolSeat, -3.0f, stoolWood, stoolTop);
    {   // behind stool B (seat 0.34 m, yawed 8 degrees): its back edge is about 0.54 m from the table edge
        const float back = tx0 - 0.35f - 0.5f * kStoolSeat * 1.14f - 0.005f;
        const float sc = tz0 + 0.45f;   // stool B's centre along the table
        k.Clearance("kitchen_stool_pullout", {back - kPullOutDepth, F + 0.02f, sc - 0.5f * kPullOutWidth},
                    {back, F + 0.47f, sc + 0.5f * kPullOutWidth});
    }

    // ---- on the walls: clock above the table, the radio-point speaker, a socket, the vent grille
    {
        const V3 cc{x1, F + 1.85f, tz0 + 0.45f};
        k.Begin("kitchen_clock", "fixture");
        k.Use(MakeLook(MAT_PLASTIC, {0.45f, 0.30f, 0.10f}, 0.3f));
        k.Lathe(cc, {-1, 0, 0}, {0, 1, 0}, {{0.13f, 0}, {0.13f, 0.035f}, {0.12f, 0.04f}, {0.115f, 0.032f}, {0, 0.032f}}, 32);
        k.Use(bakelite);
        for (int h = 0; h < 12; ++h)
        {
            const float a = 2.0f * kPi * static_cast<float>(h) / 12.0f;
            const V3 d{0, std::cos(a), std::sin(a)};
            k.OBox(cc + V3{-0.0335f, 0, 0} + d * 0.095f, {1, 0, 0}, d, Cross({1, 0, 0}, d), {0.0015f, 0.012f, 0.003f}, F_PX);
        }
        const float ha = 0.9f, ma = 3.6f;   // twenty to eight, give or take
        const V3 hd{0, std::cos(ha), std::sin(ha)}, md{0, std::cos(ma), std::sin(ma)};
        // the hands stand proud of the dial (x1 - 0.032) on a centre spindle, so their backs are emitted
        k.Lathe(cc + V3{-0.032f, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {{0.0035f, 0}, {0.0035f, 0.0075f}, {0, 0.0078f}}, 8);
        k.OBox(cc + V3{-0.036f, 0, 0} + hd * 0.035f, {1, 0, 0}, hd, Cross({1, 0, 0}, hd), {0.0015f, 0.04f, 0.004f});
        k.OBox(cc + V3{-0.038f, 0, 0} + md * 0.05f, {1, 0, 0}, md, Cross({1, 0, 0}, md), {0.0015f, 0.06f, 0.003f});
        k.End();

        k.Begin("kitchen_radio_point", "fixture");
        k.Use(MakeLook(MAT_PLASTIC, {0.52f, 0.47f, 0.38f}, 0.35f));
        const float rz0 = tz1 - 0.05f, rz1 = rz0 + 0.25f, ry0 = F + 1.42f, ry1 = ry0 + 0.17f;
        k.Box({x1 - 0.085f, ry0, rz0}, {x1, ry1, rz1}, F_PX);
        k.Use(grille);
        k.Box({x1 - 0.088f, ry0 + 0.03f, rz0 + 0.03f}, {x1 - 0.085f, ry1 - 0.03f, rz1 - 0.09f}, F_PX);
        k.Use(bakelite);
        k.Lathe({x1 - 0.085f, ry0 + 0.06f, rz1 - 0.045f}, {-1, 0, 0}, {0, 1, 0}, {{0.016f, 0}, {0.016f, 0.012f}, {0, 0.014f}}, 10);
        k.Tube({{x1 - 0.01f, ry0, rz1 - 0.03f}, {x1 - 0.006f, ry0 - 0.14f, rz1 - 0.02f}, {x1 - 0.006f, F + 1.13f, rz1 - 0.02f}}, 0.0025f, 5);
        k.Use(MakeLook(MAT_PLASTIC, {0.70f, 0.68f, 0.62f}, 0.4f));
        k.Box({x1 - 0.02f, F + 1.07f, rz1 - 0.06f}, {x1, F + 1.13f, rz1 + 0.02f}, F_PX);
        k.End();

        k.Begin("kitchen_vent_grille", "fixture");
        k.Use(grille);
        k.Box({x0 + 0.25f, C - 0.36f, z1 - 0.012f}, {x0 + 0.47f, C - 0.12f, z1}, F_PZ);
        k.End();
    }

    // ---- ceiling lamp
    RoomResult res;
    res.lampDrop = cfg.Num("interior", "kitchen_lamp_drop", kLampDrop);
    k.Cell(0.5f);
    res.lamp = PendantLamp(k, "kitchen_lamp", {xm, C, 0.5f * (z0 + z1)}, res.lampDrop, lampShade, bakelite);
    k.Cell(baseCell);

    // ---- curtains: rod, two short drapes, net curtain gathered to one side
    const float rodY = F + 2.42f;
    CurtainRod(k, "kitchen_curtain_rod", win.box.mn.x - 0.35f, win.box.mx.x + 0.35f, rodY, z0, rod);
    const float hang = rodY - 0.011f, zc = z0 + 0.075f;
    k.Begin("kitchen_curtain_left", "fixture");
    Drape(k, win.box.mn.x - 0.33f, win.box.mn.x + 0.11f, hang, F + 0.95f, zc, 0.5f, 0.08f, curtain, HashU(seed, 31));
    k.End();
    k.Begin("kitchen_curtain_right", "fixture");
    Drape(k, win.box.mx.x - 0.11f, win.box.mx.x + 0.33f, hang, F + 0.95f, zc, 0.5f, 0.08f, curtain, HashU(seed, 32));
    k.End();

    // ---- sill: preserves and house plants (glass contents first, glass, then the tulle)
    const float sz = z0 - kSillItemsFromWall;   // on the board, clear of the frame and the glass
    PotPlantAloe(k, "kitchen_aloe", {0.5f * (win.box.mn.x + win.box.mx.x) + 0.12f, boardTop, sz}, clay, soil, aloe, HashU(seed, 41));
    PotPlantGeranium(k, "kitchen_geranium", {win.box.mx.x - 0.30f, boardTop, sz}, clay, soil, leaf, bloom, HashU(seed, 42));
    Jar(k, "kitchen_jar_pickles", {win.box.mn.x + 0.20f, boardTop, sz}, 0.05f, 0.17f, glass, pickles, tin, 0.85f);
    Jar(k, "kitchen_jar_compote", {win.box.mn.x + 0.36f, boardTop, sz}, 0.042f, 0.13f, glass, compote, tin, 0.8f);
    k.Begin("kitchen_tulle", "fixture");
    Drape(k, win.box.mn.x + 0.13f, win.box.mn.x + 0.65f, hang, F + 0.90f, z0 + 0.07f, 0.6f, 0.05f, tulle, HashU(seed, 33));
    k.End();

    // ---- walking route from the door to the window (0.9 m+), and along the door
    const float route0 = x0 + kBaseFront + kWorktopNose + 0.06f;
    k.Clearance("kitchen_route_window", {route0, F + 0.02f, rad.mx.z + 0.05f}, {route0 + 1.0f, F + 1.95f, z1 - 0.06f});
    k.Clearance("kitchen_route_door", {route0, F + 0.02f, z1 - 0.93f}, {x1 - 0.13f, F + 1.95f, z1 - 0.06f});
    return res;
}

} // namespace sw::geo::interior
