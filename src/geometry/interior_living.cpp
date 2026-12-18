// interior_living.cpp - the living room behind the loggia (rooms[1]).
//
// Plan (block-local; see docs/agent-reports/interior.md): balcony door and window in the loggia wall
// (z = z0), the hall door in the corridor wall (z = z1) near the kitchen wall. A sofa-bed along the
// kitchen wall (x = x0) under a wall carpet; the wall unit ("stenka") along the far wall (x = x1) with a
// wardrobe, a TV niche under a glass crockery case, and open book shelves; a wooden-armed armchair by
// the window; a rug; radiator and riser under the window; floor-length drapes and a net curtain;
// a three-arm chandelier with glass tulips.
#include "geometry/interior_rooms.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace sw::geo::interior {

namespace {
constexpr int kRadiatorSections = 7;
constexpr float kRadiatorBottom = 0.12f;
constexpr float kHeatPipeR = 0.0135f;
constexpr float kChandelierDrop = 0.45f;

// Sofa-bed ("sofa-book"), seat 420 mm
constexpr float kSofaDepth = 0.86f, kSofaLen = 2.00f, kSofaSeatH = 0.43f, kSofaArmH = 0.58f, kSofaBackTop = 0.88f;
// Wall unit: 450 mm deep, 2.10 m high, three 800 mm modules
constexpr float kUnitDepth = 0.45f, kUnitH = 2.10f, kUnitModule = 0.80f, kPanel = 0.018f, kUnitPlinth = 0.06f;
constexpr float kUnitLowerTop = 0.75f, kVitrineBottom = 1.30f, kShelfTopC = 1.60f;
// Armchair (ArmchairDesign in interior_parts.cpp): its back 3 cm off the wall unit's line, 0.30 m off the
// loggia wall so it clears the drape
constexpr float kChairToUnit = 0.03f, kChairFromWindowWall = 0.30f;

constexpr float kGap = 0.003f;
constexpr float kRiserFromWindow = 0.26f; // heating riser beside the window, behind the drape
constexpr float kRodStandoff = 0.20f;   // floor-length curtains hang clear of the radiator and its pipes
constexpr float kTulleStandoff = 0.165f; // inner rod of the two-row rod: the net curtain hangs between glass and drapes

// Replace the metre uv of [from, end) with uv normalised over a carpet's extent.
void CarpetUv(Kit& k, size_t from, const FlatPlan& plan, int axisU, float u0, float u1, int axisV, float v0, float v1)
{
    std::vector<Vertex>& vs = k.builder().mesh().vertices;
    for (size_t i = from; i < vs.size(); ++i)
    {
        const V3 p = plan.xf.InvPoint({vs[i].pos.x, vs[i].pos.y, vs[i].pos.z});
        vs[i].uv = {Clamp((p[axisU] - u0) / (u1 - u0), 0.0f, 1.0f), Clamp((p[axisV] - v0) / (v1 - v0), 0.0f, 1.0f)};
    }
}
} // namespace

