// interior_parts.cpp - reusable pieces of the modelled flat (see interior_parts.h).
// Dimensions are named constants; the sources behind them are listed in docs/agent-reports/interior.md.
#include "geometry/interior_parts.h"
#include <cmath>

namespace sw::geo::interior {

namespace {
constexpr V3 kUp{0, 1, 0};

// Shell
constexpr float kSkirtingH = 0.06f;        // painted wooden skirting board
constexpr float kSkirtingT = 0.018f;
constexpr float kThresholdH = 0.025f;      // wooden threshold under the balcony door
constexpr float kThresholdUnderFrame = 0.01f; // runs this far under the block's door frame

// Window board (podokonnik): painted timber, nosed past the wall
constexpr float kBoardRise = 0.02f;        // top above the opening's bottom edge (covers the frame foot)
constexpr float kBoardT = 0.035f;
constexpr float kBoardOverhang = 0.05f;    // past the inner wall face
constexpr float kBoardEars = 0.05f;        // let into the reveals on each side

// Interior doors
constexpr float kLiningT = 0.03f;          // door lining (jamb) thickness
constexpr float kArchW = 0.045f;           // architrave width beyond the lining
constexpr float kArchT = 0.012f;
constexpr float kLeafT = 0.04f;            // hollow-core leaf
constexpr float kLeafGap = 0.003f;
constexpr float kThresholdStripH = 0.012f; // wooden strip on the floor in the doorway
constexpr float kStile = 0.10f, kTopRail = 0.10f, kMidRail = 0.12f, kBottomRail = 0.18f, kMidRailY = 1.0f;
constexpr float kPanelT = 0.016f;
constexpr float kHandleY = 1.0f;           // lever handle height

// Radiator MS-140-500 (GOST 8690): 500 mm between nipple centres, 140 mm deep, ~108 mm per section
constexpr float kRadPitch = 0.108f, kRadH = 0.588f, kRadDepth = 0.14f, kRadWallGap = 0.04f;

// Lamps
constexpr float kRoseR = 0.05f, kRoseH = 0.018f, kFlexR = 0.003f;
// Kitchen pendant: an opal (milk) glass bell on a bakelite fitter, after Soviet plafonds of about 240 mm
// diameter, 245 mm height and a 100 mm fitter neck (report, sources 17-18). Glass is transparent geometry,
// which the lamp's shadow cube does not draw: the light leaves the shade in every direction, upward onto the
// ceiling too, and shaders/interior_mat.hlsli makes the glass glow (kGlasswareOpal).
constexpr float kShadeRimR = 0.12f, kShadeNeckR = 0.05f, kShadeH = 0.245f, kShadeRimBelowBulb = 0.155f, kShadeWall = 0.003f;
constexpr float kFitterH = 0.018f;         // bakelite fitter ring gripping the glass neck
constexpr float kBulbR = 0.028f;           // inside the lamp-shadow near plane (0.03 m): the glass casts no shadow
constexpr float kSocketR = 0.018f;

constexpr float kPlantTowardGlass = 0.35f; // squash of leaf spread toward the pane (z-) on a sill
constexpr int kRoundSides = 20;            // facets on small round objects
constexpr int kPipeSides = 8;
} // namespace

V3 Colour(const Config& cfg, const char* key, V3 def)
{
    float3 c = cfg.Vec3("interior", key, {def.x, def.y, def.z});
    return {c.x, c.y, c.z};
}

Look MakeLook(uint32_t mat, V3 albedo, float rough, int pattern)
{
    Look l;
    l.material = mat;
    l.albedo = albedo;
    l.rough = rough;
    l.pattern = pattern;
    return l;
}

// ------------------------------------------------------------------------------------------ shell
void BuildShell(Kit& k, const FlatPlan& plan, int roomIndex, const ShellLooks& looks)
{
    const Room& R = plan.rooms[static_cast<size_t>(roomIndex)];
    const V3 mn = R.inner.mn, mx = R.inner.mx;
    std::vector<const Opening*> front, back;
    for (const Opening& o : plan.openings)
        if (o.room == roomIndex) (o.wall == 0 ? front : back).push_back(&o);

    const float cell = k.CellSize();
    // The finish sits on a slab. Extend it into the wall edges so openings and skirting meet it.
    const float slab = 0.04f;
    k.Use(looks.floor);
    k.UvAt(mn);
    k.Box({mn.x - slab, mn.y - slab, mn.z - slab}, {mx.x + slab, mn.y, mx.z + slab});
    k.Use(looks.ceiling);
    k.Box({mn.x - slab, mx.y, mn.z - slab}, {mx.x + slab, mx.y + slab, mx.z + slab});

    // A shared grid puts the wall faces and the opening returns on the same edges.
    auto wall = [&](float nearZ, float farZ, V3 inward, const std::vector<const Opening*>& openings) {
        std::vector<float> xs{mn.x - slab * 0.5f, mx.x + slab * 0.5f}, ys{mn.y, mx.y};
        std::vector<Hole> holes;
        for (const Opening* o : openings)
        {
            const Box3& b = o->box;
            const float bottom = o->floorLevel ? mn.y : b.mn.y + kBoardRise - kBoardT;
            xs.insert(xs.end(), {b.mn.x, b.mx.x});
            ys.insert(ys.end(), {bottom, b.mx.y});
            holes.push_back({{b.mn.x, bottom, nearZ}, {b.mx.x, b.mx.y, nearZ}});
        }
        for (auto* lines : {&xs, &ys})
        {
            std::sort(lines->begin(), lines->end());
            lines->erase(std::unique(lines->begin(), lines->end()), lines->end());
        }
        const int nx = static_cast<int>(xs.size()) - 1, ny = static_cast<int>(ys.size()) - 1;
        auto solid = [&](int i, int j) {
            if (i < 0 || i >= nx || j < 0 || j >= ny) return false;
            const float x = 0.5f * (xs[i] + xs[i + 1]), y = 0.5f * (ys[j] + ys[j + 1]);
            return std::none_of(holes.begin(), holes.end(), [&](const Hole& h) {
                return x > h.a.x && x < h.b.x && y > h.a.y && y < h.b.y;
            });
        };
        k.UvAt(mn);
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i)
            {
                if (!solid(i, j)) continue;
                const float x = xs[i], X = xs[i + 1], y = ys[j], Y = ys[j + 1];
                k.Use(looks.walls);
                k.Rect({x, y, nearZ}, {X, Y, nearZ}, inward);
                k.Rect({x, y, farZ}, {X, Y, farZ}, -inward);
                k.Use(looks.reveal);
                if (!solid(i - 1, j)) k.Rect({x, y, nearZ}, {x, Y, farZ}, {-1, 0, 0});
                if (!solid(i + 1, j)) k.Rect({X, y, nearZ}, {X, Y, farZ}, {1, 0, 0});
                if (!solid(i, j - 1)) k.Rect({x, y, nearZ}, {X, y, farZ}, -kUp);
                if (!solid(i, j + 1)) k.Rect({x, Y, nearZ}, {X, Y, farZ}, kUp);
            }
    };
    const float frontZ = front.empty() ? mn.z - slab : front.front()->revealFrom;
    const float backZ = back.empty() ? mx.z + slab : back.front()->box.mx.z;
    wall(mn.z, frontZ, {0, 0, 1}, front);
    wall(mx.z, backZ, {0, 0, -1}, back);
    k.Use(looks.walls);
    k.Box({mn.x - slab, mn.y - slab * 0.5f, mn.z - slab * 0.5f},
          {mn.x, mx.y + slab * 0.5f, mx.z + slab * 0.5f});
    k.Box({mx.x, mn.y - slab * 0.5f, mn.z - slab * 0.5f},
          {mx.x + slab, mx.y + slab * 0.5f, mx.z + slab * 0.5f});