RoomResult BuildLiving(Kit& k, const FlatPlan& plan, const Config& cfg)
{
    const Room& R = plan.rooms[1];
    const float x0 = R.inner.mn.x, x1 = R.inner.mx.x, z0 = R.inner.mn.z, z1 = R.inner.mx.z;
    const float F = R.inner.mn.y, C = R.inner.mx.y;
    const Opening& bdoor = plan.openings[2];
    const Opening& win = plan.openings[3];
    const Opening& hall = plan.openings[4];
    const uint64_t seed = HashU(plan.seed, 2);
    const float baseCell = k.CellSize();

    const Look paper = MakeLook(MAT_WALLPAPER, Colour(cfg, "living_wallpaper", {0.52f, 0.40f, 0.34f}), 0, kPaperStripe);
    const Look ceiling = MakeLook(MAT_PLASTER, Colour(cfg, "ceiling", {0.74f, 0.73f, 0.69f}), 0, kPlasterWhitewash);
    const Look floor = MakeLook(MAT_FLOORING, Colour(cfg, "living_floor", {0.36f, 0.22f, 0.11f}), 0, kFloorParquet);
    const Look reveal = MakeLook(MAT_PLASTER, Colour(cfg, "reveal", {0.70f, 0.70f, 0.66f}), 0, kPlasterOilPaint);
    const Look skirting = MakeLook(MAT_WOOD, Colour(cfg, "skirting", {0.22f, 0.12f, 0.06f}), 0.4f, kWoodPainted);
    const Look board = MakeLook(MAT_WOOD, Colour(cfg, "window_board", {0.72f, 0.71f, 0.67f}), 0.35f, kWoodPainted);
    const Look radPaint = MakeLook(MAT_ENAMEL, Colour(cfg, "radiator", {0.70f, 0.70f, 0.66f}), 0.45f);
    const Look doorPaint = MakeLook(MAT_WOOD, Colour(cfg, "door_paint", {0.74f, 0.73f, 0.68f}), 0.4f, kWoodPainted);
    const Look alu = MakeLook(MAT_METAL, {0.80f, 0.80f, 0.78f}, 0.35f);
    const Look brass = MakeLook(MAT_METAL, {0.70f, 0.52f, 0.25f}, 0.35f);
    const Look lacquer = MakeLook(MAT_WOOD, Colour(cfg, "stenka", {0.17f, 0.085f, 0.04f}), 0.25f, kWoodLacquer);
    const Look lacquerIn = MakeLook(MAT_WOOD, Colour(cfg, "stenka", {0.17f, 0.085f, 0.04f}) * 1.2f, 0.5f, kWoodVeneer);
    const Look sofaWood = MakeLook(MAT_WOOD, {0.22f, 0.12f, 0.06f}, 0.35f, kWoodVeneer);
    const Look sofaFabric = MakeLook(MAT_FABRIC, Colour(cfg, "sofa", {0.30f, 0.17f, 0.10f}), 0, kFabricBoucle);
    const Look pillow = MakeLook(MAT_FABRIC, Colour(cfg, "pillow", {0.45f, 0.36f, 0.14f}), 0, kFabricCheck);
    const Look chairFabric = MakeLook(MAT_FABRIC, Colour(cfg, "armchair", {0.17f, 0.24f, 0.13f}), 0, kFabricBoucle);
    const Look carpet = MakeLook(MAT_FABRIC, Colour(cfg, "wall_carpet", {0.32f, 0.05f, 0.04f}), 0, kFabricCarpet);
    const Look rug = MakeLook(MAT_FABRIC, Colour(cfg, "rug", {0.10f, 0.09f, 0.16f}), 0, kFabricCarpet);
    const Look drape = MakeLook(MAT_FABRIC, Colour(cfg, "living_curtain", {0.30f, 0.24f, 0.12f}), 0, kFabricPlain);
    const Look tulle = MakeLook(MAT_GLASSWARE, Colour(cfg, "tulle", {0.80f, 0.80f, 0.77f}), kGlasswareTulle);
    const Look rod = MakeLook(MAT_WOOD, {0.30f, 0.18f, 0.09f}, 0.4f, kWoodVeneer);
    const Look tvBody = MakeLook(MAT_PLASTIC, {0.12f, 0.07f, 0.04f}, 0.35f);
    const Look tvScreen = MakeLook(MAT_PLASTIC, {0.015f, 0.018f, 0.017f}, 0.06f);
    const Look bakelite = MakeLook(MAT_PLASTIC, {0.05f, 0.04f, 0.035f}, 0.3f);
    const Look porcelain = MakeLook(MAT_ENAMEL, {0.80f, 0.79f, 0.75f}, 0.15f);
    const Look cobalt = MakeLook(MAT_ENAMEL, {0.08f, 0.12f, 0.40f}, 0.15f);
    const Look crystal = MakeLook(MAT_GLASSWARE, {0.92f, 0.94f, 0.95f}, 0.02f);
    const Look glassDoor = MakeLook(MAT_GLASSWARE, {0.88f, 0.92f, 0.90f}, kGlasswareClear);
    const Look chandMetal = MakeLook(MAT_METAL, {0.72f, 0.56f, 0.30f}, 0.3f);
    const Look tulipGlass = MakeLook(MAT_GLASSWARE, {0.95f, 0.90f, 0.78f}, kGlasswareTulip);

    // ---- shell, hall door, threshold
    BuildShell(k, plan, 1, {paper, ceiling, floor, reveal, skirting});
    {
        DoorSpec ds;
        ds.name = "living_door";
        ds.x0 = hall.box.mn.x;
        ds.x1 = hall.box.mx.x;
        ds.y0 = F;
        ds.height = hall.box.mx.y - F;
        ds.zFace = z1;
        ds.thick = plan.bearingWall;   // the doorway is cut in the longitudinal bearing wall
        ds.roomDir = -1;
        ds.hingeAtX1 = false;
        ds.leaf = doorPaint;
        ds.frame = doorPaint;
        ds.handle = alu;
        ds.glass = doorPaint;
        InteriorDoor(k, ds);
        const float leafW = ds.x1 - ds.x0 - 0.06f;
        k.Clearance("living_door_swing", {ds.x0 + 0.03f, F + 0.02f, z1 - leafW}, {ds.x0 + 0.03f + leafW, F + 2.0f, z1 - 0.06f});
    }
    {   // the balcony door (block joinery) swings into the room about its x0 jamb
        const float w = bdoor.box.mx.x - bdoor.box.mn.x - 0.12f;
        k.Clearance("living_balcony_door_swing", {bdoor.box.mn.x + 0.06f, F + 0.03f, z0 + 0.01f},
                    {bdoor.box.mn.x + 0.06f + w, F + 2.0f, z0 + w});
    }

    // ---- window board, radiator, heating riser
    WindowBoard(k, "living_window_board", win.box.mn.x, win.box.mx.x, win.box.mn.y, win.revealFrom - 0.01f, z0, board);
    const Box3 rad =
        Radiator(k, "living_radiator", 0.5f * (win.box.mn.x + win.box.mx.x), F + kRadiatorBottom, z0, kRadiatorSections, radPaint);
    {
        const float rx = win.box.mx.x + kRiserFromWindow, rz = z0 + 0.07f, hz = 0.5f * (rad.mn.z + rad.mx.z);
        k.Begin("living_heating_pipes", "fixture");
        k.Use(radPaint);
        k.Tube({{rx, F, rz}, {rx, C, rz}}, kHeatPipeR, 8);
        for (float y : {rad.mn.y + 0.045f, rad.mx.y - 0.045f})
            k.Tube({{rx, y, rz}, {rx - 0.04f, y, hz}, {rad.mx.x - 0.01f, y, hz}}, kHeatPipeR, 8);
        k.End();
    }

    // ---- sofa-bed under the wall carpet
    {
        const float sx0 = x0 + 0.02f, sx1 = x0 + kSofaDepth + 0.02f;
        const float sz0 = z0 + 1.13f, sz1 = sz0 + kSofaLen;
        k.Begin("living_sofa", "furniture");
        k.Use(sofaWood);
        k.UvAt({sx0, F, sz0});
        k.Box({sx0, F, sz0}, {sx1, F + kSofaArmH, sz0 + 0.06f});
        k.Box({sx0, F, sz1 - 0.06f}, {sx1, F + kSofaArmH, sz1});
        k.Use(sofaFabric);
        k.UvAt({sx0, F, sz0});
        k.Box({sx0 + 0.03f, F + 0.07f, sz0 + 0.06f}, {sx1 - 0.03f, F + 0.25f, sz1 - 0.06f}, F_NZ | F_PZ);
        // The padded seat overhangs its base, so the curved underside stays visible.
        const float seatBack = sx0 + 0.22f, seatFront = sx1 - 0.01f, seatBottom = F + 0.238f;
        const float seatTop = F + kSofaSeatH, sofaMid = 0.5f * (sz0 + sz1);
        k.RoundBox({0.5f * (seatBack + seatFront), 0.5f * (seatBottom + seatTop), sofaMid},
                   {1, 0, 0}, {0, 1, 0}, {0, 0, 1},
                   {0.5f * (seatFront - seatBack), 0.5f * (seatTop - seatBottom), 0.5f * kSofaLen - 0.057f}, 0.038f);
        const float tilt = 8.0f * (kPi / 180.0f);
        const V3 ay{-std::sin(tilt), std::cos(tilt), 0}, ax{std::cos(tilt), std::sin(tilt), 0};
        const float bh = 0.5f * (kSofaBackTop - 0.25f) / std::cos(tilt) - 0.01f;
        // the back rises 0.30 m above the arms: its ends are closed (they show above the armrests)
        k.RoundBox({sx0 + 0.13f, F + 0.242f + bh * std::cos(tilt), sofaMid},
                   ax, ay, {0, 0, 1}, {0.095f, bh, 0.5f * kSofaLen - 0.057f}, 0.029f);
        k.Use(pillow);
        for (int i = 0; i < 2; ++i)
        {
            const float pz = sz0 + 0.35f + 1.2f * static_cast<float>(i);
            const float a = (19.0f + 7.0f * static_cast<float>(i)) * (kPi / 180.0f);
            const V3 py{-std::sin(a), std::cos(a), 0}, px{std::cos(a), std::sin(a), 0};
            const float settledHeight = 0.165f - 0.008f * static_cast<float>(i);
            k.Pillow({sx0 + 0.305f, seatTop + settledHeight, pz}, px, py, {0, 0, 1}, {0.078f, 0.185f, 0.19f});
        }
        k.End();
        // wall carpet: knotted-pile pattern on normalised uv
        k.Begin("living_wall_carpet", "fixture");
        const size_t cs = k.VertexCount();
        const float cz0 = sz0 + 0.10f, cz1 = sz1 - 0.10f, cy0 = F + 0.92f, cy1 = cy0 + 1.40f;
        k.Use(carpet);
        k.Box({x0, cy0, cz0}, {x0 + 0.012f, cy1, cz1}, F_NX);
        CarpetUv(k, cs, plan, 2, cz0, cz1, 1, cy0, cy1);
        k.End();
    }

    // ---- rug in the middle of the floor
    {
        k.Begin("living_rug", "furniture");
        const size_t rs = k.VertexCount();
        const float rx0 = x0 + 0.93f, rx1 = rx0 + 1.30f, rz0 = z0 + 1.18f, rz1 = rz0 + 1.80f;
        k.Use(rug);
        k.Box({rx0, F, rz0}, {rx1, F + 0.006f, rz1}, F_NY);
        CarpetUv(k, rs, plan, 0, rx0, rx1, 2, rz0, rz1);
        k.End();
    }

    // ---- wall unit (stenka) along the far wall
    const float ux0 = x1 - kUnitDepth, ufront = ux0 + kPanel, ua = z0 + 0.93f;
    const float ub = ua + kUnitModule, uc = ub + kUnitModule, ud = uc + kUnitModule;
    const float yTop = F + kUnitH;
    {
        k.Begin("living_stenka", "furniture");
        k.Use(lacquer);
        k.UvAt({ux0, F, ua});
        k.Box({ufront + 0.02f, F, ua + kPanel}, {x1, F + kUnitPlinth, ud - kPanel});
        k.Box({ufront, F, ua}, {x1, yTop - kPanel, ua + kPanel});
        k.Box({ufront, F, ud - kPanel}, {x1, yTop - kPanel, ud});
        k.Box({ufront, yTop - kPanel, ua}, {x1, yTop, ud});
        for (float zd : {ub, uc}) k.Box({ufront, F + kUnitPlinth, zd - 0.5f * kPanel}, {x1 - 0.015f, yTop - kPanel, zd + 0.5f * kPanel});
        k.Use(lacquerIn);
        k.Box({x1 - 0.015f, F + kUnitPlinth, ua + kPanel}, {x1, yTop - kPanel, ud - kPanel});
        // horizontal panels: bottoms, the TV shelf, the vitrine floor and shelves, module C shelves
        auto shelf = [&](float za, float zb, float y) {
            k.Box({ufront, y - 0.5f * kPanel, za + 0.5f * kPanel}, {x1 - 0.015f, y + 0.5f * kPanel, zb - 0.5f * kPanel});
        };
        k.Use(lacquer);
        for (float za : {ua + 0.5f * kPanel, ub, uc}) shelf(za, za + kUnitModule - (za == ua + 0.5f * kPanel ? 0.5f * kPanel : 0.0f), F + kUnitPlinth + 0.5f * kPanel);
        shelf(ub, uc, F + kUnitLowerTop);
        shelf(ub, uc, F + kVitrineBottom);
        shelf(uc, ud - 0.5f * kPanel, F + kUnitLowerTop);
        shelf(uc, ud - 0.5f * kPanel, F + 1.17f);
        shelf(uc, ud - 0.5f * kPanel, F + kShelfTopC);
        k.Use(lacquerIn);
        for (float y : {F + 1.56f, F + 1.82f}) shelf(ub, uc, y);
        // Inset hinge leaves bridge the door reveal at the side of the carcass.
        auto hinges = [&](float z, float ya, float yb, float jamb) {
            k.Use(brass);
            for (float y : {ya + 0.08f, yb - 0.08f})
                k.Box({ufront - 0.009f, y - 0.018f, std::min(z, jamb)},
                      {ufront + 0.024f, y + 0.018f, std::max(z, jamb)});
        };
        // fronts: wardrobe doors (A), lower doors (B), drawers (C), top doors (C)
        auto door = [&](float za, float zb, float ya, float yb, int handleSide) {
            k.Use(lacquer);
            k.Box({ufront - kPanel, ya + kGap, za + kGap}, {ufront, yb - kGap, zb - kGap});
            const bool isDrawer = handleSide == 0;
            if (isDrawer)
            {
                // Each drawer face is screwed to a slide support inside its opening.
                k.Box({ufront - 0.007f, ya + 0.025f, za + 0.012f},
                      {ufront + 0.029f, yb - 0.025f, za + 0.026f});
            }
            else
            {
                const float jamb = handleSide > 0 ? za : zb;
                const float inset = handleSide > 0 ? kGap + 0.012f : -kGap - 0.012f;
                hinges(jamb + inset, ya, yb, jamb - inset);
            }
            k.Use(brass);
            const float hz = handleSide < 0 ? za + 0.04f : (handleSide > 0 ? zb - 0.04f : 0.5f * (za + zb));
            // Side handles sit at reach height (about 1.1 m) but always on their own door: on the top doors of
            // module C (1.60-2.08 m) the reach height is below the door, so the handle goes near its bottom edge.
            const float hy = handleSide == 0 ? yb - 0.06f : std::clamp(std::min(0.5f * (ya + yb), F + 1.1f), ya + 0.12f, yb - 0.12f);
            if (handleSide == 0)
                k.Tube({{ufront - kPanel, hy, hz - 0.05f}, {ufront - kPanel - 0.022f, hy, hz - 0.05f}, {ufront - kPanel - 0.022f, hy, hz + 0.05f},
                        {ufront - kPanel, hy, hz + 0.05f}},
                       0.005f, 6);
            else
                k.Tube({{ufront - kPanel, hy - 0.08f, hz}, {ufront - kPanel - 0.022f, hy - 0.08f, hz}, {ufront - kPanel - 0.022f, hy + 0.08f, hz},
                        {ufront - kPanel, hy + 0.08f, hz}},
                       0.005f, 6);
        };
        const float zam = 0.5f * (ua + ub), zbm = 0.5f * (ub + uc), zcm = 0.5f * (uc + ud);
        door(ua, zam, F + kUnitPlinth, yTop - kPanel, 1);
        door(zam, ub, F + kUnitPlinth, yTop - kPanel, -1);
        door(ub, zbm, F + kUnitPlinth, F + kUnitLowerTop, 1);
        door(zbm, uc, F + kUnitPlinth, F + kUnitLowerTop, -1);
        const float dh = (kUnitLowerTop - kUnitPlinth) / 3.0f;
        for (int i = 0; i < 3; ++i)
            door(uc, ud, F + kUnitPlinth + dh * static_cast<float>(i), F + kUnitPlinth + dh * static_cast<float>(i + 1), 0);
        door(uc, zcm, F + kShelfTopC, yTop - kPanel, 1);
        door(zcm, ud, F + kShelfTopC, yTop - kPanel, -1);
        // glazed vitrine doors: lacquered frames, glass emitted after the crockery below
        k.Use(lacquer);
        for (int d = 0; d < 2; ++d)
        {
            const float za = d == 0 ? ub : zbm, zb = d == 0 ? zbm : uc, ya = F + kVitrineBottom, yb = yTop - kPanel;
            const float fw = 0.035f;
            const float jamb = d == 0 ? za : zb;
            const float inset = d == 0 ? kGap + 0.012f : -kGap - 0.012f;
            hinges(jamb + inset, ya, yb, jamb - inset);
            k.Use(lacquer);
            k.Box({ufront - kPanel, ya + kGap, za + kGap}, {ufront, ya + fw, zb - kGap});
            k.Box({ufront - kPanel, yb - fw, za + kGap}, {ufront, yb - kGap, zb - kGap});
            k.Box({ufront - kPanel, ya + fw, za + kGap}, {ufront, yb - fw, za + fw});
            k.Box({ufront - kPanel, ya + fw, zb - fw}, {ufront, yb - fw, zb - kGap});
        }
        k.End();
    }

    // TV in the niche
    {
        const float tz0 = ub + 0.12f, tz1 = tz0 + 0.56f, ty0 = F + kUnitLowerTop + 0.5f * kPanel, ty1 = ty0 + 0.44f;
        const float tx0 = ufront + 0.035f, tx1 = x1 - 0.02f;
        k.Begin("living_tv", "appliance");
        k.Use(tvBody);
        k.Box({tx0, ty0, tz0}, {tx1, ty1, tz1});
        k.Use(tvScreen);
        k.Box({tx0 - 0.006f, ty0 + 0.05f, tz0 + 0.03f}, {tx0, ty1 - 0.05f, tz1 - 0.12f}, F_PX);
        k.Use(MakeLook(MAT_PLASTIC, {0.35f, 0.33f, 0.30f}, 0.4f));
        k.Box({tx0 - 0.004f, ty0 + 0.05f, tz1 - 0.11f}, {tx0, ty1 - 0.05f, tz1 - 0.02f}, F_PX);
        k.Use(bakelite);
        for (int i = 0; i < 3; ++i)
            k.Lathe({tx0 - 0.004f, ty1 - 0.10f - 0.07f * static_cast<float>(i), tz1 - 0.065f}, {-1, 0, 0}, {0, 1, 0},
                    {{0.014f, 0}, {0.014f, 0.015f}, {0, 0.017f}}, 10);
        k.End();
    }

    // Crockery and crystal in the vitrine (opaque first, glass after), then the vitrine glass.
    {
        k.Begin("living_crockery", "furniture");
        const float yS[3] = {F + kVitrineBottom + 0.5f * kPanel, F + 1.56f + 0.5f * kPanel, F + 1.82f + 0.5f * kPanel};
        const float t = 15.0f * (kPi / 180.0f);
        const V3 plateAxis{-std::cos(t), std::sin(t), 0}, plateUp{std::sin(t), std::cos(t), 0};
        for (int p = 0; p < 3; ++p)
        {
            const float pr = 0.105f;
            // The outer rear rim is the lowest point after tilting the plate.
            const float rimDepth = 0.016f;
            const float plateY = yS[0] + pr * std::cos(t) - rimDepth * std::sin(t);
            const V3 c{x1 - 0.06f, plateY, ub + 0.16f + 0.24f * static_cast<float>(p)};
            k.Use(p == 1 ? cobalt : porcelain);
            k.Lathe(c, plateAxis, plateUp,
                    {{0, 0.003f}, {0.039f, 0.003f}, {0.041f, 0}, {0.053f, 0}, {0.055f, 0.004f}, {0.071f, 0.007f},
                     {0.095f, 0.013f}, {pr, rimDepth}, {pr, 0.020f}, {0.093f, 0.019f}, {0.070f, 0.011f},
                     {0.047f, 0.008f}, {0, 0.008f}},
                    48, true);
        }
        k.End();
        for (int i = 0; i < 3; ++i)
            Cup(k, "living_cup_" + std::to_string(i + 1), {ufront + 0.18f, yS[1], ub + 0.16f + 0.24f * static_cast<float>(i)},
                i == 1 ? cobalt : porcelain, 180.0f, true);
        k.Begin("living_crystal", "furniture");
        k.Use(crystal);
        const V3 decanter{ufront + 0.20f, yS[2], ub + 0.40f};
        k.Lathe(decanter,
                {{0, 0}, {0.045f, 0}, {0.050f, 0.008f}, {0.048f, 0.096f}, {0.045f, 0.109f}, {0.026f, 0.126f},
                 {0.020f, 0.138f}, {0.020f, 0.169f}, {0.024f, 0.171f}, {0.024f, 0.176f}, {0.015f, 0.176f},
                 {0.015f, 0.136f}, {0.022f, 0.122f}, {0.042f, 0.103f}, {0.043f, 0.016f}, {0, 0.016f}},
                12);
        k.Lathe(decanter + V3{0, 0.176f, 0},
                {{0, -0.008f}, {0.016f, -0.008f}, {0.015f, 0}, {0.020f, 0.003f},
                 {0.023f, 0.010f}, {0.018f, 0.023f}, {0.009f, 0.030f}, {0, 0.030f}},
                12);
        for (int i = 0; i < 4; ++i)
            k.Lathe({ufront + 0.17f, yS[2], ub + 0.12f + 0.07f * static_cast<float>(i) + (i > 1 ? 0.27f : 0.0f)},
                    {{0, 0}, {0.027f, 0}, {0.028f, 0.004f}, {0.023f, 0.007f}, {0.008f, 0.011f}, {0.006f, 0.043f},
                     {0.010f, 0.048f}, {0.020f, 0.052f}, {0.030f, 0.080f}, {0.032f, 0.100f}, {0.029f, 0.100f},
                     {0.027f, 0.081f}, {0.016f, 0.057f}, {0, 0.057f}},
                    12);
        k.End();
        k.Begin("living_vitrine_glass", "fixture");
        k.Use(glassDoor);
        for (int d = 0; d < 2; ++d)
        {
            const float za = d == 0 ? ub : 0.5f * (ub + uc), zb = d == 0 ? 0.5f * (ub + uc) : uc;
            k.Rect({ufront - 0.5f * kPanel, F + kVitrineBottom + 0.035f, za + 0.035f},
                   {ufront - 0.5f * kPanel, yTop - kPanel - 0.035f, zb - 0.035f}, {-1, 0, 0});
        }
        k.End();
    }

    // Books on the open shelves of module C.
    {
        constexpr V3 axisX{1, 0, 0}, axisY{0, 1, 0}, axisZ{0, 0, 1};
        constexpr float coverT = 0.0025f, pageInset = 0.003f;
        const Look pages = MakeLook(MAT_PLASTIC, {0.63f, 0.57f, 0.44f}, 0.88f, kPlasticBookPages);
        const Look foil = MakeLook(MAT_PLASTIC, {0.51f, 0.37f, 0.16f}, 0.46f);
        const Look darkInk = MakeLook(MAT_PLASTIC, {0.07f, 0.052f, 0.031f}, 0.63f);
        // Original Cyrillic spine stamps. Each printed stroke sits just above the flat face of its binding.
        constexpr uint8_t glyphs[][7] = {
            {14, 17, 17, 31, 17, 17, 17}, // А
            {30, 17, 17, 30, 16, 16, 16}, // Р
            {31, 16, 16, 30, 16, 16, 31}, // Е
            {14, 17, 1, 6, 1, 17, 14},   // З
            {17, 19, 19, 21, 25, 25, 17}, // И
            {17, 18, 20, 24, 20, 18, 17}, // К
            {7, 9, 9, 9, 9, 9, 17},       // Л
            {14, 17, 17, 17, 17, 17, 14}, // О
            {14, 17, 16, 16, 16, 17, 14}, // С
            {31, 4, 4, 4, 4, 4, 4},      // Т
            {17, 17, 10, 4, 10, 17, 17}, // Х
            {17, 17, 17, 15, 1, 1, 1},   // Ч
        };
        constexpr int titles[][7] = {
            {8, 9, 4, 10, 4, -1, -1},  // СТИХИ
            {8, 5, 0, 3, 5, 4, -1},    // СКАЗКИ
            {0, 9, 6, 0, 8, -1, -1},   // АТЛАС
            {7, 11, 2, 1, 5, 4, -1},   // ОЧЕРКИ
        };
        auto stamp = [&](V3 o, float h, float w, int title, const Look& ink) {
            if (title < 0 || w < 0.025f) return;
            const float pixel = std::min(0.0032f, (w - 0.008f) / 7.0f);
            const float z = 0.5f * (w - 7 * pixel);
            constexpr float printOffset = -0.0008f;
            float y = 0.69f * h;
            k.Use(ink);
            for (int letter : titles[title])
            {
                if (letter < 0) break;
                for (int row = 0; row < 7; ++row)
                {
                    const int raster = glyphs[letter][row];
                    const float edge = z + static_cast<float>(row) * pixel;
                    for (int column = 0; column < 5;)
                    {
                        if (!(raster & (16 >> column))) { ++column; continue; }
                        const int start = column++;
                        while (column < 5 && (raster & (16 >> column))) ++column;
                        k.Rect(o + V3{printOffset, y - static_cast<float>(column) * pixel, edge},
                               o + V3{printOffset, y - static_cast<float>(start) * pixel, edge + pixel}, {-1, 0, 0});
                    }
                }
                y -= 6 * pixel;
            }
        };
        auto hardback = [&](V3 o, float d, float h, float w, const Look& cover, bool bands, int title, const Look& ink) {
            constexpr float bindingDepth = 0.012f;
            k.UvAt(o);
            k.Use(pages);
            k.Box(o + V3{bindingDepth - 0.002f, pageInset, coverT},
                  o + V3{d - pageInset, h - pageInset, w - coverT});
            k.Use(cover);
            k.RoundBox(o + V3{0.5f * bindingDepth, 0.5f * h, 0.5f * w}, axisX, axisY, axisZ,
                       {0.5f * bindingDepth, 0.5f * h, 0.5f * w}, 0.003f, 2);
            for (float z : {0.0f, w - coverT})
                k.Box(o + V3{0.5f * bindingDepth, 0, z}, o + V3{d, h, z + coverT});
            if (bands)
            {
                k.Use(ink);
                for (float y : {0.76f * h, 0.81f * h, 0.86f * h})
                    k.Box(o + V3{-0.0008f, y, 0.004f}, o + V3{0.001f, y + 0.0025f, w - 0.004f});
            }
            stamp(o, h, w, title, ink);
        };
        int shelfNo = 0;
        static const V3 kSpines[] = {{0.30f, 0.06f, 0.05f}, {0.08f, 0.14f, 0.22f}, {0.12f, 0.18f, 0.09f}, {0.40f, 0.30f, 0.14f},
                                     {0.20f, 0.08f, 0.06f}, {0.55f, 0.50f, 0.40f}, {0.06f, 0.06f, 0.06f}, {0.25f, 0.20f, 0.30f}};
        Rng rng(HashU(seed, 51));
        for (float yb : {F + kUnitLowerTop + 0.5f * kPanel, F + 1.17f + 0.5f * kPanel})
        {
            const bool upper = shelfNo++ > 0;
            k.Begin(upper ? "living_books_high" : "living_books_low", "furniture");
            float z = uc + 0.5f * kPanel + 0.01f;
            const float zEnd = ud - kPanel - 0.02f - (yb > F + 1.0f ? 0.18f : 0.0f);
            for (int volume = 0; z < zEnd; ++volume)
            {
                const bool set = !upper && volume < 5;
                const float w = set ? 0.030f : rng.Range(0.018f, 0.05f);
                const float h = set ? 0.236f : rng.Range(0.17f, 0.30f);
                const float d = set ? 0.159f : rng.Range(0.13f, 0.21f);
                if (z + w > zEnd) break;
                if (yb + h > (upper ? F + kShelfTopC : F + 1.17f) - 0.5f * kPanel - 0.01f) break;
                const int colour = set ? 0 : rng.IRange(0, 7);
                const Look cover = MakeLook(MAT_FABRIC, kSpines[colour] * rng.Range(0.84f, 1.07f), 0, kFabricPlain);
                const int title = set ? 0 : volume % 2 == 0 ? (volume / 2 + static_cast<int>(upper)) % 4 : -1;
                const Look& ink = colour == 3 || colour == 5 ? darkInk : foil;
                hardback({ufront + (set ? 0.023f : rng.Range(0.018f, 0.055f)), yb, z}, d, h, w, cover, set || rng.Chance(0.3f), title, ink);
                z += w + (set ? 0.001f : rng.Range(0.0015f, 0.008f));
            }
            k.End();
        }
        // A small glazed vase on the upper shelf beside the books. The porcelain foot and lip are integral.
        k.Begin("living_figurine", "furniture");
        k.Use(cobalt);
        k.Lathe({ufront + 0.20f, F + 1.17f + 0.5f * kPanel, ud - kPanel - 0.10f},
                {{0, 0.002f}, {0.021f, 0.002f}, {0.022f, 0}, {0.032f, 0}, {0.032f, 0.007f}, {0.026f, 0.011f},
                 {0.036f, 0.022f}, {0.045f, 0.045f}, {0.046f, 0.071f}, {0.040f, 0.093f}, {0.029f, 0.109f},
                 {0.020f, 0.120f}, {0.022f, 0.145f}, {0.026f, 0.151f}, {0.025f, 0.156f}, {0.020f, 0.156f},
                 {0.017f, 0.146f}, {0.015f, 0.120f}, {0.024f, 0.106f}, {0.035f, 0.091f}, {0.041f, 0.069f},
                 {0.039f, 0.045f}, {0.030f, 0.027f}, {0, 0.014f}},
                48, true);
        k.End();
    }

    // ---- armchair by the window (facing the room): a jointed frame with loose cushions
    {
        const FurnitureDesign chair = ArmchairDesign();
        float depth = 0.0f, halfW = 0.0f;
        for (const FurniturePart& p : chair.parts)
            for (int c = 0; c < 8; ++c)
            {
                const V3 corner = p.c + p.ax * ((c & 1) ? p.half.x : -p.half.x) + p.ay * ((c & 2) ? p.half.y : -p.half.y) +
                                  p.az * ((c & 4) ? p.half.z : -p.half.z);
                depth = std::max(depth, corner.x);
                halfW = std::max(halfW, std::fabs(corner.z));
            }
        const V3 origin{ux0 - kChairToUnit - depth, F, z0 + kChairFromWindowWall + halfW};
        EmitFurniture(k, "living_armchair", chair, origin, {1, 0, 0}, sofaWood, chairFabric);
    }

    // ---- chandelier
    RoomResult res;
    res.lampDrop = cfg.Num("interior", "living_lamp_drop", kChandelierDrop);
    k.Cell(0.5f);
    res.lamp = Chandelier(k, "living_chandelier", {0.5f * (x0 + x1), C, 0.5f * (z0 + z1)}, res.lampDrop, chandMetal, tulipGlass,
                          HashU(seed, 61));
    k.Cell(baseCell);

    // ---- curtains: rod over the door and window, drapes at both ends, net curtain over part of the window
    const float rodY = F + 2.42f;
    const float rodX0 = x0 + 0.05f, rodX1 = win.box.mx.x + 0.45f;
    CurtainRod(k, "living_curtain_rod", rodX0, rodX1, rodY, z0, rod, kRodStandoff, kTulleStandoff);
    const float hang = rodY - 0.011f;
    k.Begin("living_curtain_left", "fixture");
    Drape(k, rodX0 + 0.04f, bdoor.box.mn.x - 0.02f, hang, F + 0.02f, z0 + kRodStandoff + 0.005f, 0.6f, 0.09f, drape, HashU(seed, 71));
    k.End();
    k.Begin("living_curtain_right", "fixture");
    Drape(k, win.box.mx.x - 0.16f, rodX1 - 0.02f, hang, F + 0.02f, z0 + kRodStandoff + 0.005f, 0.6f, 0.09f, drape, HashU(seed, 72));
    k.End();
    k.Begin("living_tulle", "fixture");
    Drape(k, win.box.mx.x - 0.71f, win.box.mx.x - 0.18f, rodY - 0.008f, F + 0.90f, z0 + kTulleStandoff, 0.9f, 0.05f, tulle,
          HashU(seed, 73));
    k.End();

    // ---- walking route from the hall door to the balcony door
    k.Clearance("living_route", {x0 + kSofaDepth + 0.05f, F + 0.02f, rad.mx.z + 0.03f}, {x0 + kSofaDepth + 0.95f, F + 1.95f, z1 - 0.06f});
    return res;
}

} // namespace sw::geo::interior