    // Pack the sill under the frame, where the board goes past the wall's inner reveal.
    for (const Opening* o : front)
    {
        const Box3& b = o->box;
        if (!o->floorLevel)
        {
            const float boardBottom = b.mn.y + kBoardRise - kBoardT;
            const float bedDepth = 0.03f, lap = 0.003f;
            k.Use(looks.reveal);
            k.Box({b.mn.x - lap, boardBottom - bedDepth, o->revealFrom - bedDepth},
                  {b.mx.x + lap, boardBottom, o->revealFrom + lap});
            continue;
        }
        // The timber threshold spans the balcony door's frame and the room floor.
        Look th = looks.skirting;
        th.material = MAT_WOOD;
        k.Use(th);
        k.Box({b.mn.x, b.mn.y, o->revealFrom - kThresholdUnderFrame},
              {b.mx.x, b.mn.y + kThresholdH, mn.z});
    }

    // Skirting boards, broken at floor-level openings.
    k.Use(looks.skirting);
    k.Cell(0.5f);
    auto runX = [&](float z0, float z1, const std::vector<const Opening*>& os) {
        std::vector<std::pair<float, float>> gaps;
        for (const Opening* o : os)
            if (o->floorLevel || o->box.mn.y <= mn.y + 1e-3f) gaps.push_back({o->box.mn.x, o->box.mx.x});
        std::sort(gaps.begin(), gaps.end());
        float x = mn.x;
        for (auto [g0, g1] : gaps)
        {
            if (g0 - x > 0.02f) k.Box({x, mn.y, z0}, {g0, mn.y + kSkirtingH, z1});
            x = std::max(x, g1);
        }
        if (mx.x - x > 0.02f) k.Box({x, mn.y, z0}, {mx.x, mn.y + kSkirtingH, z1});
    };
    runX(mn.z, mn.z + kSkirtingT, front);
    runX(mx.z - kSkirtingT, mx.z, back);
    k.Box({mn.x, mn.y, mn.z + kSkirtingT}, {mn.x + kSkirtingT, mn.y + kSkirtingH, mx.z - kSkirtingT});
    k.Box({mx.x - kSkirtingT, mn.y, mn.z + kSkirtingT}, {mx.x, mn.y + kSkirtingH, mx.z - kSkirtingT});
    k.Cell(cell);
}

float WindowBoard(Kit& k, const std::string& name, float x0, float x1, float yBottom, float zFrame, float zWall,
                  const Look& look)
{
    const float top = yBottom + kBoardRise;
    k.Begin(name, "fixture");
    k.Use(look);
    k.UvAt({x0, top, zFrame});
    k.Box({x0 - kBoardEars, top - kBoardT, zFrame}, {x1 + kBoardEars, top, zWall + kBoardOverhang});
    k.End();
    return top;
}

// ------------------------------------------------------------------------------------------ doors
void InteriorDoor(Kit& k, const DoorSpec& d)
{
    const float y0 = d.y0, y1 = d.y0 + d.height;
    const float zf = d.zFace;               // room side; the wall runs to zf + thick (room at smaller z)
    const float zb = zf + d.thick;
    const float cell = k.CellSize();
    k.Cell(0.4f);

    k.Begin(d.name + "_frame", "fixture");
    k.Use(d.frame);
    // The lining keys into the jamb and head. The inner opening stays at the leaf dimensions.
    const float bed = 0.003f;
    k.Box({d.x0 - bed, y0, zf - bed}, {d.x0 + kLiningT, y1 + bed, zb + bed});
    k.Box({d.x1 - kLiningT, y0, zf - bed}, {d.x1 + bed, y1 + bed, zb + bed});
    k.Box({d.x0 + kLiningT, y1 - kLiningT, zf - bed}, {d.x1 - kLiningT, y1 + bed, zb + bed});
    // low threshold strip between the jambs (closes the gap under the leaf)
    k.Box({d.x0 + kLiningT, y0, zf}, {d.x1 - kLiningT, y0 + kThresholdStripH, zb});
    // architraves on the room side
    k.Box({d.x0 - kArchW, y0, zf - kArchT}, {d.x0 + kLiningT, y1 - kLiningT, zf}, F_PZ);
    k.Box({d.x1 - kLiningT, y0, zf - kArchT}, {d.x1 + kArchW, y1 - kLiningT, zf}, F_PZ);
    k.Box({d.x0 - kArchW, y1 - kLiningT, zf - kArchT}, {d.x1 + kArchW, y1 + kArchW, zf}, F_PZ);
    k.End();

    // Leaf: stiles and rails around a lower panel and an upper panel (frosted glass or wood).
    const float lx0 = d.x0 + kLiningT + kLeafGap, lx1 = d.x1 - kLiningT - kLeafGap;
    const float ly0 = y0 + kThresholdStripH + kLeafGap, ly1 = y1 - kLiningT - kLeafGap;
    const float lz0 = zf + 0.5f * (d.thick - kLeafT), lz1 = lz0 + kLeafT;
    const float pz0 = 0.5f * (lz0 + lz1) - 0.5f * kPanelT, pz1 = pz0 + kPanelT;
    k.Begin(d.name + "_leaf", "fixture");
    k.Use(d.leaf);
    k.UvAt({lx0, ly0, lz0});
    k.Box({lx0, ly0, lz0}, {lx0 + kStile, ly1, lz1});
    k.Box({lx1 - kStile, ly0, lz0}, {lx1, ly1, lz1});
    k.Box({lx0 + kStile, ly0, lz0}, {lx1 - kStile, ly0 + kBottomRail, lz1});
    k.Box({lx0 + kStile, ly1 - kTopRail, lz0}, {lx1 - kStile, ly1, lz1});
    const float mr0 = y0 + kMidRailY, mr1 = mr0 + kMidRail;
    k.Box({lx0 + kStile, mr0, lz0}, {lx1 - kStile, mr1, lz1});
    k.Box({lx0 + kStile, ly0 + kBottomRail, pz0}, {lx1 - kStile, mr0, pz1}, F_NY | F_PY | F_NX | F_PX);
    if (d.glazed) k.Use(d.glass);
    k.Box({lx0 + kStile, mr1, pz0}, {lx1 - kStile, ly1 - kTopRail, pz1}, F_NY | F_PY | F_NX | F_PX);
    k.End();

    // Lever handle on the room side, on the latch stile; two hinges on the other.
    const float latchX = d.hingeAtX1 ? lx0 + 0.05f : lx1 - 0.05f;
    const float toHinge = d.hingeAtX1 ? 1.0f : -1.0f;
    const float hy = y0 + kHandleY;
    k.Begin(d.name + "_handle", "fixture");
    k.Use(d.handle);
    k.Box({latchX - 0.02f, hy - 0.09f, lz0 - 0.006f}, {latchX + 0.02f, hy + 0.07f, lz0});
    k.Tube({{latchX, hy, lz0 - 0.006f}, {latchX, hy, lz0 - 0.05f}, {latchX + toHinge * 0.11f, hy, lz0 - 0.055f}}, 0.008f,
           kPipeSides);
    k.End();
    const float hingeX = d.hingeAtX1 ? lx1 + kLeafGap * 0.5f : lx0 - kLeafGap * 0.5f;
    k.Begin(d.name + "_hinges", "fixture");
    k.Use(d.handle);
    for (float hy2 : {y0 + 0.25f, y1 - 0.30f})
        k.Lathe({hingeX, hy2, lz0 - 0.004f}, {{0, 0}, {0.007f, 0}, {0.007f, 0.09f}, {0, 0.09f}}, 8);
    k.End();
    k.Cell(cell);
}

// ------------------------------------------------------------------------------------------ radiator
Box3 Radiator(Kit& k, const std::string& name, float xc, float yb, float zw, int n, const Look& look)
{
    const float x0 = xc - 0.5f * kRadPitch * static_cast<float>(n);
    const float za = zw + kRadWallGap, zz = za + kRadDepth;
    const float cell = k.CellSize();
    k.Cell(0.3f);
    k.Begin(name, "fixture");
    k.Use(look);
    k.UvAt({x0, yb, za});
    const float hub = 0.085f;
    for (int i = 0; i < n; ++i)
    {
        const float xs = x0 + kRadPitch * static_cast<float>(i);
        const uint32_t inner = (i > 0 ? F_NX : 0u) | (i + 1 < n ? F_PX : 0u);
        // nipple hubs top and bottom, joined to the neighbours
        k.Box({xs, yb, za + 0.035f}, {xs + kRadPitch, yb + hub, zz - 0.035f}, inner);
        k.Box({xs, yb + kRadH - hub, za + 0.035f}, {xs + kRadPitch, yb + kRadH, zz - 0.035f}, inner);
        // two oval-ish columns and the web between them
        const float cx0 = xs + 0.016f, cx1 = xs + kRadPitch - 0.016f;
        // the columns are deeper than the hubs (31 mm proud on each side), so their ends stay closed
        k.Box({cx0, yb + hub, za + 0.004f}, {cx1, yb + kRadH - hub, za + 0.058f});
        k.Box({cx0, yb + hub, zz - 0.058f}, {cx1, yb + kRadH - hub, zz - 0.004f});
        k.Box({xs + 0.042f, yb + hub, za + 0.058f}, {xs + kRadPitch - 0.042f, yb + kRadH - hub, zz - 0.058f}, F_NY | F_PY);
    }
    // two wall hooks under the top hubs
    for (int i : {1, n - 2})
    {
        const float xs = x0 + kRadPitch * static_cast<float>(std::max(i, 0)) + 0.5f * kRadPitch;
        k.Box({xs - 0.012f, yb + kRadH - hub - 0.03f, zw}, {xs + 0.012f, yb + kRadH - hub, za + 0.035f}, F_NZ);
    }
    k.End();
    k.Cell(cell);
    return {{x0, yb, zw}, {x0 + kRadPitch * static_cast<float>(n), yb + kRadH, zz}};
}

// ------------------------------------------------------------------------------------------ lamps
V3 PendantLamp(Kit& k, const std::string& name, V3 ceil, float drop, const Look& shade, const Look& flex)
{
    const V3 bulb = ceil - V3{0, drop, 0};
    const float rimY = bulb.y - kShadeRimBelowBulb, neckY = rimY + kShadeH;
    k.Begin(name, "fixture");
    k.Use(flex);
    k.Lathe(ceil - V3{0, kRoseH, 0}, {{0, 0}, {kRoseR, 0}, {kRoseR, kRoseH * 0.6f}, {kRoseR * 0.7f, kRoseH}}, kRoundSides);
    k.Tube({ceil - V3{0, kRoseH, 0}, {ceil.x, neckY + kFitterH, ceil.z}}, kFlexR, 6);
    // bakelite socket from the fitter down to the bulb neck, and the fitter ring that grips the glass neck
    k.Lathe({bulb.x, bulb.y + 0.04f, bulb.z}, {{0, 0}, {kSocketR, 0}, {kSocketR, neckY - bulb.y - 0.04f}, {0, neckY - bulb.y - 0.04f}},
            12);
    k.Lathe({bulb.x, neckY - 0.004f, bulb.z},
            {{0, 0}, {kShadeNeckR + 0.002f, 0}, {kShadeNeckR + 0.006f, 0.004f}, {kShadeNeckR + 0.006f, kFitterH}, {kSocketR, kFitterH + 0.002f},
             {0, kFitterH + 0.002f}},
            kRoundSides);
    // opal glass bell, open below: outside surface up from the rim, rolled lip at the neck, inside surface down
    k.Use(shade);
    const float w = kShadeWall;
    std::vector<RY> prof;
    const int n = 10;
    for (int i = 0; i <= n; ++i)
    {   // a bell: nearly straight skirt, rounded shoulder into the neck
        const float s = static_cast<float>(i) / static_cast<float>(n);
        const float r = kShadeNeckR + (kShadeRimR - kShadeNeckR) * std::sqrt(std::max(0.0f, 1.0f - s * s * s));
        prof.push_back({r, s * (kShadeH - 0.012f)});
    }
    prof.push_back({kShadeNeckR, kShadeH});
    prof.push_back({kShadeNeckR - w, kShadeH});
    for (int i = n; i >= 0; --i)
    {
        const float s = static_cast<float>(i) / static_cast<float>(n);
        const float r = kShadeNeckR + (kShadeRimR - kShadeNeckR) * std::sqrt(std::max(0.0f, 1.0f - s * s * s));
        prof.push_back({r - w, s * (kShadeH - 0.012f) + (i == 0 ? 0.002f : 0.0f)});
    }
    prof.push_back({kShadeRimR, 0.0f});
    k.Lathe({bulb.x, rimY, bulb.z}, prof, 32);
    // the bulb: glass globe and neck (MAT_BULB glows with the light's channel)
    Look b = flex;
    b.material = MAT_BULB;
    b.albedo = {0.9f, 0.86f, 0.78f};
    b.rough = 0.3f;
    k.Use(b);
    std::vector<RY> bp;
    for (int i = 0; i <= 8; ++i)
    {
        float a = -0.5f * kPi + kPi * 0.8f * static_cast<float>(i) / 8.0f;   // up to 54 degrees above the equator
        bp.push_back({kBulbR * std::cos(a), kBulbR * std::sin(a)});
    }
    bp.front().r = 0;
    bp.push_back({0.012f, 0.055f});
    bp.push_back({0, 0.055f});
    k.Lathe(bulb, bp, 16);
    k.End();
    return bulb;
}

V3 Chandelier(Kit& k, const std::string& name, V3 ceil, float drop, const Look& metal, const Look& glass, uint64_t seed)
{
    const V3 hub = ceil - V3{0, drop, 0};
    const float a0 = Hash01(seed, 3) * 2.0f * kPi;
    k.Begin(name, "fixture");
    k.Use(metal);
    k.Lathe(ceil - V3{0, 0.03f, 0}, {{0, 0}, {0.06f, 0}, {0.06f, 0.02f}, {0.04f, 0.03f}}, kRoundSides);
    k.Tube({ceil - V3{0, 0.03f, 0}, hub + V3{0, 0.03f, 0}}, 0.007f, 8);
    k.Lathe(hub - V3{0, 0.04f, 0}, {{0, 0}, {0.03f, 0.01f}, {0.035f, 0.04f}, {0.02f, 0.07f}, {0, 0.07f}}, 16);
    std::vector<V3> cups;
    for (int i = 0; i < 3; ++i)
    {
        const float a = a0 + 2.0f * kPi * static_cast<float>(i) / 3.0f;
        const V3 d{std::cos(a), 0, std::sin(a)};
        const V3 tip = hub + d * 0.24f + V3{0, 0.02f, 0};
        k.Use(metal);
        k.Tube({hub, hub + d * 0.1f - V3{0, 0.05f, 0}, hub + d * 0.2f - V3{0, 0.04f, 0}, tip}, 0.006f, 8);
        // bulb holder cup
        k.Lathe(tip, {{0, 0}, {0.022f, 0}, {0.022f, 0.03f}, {0, 0.03f}}, 12);
        cups.push_back(tip + V3{0, 0.03f, 0});
    }
    // bulbs, then the glass tulips around them (transparent, drawn in emission order)
    Look b = metal;
    b.material = MAT_BULB;
    b.albedo = {0.9f, 0.86f, 0.78f};
    b.rough = 0.3f;
    k.Use(b);
    for (const V3& c : cups)
    {
        std::vector<RY> prof{{0, 0}, {0.009f, 0}, {0.009f, 0.02f}};
        for (int i = 1; i <= 8; ++i)
        {
            float a = -0.5f * kPi + kPi * static_cast<float>(i) / 8.0f;
            prof.push_back({0.022f * std::cos(a), 0.045f + 0.022f * std::sin(a)});
        }
        prof.back().r = 0;
        k.Lathe(c, prof, 12);
    }
    k.Use(glass);
    for (const V3& c : cups)
    {
        const float t = 0.0025f;
        k.Lathe(c - V3{0, 0.005f, 0},
                {{0.024f, 0}, {0.04f, 0.04f}, {0.06f, 0.10f}, {0.066f, 0.115f}, {0.066f - t, 0.115f}, {0.06f - t, 0.10f},
                 {0.04f - t, 0.04f}, {0.024f - t, 0.003f}, {0.024f - t, 0}, {0.024f, 0}},
                kRoundSides);
    }
    k.End();
    return hub;
}

// ------------------------------------------------------------------------------------------ curtains
void Drape(Kit& k, float x0, float x1, float yTop, float yBottom, float zc, float gather, float foldW, const Look& look,
           uint64_t seed)
{
    const float width = x1 - x0, height = yTop - yBottom;
    const float amp = foldW * (0.30f + 0.45f * gather);
    const int nu = std::max(8, static_cast<int>(std::ceil(width / foldW * 10.0f)));
    const int nv = std::max(4, static_cast<int>(std::ceil(height / 0.12f)));
    const float ph = Hash01(seed, 1) * 2.0f * kPi;
    const float sway = (Hash01(seed, 2) - 0.5f) * 0.04f;
    const bool tulle = look.material == MAT_GLASSWARE;
    auto P = [&](float u, float v) {
                const float x = x0 + u * width + sway * v * v * (u - 0.5f) * 2.0f;
                // pleats of uneven width (phase warped by a slow wave), gathered tight at the heading and
                // opening toward the hem; the hem sags between pleats and dips at the leading edge
                const float s = u * width;
                const float warp = 0.35f * foldW * std::sin(2.0f * kPi * s / (foldW * 3.1f) + ph * 2.3f);
                const float pleat = std::sin(2.0f * kPi * (s + warp) / foldW + ph);
                const float soft = pleat * (1.0f - 0.25f * pleat * pleat);   // rounded crests, not creases
                const float depth = amp * (0.55f + 0.45f * v) * (0.8f + 0.2f * std::sin(2.0f * kPi * s / (foldW * 1.7f) + ph * 0.7f));
                const float z = zc + depth * (soft + 0.25f * std::sin(2.0f * kPi * s / (foldW * 2.7f) + ph * 1.7f));
                const float hem = v > 0.9f ? (v - 0.9f) * 10.0f : 0.0f;
                const float y = yTop - v * height + hem * (0.012f * (1.0f - pleat) + 0.01f * (1.0f - u));
                return V3{x, y, z};
            };
    // the folds are not symmetric about zc; shift them so the curtain's extent is centred on its rod line
    float zMin = 1e30f, zMax = -1e30f;
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i)
        {
            const float z = P(static_cast<float>(i) / static_cast<float>(nu), static_cast<float>(j) / static_cast<float>(nv)).z;
            zMin = std::min(zMin, z);
            zMax = std::max(zMax, z);
        }
    const float dz = zc - 0.5f * (zMin + zMax);
    k.Use(look);
    k.Sheet(nu, nv, tulle ? 0.0f : 0.0025f, [&](float u, float v) { return P(u, v) + V3{0, 0, dz}; }, {0, 0, 1}, tulle);
}

void CurtainRod(Kit& k, const std::string& name, float x0, float x1, float y, float zWall, const Look& look, float standoff,
                float innerStandoff)
{
    const float zr = zWall + standoff;
    k.Begin(name, "fixture");
    k.Use(look);
    k.Tube({{x0, y, zr}, {x1, y, zr}}, 0.011f, 10);
    if (innerStandoff > 0.0f)
    {   // thinner inner rod for the net curtain, carried by the same brackets, with turned end knobs
        const float zi = zWall + innerStandoff;
        k.Tube({{x0 + 0.03f, y, zi}, {x1 - 0.03f, y, zi}}, 0.008f, 8);
        k.Lathe({x0 + 0.03f, y, zi}, {-1, 0, 0}, {0, 1, 0}, {{0, 0}, {0.012f, 0.006f}, {0.012f, 0.018f}, {0, 0.024f}}, 8);
        k.Lathe({x1 - 0.03f, y, zi}, {1, 0, 0}, {0, 1, 0}, {{0, 0}, {0.012f, 0.006f}, {0.012f, 0.018f}, {0, 0.024f}}, 8);
    }
    for (float x : {x0 + 0.06f, x1 - 0.06f})
        k.Box({x - 0.01f, y - 0.012f, zWall}, {x + 0.01f, y + 0.012f, zr}, F_NZ);
    k.Lathe({x0, y, zr}, {-1, 0, 0}, {0, 1, 0}, {{0, 0}, {0.018f, 0.01f}, {0.018f, 0.03f}, {0, 0.04f}}, 10);
    k.Lathe({x1, y, zr}, {1, 0, 0}, {0, 1, 0}, {{0, 0}, {0.018f, 0.01f}, {0.018f, 0.03f}, {0, 0.04f}}, 10);
    k.End();
}

// ------------------------------------------------------------------------------------------ small objects
void Jar(Kit& k, const std::string& name, V3 base, float r, float h, const Look& glass, const Look& contents, const Look& lid,
         float fill)
{
    const float t = 0.003f, neck = r * 0.82f;
    k.Begin(name, "furniture");
    // contents first, then the glass around them (transparent surfaces draw in emission order)
    k.Use(contents);
    const float ch = std::min(fill * h, h - 0.04f);
    k.Lathe(base + V3{0, t, 0}, {{0, 0}, {r - t - 0.001f, 0}, {r - t - 0.001f, ch}, {0, ch}}, kRoundSides);
    k.Use(glass);
    k.Lathe(base, {{0, 0}, {r - 0.004f, 0}, {r, 0.006f}, {r, h - 0.035f}, {neck, h - 0.012f}, {neck, h}, {neck - t, h},
                   {neck - t, h - 0.012f}, {r - t, h - 0.035f}, {r - t, t + 0.002f}, {0, t}},
            kRoundSides);
    k.Use(lid);
    k.Lathe(base + V3{0, h - 0.014f, 0}, {{neck + 0.0015f, 0}, {neck + 0.0035f, 0}, {neck + 0.0035f, 0.016f}, {neck - 0.004f, 0.018f}, {0, 0.018f}},
            kRoundSides);
    k.End();
}

namespace {
// Clay pot with a rolled rim and soil; returns the soil surface height above the base.
float Pot(Kit& k, V3 base, float rBottom, float rTop, float h, const Look& pot, const Look& soil)
{
    const float t = 0.007f, lip = 0.018f;
    k.Use(pot);
    k.Lathe(base, {{0, 0}, {rBottom, 0}, {rTop, h - lip}, {rTop + 0.006f, h - lip}, {rTop + 0.006f, h}, {rTop - t, h},
                   {rTop - t, h - 0.03f}, {rBottom - t, t}, {0, t}},
            kRoundSides);
    const float soilY = h - 0.03f;
    k.Use(soil);
    k.Lathe(base + V3{0, soilY - 0.002f, 0}, {{rTop - t + 0.0005f, 0}, {rTop - t + 0.0005f, 0.002f}, {0.0f, 0.004f}}, kRoundSides);
    return soilY;
}
} // namespace

void PotPlantAloe(Kit& k, const std::string& name, V3 base, const Look& pot, const Look& soil, const Look& leaf, uint64_t seed)
{
    k.Begin(name, "furniture");
    const float soilY = Pot(k, base, 0.04f, 0.055f, 0.10f, pot, soil);
    k.Use(leaf);
    const int n = 9;
    for (int i = 0; i < n; ++i)
    {
        const float a = 2.0f * kPi * (static_cast<float>(i) + 0.4f * Hash01(seed, 10, static_cast<uint64_t>(i))) / static_cast<float>(n);
        const float tilt = 0.25f + 0.55f * Hash01(seed, 11, static_cast<uint64_t>(i));       // radians from vertical
        const float len = 0.13f + 0.08f * Hash01(seed, 12, static_cast<uint64_t>(i));
        const float w0 = 0.022f + 0.006f * Hash01(seed, 13, static_cast<uint64_t>(i));
        // aloes grown on a sill fan out along the window; leaves toward the glass stay short of it (the squash
        // scales the leaf's reach, so no leaf gets closer to the pane than kPlantTowardGlass of its length)
        const V3 o{std::cos(a), 0, std::sin(a) * (std::sin(a) < 0.0f ? kPlantTowardGlass : 0.55f)};
        const V3 out = Normalize(o);
        const float reach = Length(o);
        const V3 side = Cross(kUp, out);
        const V3 root = base + V3{0, soilY - 0.01f, 0} + out * 0.008f;
        k.Sheet(3, 8, 0.0015f,
                [&](float u, float v) {
                    const float ang = tilt * (0.4f + 0.9f * v);
                    const V3 dir = Normalize(kUp * std::cos(ang) + out * (std::sin(ang) * reach));
                    const V3 c = root + dir * (len * v) + out * (0.015f * reach * v * v);
                    const float w = w0 * std::pow(1.0f - 0.92f * v, 0.8f) + 0.0015f;
                    const V3 nrm = Normalize(Cross(side, dir));
                    return c + side * ((u - 0.5f) * w) - nrm * (0.25f * w * (1.0f - 4.0f * (u - 0.5f) * (u - 0.5f))); // channelled leaf
                },
                out);
    }
    k.End();
}

void PotPlantGeranium(Kit& k, const std::string& name, V3 base, const Look& pot, const Look& soil, const Look& leafL,
                      const Look& flower, uint64_t seed)
{
    k.Begin(name, "furniture");
    const float soilY = Pot(k, base, 0.045f, 0.062f, 0.11f, pot, soil);
    const int n = 7;
    for (int i = 0; i < n; ++i)
    {
        const uint64_t h = static_cast<uint64_t>(i);
        const float a = 2.0f * kPi * (static_cast<float>(i) + 0.5f * Hash01(seed, 20, h)) / static_cast<float>(n);
        const V3 o{std::cos(a), 0, std::sin(a) * (std::sin(a) < 0.0f ? kPlantTowardGlass * 0.7f : 0.5f)};
        const V3 out = Normalize(o);
        const float reach = (0.04f + 0.05f * Hash01(seed, 21, h)) * Length(o);
        const float rise = 0.07f + 0.10f * Hash01(seed, 22, h);
        const V3 root = base + V3{0, soilY - 0.01f, 0} + out * 0.01f;
        const V3 tip = root + out * reach + V3{0, rise, 0};
        Look stem = leafL;
        stem.albedo = leafL.albedo * 0.8f;
        k.Use(stem);
        k.Tube({root, root + V3{0, rise * 0.5f, 0} + out * (reach * 0.3f), tip}, 0.0028f, 5);
        // round, slightly cupped leaf (an annulus so no triangle collapses at the stalk)
        const float lr = 0.032f + 0.014f * Hash01(seed, 23, h);
        const V3 ln = Normalize(kUp * 0.85f + out * 0.5f);
        const V3 lt = Normalize(Cross(ln, out)), lb = Cross(lt, ln);
        k.Use(leafL);
        k.Sheet(4, 14, 0.0008f,
                [&](float u, float v) {
                    const float rr = lr * (0.035f + 0.965f * u);
                    const float ang = (2.0f * v - 1.0f) * (kPi - 0.03f);
                    const float wav = 1.0f + 0.08f * std::sin(ang * 7.0f);
                    return tip + (lt * std::cos(ang) + lb * std::sin(ang)) * (rr * wav) + ln * (0.012f * u * u);
                },
                ln);
        if (i % 3 == 0)
        {   // a flower head on a longer stalk: a ball of small florets
            const V3 ft = tip + V3{0, 0.05f + 0.03f * Hash01(seed, 24, h), 0} - out * 0.01f;
            k.Use(stem);
            k.Tube({tip, ft}, 0.002f, 5);
            k.Use(flower);
            for (int f = 0; f < 5; ++f)
            {
                const float fa = 2.0f * kPi * static_cast<float>(f) / 5.0f + a;
                const V3 fc = ft + V3{std::cos(fa) * 0.004f, -0.005f + 0.002f * static_cast<float>(f % 2), std::sin(fa) * 0.004f};
                k.Lathe(fc, {{0, 0}, {0.003f, 0}, {0.008f, 0.003f}, {0.009f, 0.008f}, {0.005f, 0.012f}, {0, 0.013f}}, 8);
            }
        }
    }
    k.End();
}

void Cup(Kit& k, const std::string& name, V3 base, const Look& look, float yawDeg, bool smooth)
{
    const float a = yawDeg * (kPi / 180.0f);
    const V3 d{std::cos(a), 0, std::sin(a)};
    k.Begin(name, "furniture");
    k.Use(look);
    const int sides = smooth ? 32 : kRoundSides;
    k.Lathe(base, {{0, 0}, {0.065f, 0}, {0.068f, 0.004f}, {0.025f, 0.008f}, {0, 0.008f}}, sides, smooth);
    const V3 cb = base + V3{0, 0.008f, 0};
    const float t = 0.003f;
    k.Lathe(cb, {{0, 0}, {0.024f, 0}, {0.036f, 0.025f}, {0.04f, 0.065f}, {0.04f - t, 0.065f}, {0.036f - t, 0.026f}, {0.024f - t, t},
                 {0, t}},
            sides, smooth);
    k.Tube({cb + d * 0.037f + V3{0, 0.052f, 0}, cb + d * 0.058f + V3{0, 0.046f, 0}, cb + d * 0.058f + V3{0, 0.026f, 0},
            cb + d * 0.035f + V3{0, 0.02f, 0}},
           0.0035f, 6);
    k.End();
}

void Teapot(Kit& k, const std::string& name, V3 base, const Look& body, float s, float yawDeg)
{
    const float a = yawDeg * (kPi / 180.0f);
    const V3 d{std::cos(a), 0, std::sin(a)};
    k.Begin(name, "furniture");
    k.Use(body);
    k.Lathe(base, {{0, 0}, {0.05f * s, 0}, {0.075f * s, 0.035f * s}, {0.078f * s, 0.06f * s}, {0.06f * s, 0.095f * s},
                   {0.035f * s, 0.105f * s}, {0.035f * s, 0.11f * s}, {0.012f * s, 0.12f * s}, {0.012f * s, 0.13f * s}, {0, 0.132f * s}},
            kRoundSides);
    k.Tube({base + d * (0.07f * s) + V3{0, 0.04f * s, 0}, base + d * (0.11f * s) + V3{0, 0.07f * s, 0},
            base + d * (0.135f * s) + V3{0, 0.11f * s, 0}},
           0.009f * s, 8);
    k.Tube({base - d * (0.06f * s) + V3{0, 0.09f * s, 0}, base - d * (0.11f * s) + V3{0, 0.085f * s, 0},
            base - d * (0.11f * s) + V3{0, 0.045f * s, 0}, base - d * (0.072f * s) + V3{0, 0.03f * s, 0}},
           0.006f * s, 6);
    k.End();
}

// ---- armchair -----------------------------------------------------------------------------------------
// Late-Soviet wooden-armed armchair (sources in docs/agent-reports/interior.md, "Armchair"): a seat frame of
// four rails with a plywood deck and corner blocks; four tapered, splayed legs screwed into the blocks;
// a front arm post on each side rail carrying a flat arm board whose back end is let into the raked back
// upright; uprights joined by a lower back rail and a plywood back panel; a loose seat cushion on the deck
// and a back cushion fixed to the panel. Origin: floor, front edge of the arms, centre line; +x to the back.
namespace {
constexpr float kArmW = 0.62f;            // overall width (Tatra 61, Interier Praha 63-64, Jitona 60-68 cm)
constexpr float kArmTop = 0.575f;         // arm board top above the floor (53-57 cm in dealer listings)
constexpr float kArmBoardT = 0.025f, kArmBoardW = 0.055f, kArmBoardLen = 0.635f;
constexpr float kSideT = 0.03f;           // side rail / post / upright thickness across the chair
constexpr float kRailBottom = 0.255f, kRailTop = 0.325f, kRailT = 0.025f;
constexpr float kFrameFront = 0.02f, kFrameBack = 0.59f;
constexpr float kDeckT = 0.015f;
constexpr float kBlock = 0.05f, kBlockH = 0.045f;
constexpr float kLegSplay = 0.045f, kLegSplayZ = 0.04f, kLegTop = 0.017f, kLegFoot = 0.011f, kLegInBlock = 0.01f;
constexpr float kPostD = 0.035f, kPostX = 0.055f;
constexpr float kBackRakeDeg = 14.0f;     // back 104 degrees to the seat: an easy chair, not a dining chair
constexpr float kUprightBaseX = 0.575f, kUprightLen = 0.56f, kUprightD = 0.045f;
constexpr float kSeatTop = 0.42f;         // seat cushion top (TON 40-42, Tatra 39, Navratil 41 cm)
constexpr float kSeatFront = 0.005f, kSeatBack = 0.545f; // overhangs the front rail; pressed into the back cushion
constexpr float kBackCushT = 0.085f, kBackCushFrom = 0.125f, kBackCushTo = 0.575f;
constexpr float kBackPanelT = 0.012f;
constexpr float kCushionRound = 0.03f, kWoodRound = 0.004f;
} // namespace

FurnitureDesign ArmchairDesign()
{
    FurnitureDesign d;
    auto& P = d.parts;
    auto add = [&](const std::string& name, FurniturePart::Kind kind, V3 mn, V3 mx, float round) {
        FurniturePart p;
        p.name = name;
        p.kind = kind;
        p.c = (mn + mx) * 0.5f;
        p.half = (mx - mn) * 0.5f;
        p.round = round;
        P.push_back(p);
        return static_cast<int>(P.size()) - 1;
    };
    auto join = [&](int a, int b, const char* how) { d.joints.push_back({a, b, how}); };
    const float hw = 0.5f * kArmW, zs = hw - 0.5f * kArmBoardW;           // centre line of the side members
    const float zIn = zs - 0.5f * kSideT;                                 // inner face of the side members
    // seat frame
    const int railF = add("front_rail", FurniturePart::Wood, {kFrameFront, kRailBottom, -zIn - 0.0025f},
                          {kFrameFront + kRailT, kRailTop, zIn + 0.0025f}, kWoodRound);
    const int railB = add("back_rail", FurniturePart::Wood, {kFrameBack - kRailT, kRailBottom, -zIn - 0.0025f},
                          {kFrameBack, kRailTop, zIn + 0.0025f}, kWoodRound);
    const int deck = add("deck", FurniturePart::Wood, {kFrameFront + kRailT - 0.002f, kRailTop - kDeckT, -zIn},
                         {kFrameBack - kRailT + 0.002f, kRailTop, zIn}, 0.0f);
    join(deck, railF, "glue");
    join(deck, railB, "glue");
    // the rake frame: a along the upright, n toward the front, both in the x-y plane
    const float t = kBackRakeDeg * (kPi / 180.0f);
    const V3 a{std::sin(t), std::cos(t), 0}, n{-std::cos(t), std::sin(t), 0}, base{kUprightBaseX, kRailBottom, 0};
    auto raked = [&](const std::string& name, FurniturePart::Kind kind, float s0, float s1, float n0, float n1, float zh, float round) {
        FurniturePart p;
        p.name = name;
        p.kind = kind;
        p.c = base + a * (0.5f * (s0 + s1)) + n * (0.5f * (n0 + n1));
        p.ax = n * -1.0f;   // +x of the part toward the back, like the chair
        p.ay = a;
        p.az = {0, 0, 1};
        p.half = {0.5f * (n1 - n0), 0.5f * (s1 - s0), zh};
        p.round = round;
        P.push_back(p);
        return static_cast<int>(P.size()) - 1;
    };
    const float hd = 0.5f * kUprightD;
    const int backRail = raked("lower_back_rail", FurniturePart::Wood, 0.05f, kBackCushFrom, -hd, hd, zIn + 0.0025f, kWoodRound);
    const int panel = raked("back_panel", FurniturePart::Wood, 0.12f, kUprightLen, -hd, -hd + kBackPanelT, zIn + 0.0025f, 0.0f);
    join(backRail, railB, "dowel");
    for (int side = -1; side <= 1; side += 2)
    {
        const float sg = static_cast<float>(side), z = sg * zs;
        const char* sn = side < 0 ? "_l" : "_r";
        const int rail = add(std::string("side_rail") + sn, FurniturePart::Wood, {kFrameFront, kRailBottom, z - 0.5f * kSideT},
                             {kFrameBack, kRailTop, z + 0.5f * kSideT}, kWoodRound);
        join(rail, railF, "dowel");
        join(rail, railB, "dowel");
        join(rail, deck, "glue");
        const int post = add(std::string("arm_post") + sn, FurniturePart::Wood, {kPostX, kRailTop - 0.01f, z - 0.5f * kSideT},
                             {kPostX + kPostD, kArmTop - kArmBoardT + 0.005f, z + 0.5f * kSideT}, kWoodRound);
        join(post, rail, "dowel");
        const int arm = add(std::string("arm") + sn, FurniturePart::Wood, {0.0f, kArmTop - kArmBoardT, z - 0.5f * kArmBoardW},
                            {kArmBoardLen, kArmTop, z + 0.5f * kArmBoardW}, 0.008f);
        join(arm, post, "dowel");
        FurniturePart up;
        up.name = std::string("back_upright") + sn;
        up.kind = FurniturePart::Wood;
        up.c = base + a * (0.5f * kUprightLen) + V3{0, 0, z};
        up.ax = n * -1.0f;
        up.ay = a;
        up.half = {hd, 0.5f * kUprightLen, 0.5f * kSideT};
        up.round = kWoodRound;
        P.push_back(up);
        const int upright = static_cast<int>(P.size()) - 1;
        join(upright, rail, "screw");
        join(arm, upright, "dowel");
        join(backRail, upright, "dowel");
        join(panel, upright, "glue");
        // corner blocks and legs
        for (int fb = 0; fb < 2; ++fb)
        {
            const bool front = fb == 0;
            const float bx0 = front ? kFrameFront + kRailT : kFrameBack - kRailT - kBlock;
            const float bz0 = side < 0 ? -zIn : zIn - kBlock;
            const std::string where = std::string(front ? "_front" : "_back") + sn;
            const int block = add("corner_block" + where, FurniturePart::Wood, {bx0, kRailBottom, bz0},
                                  {bx0 + kBlock, kRailBottom + kBlockH, bz0 + kBlock}, 0.0f);
            join(block, rail, "glue");
            join(block, front ? railF : railB, "glue");
            const V3 top{bx0 + 0.5f * kBlock, kRailBottom + kLegInBlock, bz0 + 0.5f * kBlock};
            V3 foot{top.x + (front ? -kLegSplay : kLegSplay), 0.0f, top.z + sg * kLegSplayZ};
            const V3 axis = Normalize(top - foot);
            foot.y = kLegFoot * std::sqrt(std::max(0.0f, 1.0f - axis.y * axis.y)); // the foot's rim, not its centre, meets the floor
            FurniturePart leg;
            leg.name = "leg" + where;
            leg.kind = FurniturePart::Leg;
            leg.ay = Normalize(top - foot);
            leg.ax = Normalize(Cross(leg.ay, {0, 0, 1}));
            leg.az = Cross(leg.ax, leg.ay);
            leg.c = (top + foot) * 0.5f;
            leg.half = {kLegTop, 0.5f * Length(top - foot), kLegTop};
            leg.r0 = kLegTop;
            leg.r1 = kLegFoot;
            P.push_back(leg);
            join(static_cast<int>(P.size()) - 1, block, "screw");
        }
    }
    // upholstery
    const int seat = add("seat_cushion", FurniturePart::Upholstery, {kSeatFront, kRailTop, -zIn + 0.0025f},
                         {kSeatBack, kSeatTop, zIn - 0.0025f}, kCushionRound);
    join(seat, deck, "rests");
    const float pf = -hd + kBackPanelT;   // front face of the panel
    const int back = raked("back_cushion", FurniturePart::Upholstery, kBackCushFrom, kBackCushTo, pf, pf + kBackCushT,
                           zIn - 0.0025f, kCushionRound);
    join(back, panel, "glue");
    join(back, backRail, "rests");
    join(seat, back, "rests");
    d.seatHeight = kSeatTop;
    d.seatDepth = kSeatBack - kSeatFront;
    d.seatWidth = 2.0f * d.parts[static_cast<size_t>(seat)].half.z;
    d.armHeight = kArmTop;
    d.betweenArms = 2.0f * (zs - 0.5f * kArmBoardW);
    d.backRakeDeg = kBackRakeDeg;
    return d;
}

void EmitFurniture(Kit& k, const std::string& name, const FurnitureDesign& d, V3 origin, V3 back, const Look& wood,
                   const Look& upholstery)
{
    back = Normalize(V3{back.x, 0, back.z});
    const V3 side = Cross(back, kUp);
    auto P = [&](V3 p) { return origin + back * p.x + kUp * p.y + side * p.z; };
    auto D = [&](V3 v) { return back * v.x + kUp * v.y + side * v.z; };
    const float cell = k.CellSize();
    k.Cell(0.12f);   // cushions resolve their contact shadows along the flat faces
    k.Begin(name, "furniture");
    for (const FurniturePart& p : d.parts)
    {
        k.Use(p.kind == FurniturePart::Upholstery ? upholstery : wood);
        if (p.kind == FurniturePart::Leg)
            k.Tube({P(p.c + p.ay * p.half.y), P(p.c - p.ay * p.half.y)}, {p.r0, p.r1}, 12);
        else
            k.RoundBox(P(p.c), D(p.ax), D(p.ay), D(p.az), p.half, p.round, p.kind == FurniturePart::Upholstery ? 4 : 2);
    }
    k.End();
    k.Cell(cell);
}

void Stool(Kit& k, const std::string& name, V3 c, float seatH, float seat, float yawDeg, const Look& wood, const Look& top)
{
    const float a = yawDeg * (kPi / 180.0f);
    const V3 ax{std::cos(a), 0, -std::sin(a)}, az{std::sin(a), 0, std::cos(a)};
    auto at = [&](float x, float y, float z) { return c + ax * x + V3{0, y, 0} + az * z; };
    const float legT = 0.036f, topT = 0.022f, hs = 0.5f * seat, li = hs - 0.03f;
    k.Begin(name, "furniture");
    k.Use(top);
    k.YawBox(at(0, seatH - 0.5f * topT, 0), {hs, 0.5f * topT, hs}, yawDeg);
    k.Use(wood);
    const float legH = seatH - topT;
    for (int i = 0; i < 4; ++i)
    {
        const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
        k.YawBox(at(sx * li, 0.5f * legH, sz * li), {0.5f * legT, 0.5f * legH, 0.5f * legT}, yawDeg, F_PY);
    }
    // apron under the seat and low stretchers between the legs
    const float apH = 0.06f, stH = 0.025f, stY = 0.14f, inner = li - 0.5f * legT;
    for (int s = 0; s < 2; ++s)
    {
        const float sg = s ? 1.0f : -1.0f;
        k.YawBox(at(sg * li, legH - 0.5f * apH, 0), {0.012f, 0.5f * apH, inner}, yawDeg, F_PY | F_NZ | F_PZ);
        k.YawBox(at(0, legH - 0.5f * apH, sg * li), {inner, 0.5f * apH, 0.012f}, yawDeg, F_PY | F_NX | F_PX);
        k.YawBox(at(sg * li, stY, 0), {0.011f, 0.5f * stH, inner}, yawDeg, F_NZ | F_PZ);
    }
    // H-stretcher: the cross piece joins the two side stretchers at their height, its ends against their faces
    k.YawBox(at(0, stY, 0), {li - 0.011f, 0.5f * stH, 0.011f}, yawDeg, F_NX | F_PX);
    k.End();
}

} // namespace sw::geo::interior
