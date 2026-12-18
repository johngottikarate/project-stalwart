// interior.cpp - the modelled hero flat behind the courtyard facade (interior track).
//
// BuildInteriors builds the kitchen behind the hero window and the living room behind the loggia next to
// it as real geometry (interior_kitchen.cpp, interior_living.cpp), adds their two lamps, layout records and
// markers, marks the panes in front of them VF_REAL_INTERIOR, and stores per-vertex indoor lighting data
// for shaders/interior_mat.hlsli (see "Per-vertex indoor data" below). Everything else keeps the shader's
// interior mapping. Dimensions and sources: docs/agent-reports/interior.md.
#include "geometry/interior.h"
#include "geometry/ao_bake.h"
#include "geometry/interior_rooms.h"
#include "shared/light_desc.h"
#include <cmath>
#include <cstdio>

namespace sw::geo {
namespace interior {

namespace {
// Facade geometry of block_gen.cpp the plan must match (WindowPanel / LoggiaCell).
constexpr float kWindowW = 1.5f, kWindowH = 1.45f, kSill = 0.85f;   // window panel opening
constexpr float kBlockReveal = 0.22f;                                // block_gen's reveal depth of a window panel
constexpr float kLoggiaFin = 0.14f;                                   // loggia side fin (op.u0 = u0 + fin)
constexpr float kLoggiaRevealD = 0.12f;                               // reveal depth of the loggia back wall openings
constexpr float kBalconyDoorX0 = 0.20f, kBalconyDoorX1 = 0.95f, kBalconyDoorH = 2.10f;
constexpr float kLoggiaWinX0 = 1.10f, kLoggiaWinRight = 0.20f, kLoggiaWinTop = 2.25f;

// Interior doors (leaf 0.70 kitchen / 0.80 room, plus 2 x lining)
constexpr float kKitchenDoorW = 0.77f, kRoomDoorW = 0.87f, kDoorH = 2.07f;
constexpr float kKitchenDoorFromWall = 0.10f, kRoomDoorFromWall = 0.13f;

constexpr float kEyeHeight = 1.6f;
constexpr float kDefaultLampColour[3] = {1.0f, 0.56f, 0.22f};          // incandescent, ~3300 K after white balance (linear)

// Per-vertex indoor data (VF_INDOOR, non-facade vertices; read by IndoorAmbient in interior_mat.hlsli):
//   panelPos.x  local ambient visibility (short-range bake against the flat only, 0..1)
//   panelPos.y  distance from the room's window wall (m)
//   panelSize.x indirect irradiance from the room's lamp at full power (same units as PointLight light)
//   panelSize.y approximate view factor of the window from the vertex (0..1)
float WindowViewFactor(float area, float dist) { return area / (area + kPi * dist * dist); }

float3 F3(V3 v) { return {v.x, v.y, v.z}; }
V3 V(float3 v) { return {v.x, v.y, v.z}; }
} // namespace

FlatPlan PlanFlat(const Config& cfg)
{
    FlatPlan p;
    p.enabled = cfg.Int("interior", "enabled", 0) != 0;
    if (!p.enabled) return p;
    p.block = cfg.Str("interior", "block", p.block);
    p.section = cfg.Int("interior", "section", p.section);
    p.floor = cfg.Int("interior", "floor", p.floor);
    p.kitchenBay = cfg.Int("interior", "kitchen_bay", p.kitchenBay);
    p.livingBay = cfg.Int("interior", "living_bay", p.livingBay);
    p.seed = static_cast<uint64_t>(cfg.Int("interior", "seed", static_cast<int>(p.seed)));
    p.extWall = cfg.Num("interior", "ext_wall", p.extWall);
    p.bearingWall = cfg.Num("interior", "bearing_wall", p.bearingWall);
    p.partition = cfg.Num("interior", "partition", p.partition);
    p.ceiling = cfg.Num("interior", "ceiling_height", p.ceiling);
    p.kitchenDepth = cfg.Num("interior", "kitchen_depth", p.kitchenDepth);
    p.livingDepth = cfg.Num("interior", "living_depth", p.livingDepth);
    p.livingWidth = cfg.Num("interior", "living_width", p.livingWidth);

    const std::string& b = p.block;
    p.panelW = std::max(2.0f, cfg.Num(b, "panel_width", p.panelW));
    p.floorH = cfg.Num(b, "floor_height", p.floorH);
    p.plinth = cfg.Num(b, "plinth_height", p.plinth);
    p.loggiaDepth = cfg.Num(b, "loggia_depth", p.loggiaDepth);
    const int sections = std::max(1, cfg.Int(b, "sections", 4)), bps = std::max(1, cfg.Int(b, "bays_per_section", 6));
    p.blockLength = static_cast<float>(sections * bps) * p.panelW;
    p.facingDegrees = cfg.Num(b, "facing_degrees", 0);
    const float3 o = cfg.Vec3(b, "origin", {0, 0, 0});
    p.xf = Xform::RotY(p.facingDegrees, V(o));
    p.floorY = p.plinth + static_cast<float>(p.floor) * p.floorH;
    p.bayX0K = -0.5f * p.blockLength + static_cast<float>(p.section * bps + p.kitchenBay) * p.panelW;
    p.bayX0L = -0.5f * p.blockLength + static_cast<float>(p.section * bps + p.livingBay) * p.panelW;

    const float F = p.floorY, C = F + p.ceiling, hb = 0.5f * p.bearingWall, W = p.panelW;
    Room k{"kitchen", {{p.bayX0K + hb, F, p.extWall}, {p.bayX0K + W - hb, C, p.extWall + p.kitchenDepth}}, p.extWall};
    const float lz0 = p.loggiaDepth + p.extWall;
    Room l{"living", {{p.bayX0L + hb, F, lz0}, {p.bayX0L + hb + p.livingWidth, C, lz0 + p.livingDepth}}, lz0};
    p.rooms = {k, l};

    // 0 kitchen window, 1 kitchen door, 2 balcony door, 3 living window, 4 living-room door
    const float ww = std::min(kWindowW, W * 0.6f), wx0 = p.bayX0K + 0.5f * (W - ww);
    p.openings.push_back({"kitchen_window", 0, {{wx0, F + kSill, 0}, {wx0 + ww, F + kSill + kWindowH, p.extWall}}, true, 0,
                          kBlockReveal, false});
    const float kd1 = k.inner.mx.x - kKitchenDoorFromWall;
    p.openings.push_back({"kitchen_door", 0,
                          {{kd1 - kKitchenDoorW, F, k.inner.mx.z}, {kd1, F + kDoorH, k.inner.mx.z + p.partition}}, false, 1, 0,
                          true});
    const float op0 = p.bayX0L + kLoggiaFin, op1 = p.bayX0L + W - kLoggiaFin, Ld = p.loggiaDepth;
    p.openings.push_back({"balcony_door", 1,
                          {{op0 + kBalconyDoorX0, F, Ld}, {op0 + kBalconyDoorX1, F + kBalconyDoorH, lz0}}, true, 0,
                          Ld + kLoggiaRevealD, true});
    p.openings.push_back({"living_window", 1,
                          {{op0 + kLoggiaWinX0, F + kSill, Ld}, {op1 - kLoggiaWinRight, F + kLoggiaWinTop, lz0}}, true, 0,
                          Ld + kLoggiaRevealD, false});
    const float rd0 = l.inner.mn.x + kRoomDoorFromWall;
    p.openings.push_back({"living_door", 1,
                          {{rd0, F, l.inner.mx.z}, {rd0 + kRoomDoorW, F + kDoorH, l.inner.mx.z + p.bearingWall}}, false, 1, 0,
                          true});
    return p;
}

const std::vector<std::pair<std::string, std::string>>& DeclaredContacts()
{
    // Objects that rest in, on or through each other by design (prefix match on both names).
    static const std::vector<std::pair<std::string, std::string>> kContacts = {
        {"kitchen_stool_c", "kitchen_table"},          // tucked under the table
        {"kitchen_kettle", "kitchen_stove"},           // on a pan support
        {"kitchen_gas_pipes", "kitchen_stove"},        // the hose enters the stove's back
        {"kitchen_gas_pipes", "kitchen_gas_meter"},    // meter inline on the riser
        {"kitchen_heating_pipes", "kitchen_radiator"}, // links into the radiator hubs
        {"living_heating_pipes", "living_radiator"},
        {"kitchen_curtain", "kitchen_curtain_rod"},    // drapes hang from the rod
        {"kitchen_tulle", "kitchen_curtain"},
        {"living_curtain", "living_curtain_rod"},
        {"living_tulle", "living_curtain"},
        {"kitchen_window_board", "kitchen_radiator"},  // the board's nose passes over the radiator brackets
        {"kitchen_tap", "kitchen_sink_unit"},          // spout over the bowl
        {"kitchen_tap", "kitchen_wall_cupboards"},     // handles reach under the cupboard box
        {"kitchen_bread_bin", "kitchen_base_cabinet"},
        {"kitchen_fridge_top", "kitchen_fridge"},
        {"living_crockery", "living_stenka"},          // inside the wall unit
        {"living_crystal", "living_stenka"},
        {"living_vitrine_glass", "living_stenka"},
        {"living_books", "living_stenka"},
        {"living_figurine", "living_stenka"},
        {"living_tv", "living_stenka"},
        {"living_crockery", "living_vitrine_glass"},
        {"living_crystal", "living_vitrine_glass"},
        {"living_wall_carpet", "living_sofa"},         // the sofa back leans on the carpet
        {"living_rug", "living_sofa"},
        {"living_rug", "living_armchair"},
        {"kitchen_door", "kitchen_door"},              // frame, leaf, handle, hinges of one door
        {"living_door", "living_door"},
        {"kitchen_aloe", "kitchen_window_board"},
        {"kitchen_geranium", "kitchen_window_board"},
        {"kitchen_jar", "kitchen_window_board"},
        {"kitchen_teapot", "kitchen_table"},
        {"kitchen_cup", "kitchen_table"},
        {"kitchen_sugar_bowl", "kitchen_table"},
        {"kitchen_heating_pipes", "kitchen_curtain"},  // boxes only: the riser stands beside the curtains
        {"living_heating_pipes", "living_curtain"},
        {"living_heating_pipes", "living_tulle"},
        {"living_cup", "living_stenka"},
        {"living_cup", "living_vitrine_glass"},
    };
    return kContacts;
}

namespace {

// Short-range ambient visibility of the flat's own geometry, stored in panelPos.x of every interior
// vertex: the scene bake (8 m rays) sees a closed room as almost fully occluded, which says nothing
// about corners and contact; a 1 m bake against the flat (and the block parts around it) does.
void BakeLocalAo(SceneGeometry& scene, size_t v0, size_t i0, const FlatPlan& plan, const Config& cfg)
{
    Mesh local;
    const std::vector<Vertex>& vs = scene.mesh.vertices;
    const std::vector<uint32_t>& is = scene.mesh.indices;
    std::vector<uint32_t> remap(vs.size(), UINT32_MAX);
    auto add = [&](uint32_t v) {
        if (remap[v] == UINT32_MAX)
        {
            remap[v] = static_cast<uint32_t>(local.vertices.size());
            local.vertices.push_back(vs[v]);
        }
        return remap[v];
    };
    for (size_t v = v0; v < vs.size(); ++v) add(static_cast<uint32_t>(v));

    // Block-local bounds of the flat (both rooms, the loggia and the window wall), expanded a little.
    V3 mn = plan.rooms[0].inner.mn, mx = plan.rooms[0].inner.mx;
    for (const Room& r : plan.rooms)
    {
        mn = Min(mn, r.inner.mn);
        mx = Max(mx, r.inner.mx);
    }
    mn = mn - V3{0.3f, 0.3f, 0.6f};
    mx = mx + V3{0.3f, 0.3f, 0.3f};
    auto inside = [&](const Vertex& v) {
        const V3 p = plan.xf.InvPoint(V(v.pos));
        return p.x >= mn.x && p.x <= mx.x && p.y >= mn.y && p.y <= mx.y && p.z >= mn.z && p.z <= mx.z;
    };
    auto occluder = [&](const Vertex& v) { return v.material != MAT_GLASSWARE && v.material != MAT_GLASS && v.material != MAT_BULB; };
    for (size_t t = 0; t + 2 < is.size(); t += 3)
    {
        const Vertex& a = vs[is[t]];
        if (!occluder(a)) continue;
        if (t < i0 && !(inside(a) && inside(vs[is[t + 1]]) && inside(vs[is[t + 2]]))) continue;
        for (int c = 0; c < 3; ++c) local.indices.push_back(add(is[t + static_cast<size_t>(c)]));
    }

    AoSettings ao;
    ao.rays = std::max(4, cfg.Int("interior", "ao_rays", 32));
    ao.maxDistance = cfg.Num("interior", "ao_distance", 1.0f);
    ao.normalOffset = 0.004f;   // small: contact gaps in the flat are millimetres
    const AoStats st = BakeAmbientVisibility(local, ao);
    for (size_t v = v0; v < vs.size(); ++v) scene.mesh.vertices[v].panelPos.x = local.vertices[remap[v]].ao;
    std::printf("[interior] local AO: %zu verts, %zu tris, %d rays, %.2f m, %.2f s, mean %.3f\n", st.vertices, st.triangles,
                ao.rays, static_cast<double>(ao.maxDistance), st.seconds, static_cast<double>(st.meanAo));
}

// Room index for a block-local point: inside a room's box (with a margin), otherwise the nearest box.
int RoomOf(const FlatPlan& plan, V3 p)
{
    int best = 0;
    float bestD = 1e30f;
    for (size_t r = 0; r < plan.rooms.size(); ++r)
    {
        const Box3& b = plan.rooms[r].inner;
        const V3 q{Clamp(p.x, b.mn.x, b.mx.x), Clamp(p.y, b.mn.y, b.mx.y), Clamp(p.z, b.mn.z, b.mx.z)};
        const float d = Length(p - q);
        if (d < bestD)
        {
            bestD = d;
            best = static_cast<int>(r);
        }
    }
    return best;
}

// Marks every MAT_GLASS pane in front of the modelled rooms (block_gen's, and any facade-life glazing of
// the loggia) VF_REAL_INTERIOR, so it is drawn as transparent glass over the real room.
size_t FlagPanes(SceneGeometry& scene, size_t end, const FlatPlan& plan)
{
    const Opening& kw = plan.openings[0];
    const float F = plan.floorY, W = plan.panelW;
    const Box3 regions[2] = {
        {kw.box.mn - V3{0.05f, 0.05f, 0.30f}, kw.box.mx + V3{0.05f, 0.05f, 0.0f}},
        {{plan.bayX0L, F - 0.05f, -0.40f}, {plan.bayX0L + W, F + plan.floorH, plan.rooms[1].inner.mn.z}},
    };
    size_t n = 0;
    for (size_t i = 0; i < end; ++i)
    {
        Vertex& v = scene.mesh.vertices[i];
        if (v.material != MAT_GLASS) continue;
        const V3 p = plan.xf.InvPoint(V(v.pos));
        for (const Box3& r : regions)
            if (p.x >= r.mn.x && p.x <= r.mx.x && p.y >= r.mn.y && p.y <= r.mx.y && p.z >= r.mn.z && p.z <= r.mx.z)
            {
                v.flags = (v.flags | VF_REAL_INTERIOR) & ~(VF_GLASS_LIT | VF_CURTAIN);
                ++n;
                break;
            }
    }
    return n;
}

} // namespace
} // namespace interior

void BuildInteriors(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene)
{
    using namespace interior;
    const FlatPlan plan = PlanFlat(cfg);
    if (!plan.enabled) return;
    bool haveBlock = false;
    for (const BlockInfo& bi : blocks) haveBlock = haveBlock || bi.name == plan.block;
    if (!haveBlock)
    {
        std::printf("[interior] block '%s' not built; no modelled flat\n", plan.block.c_str());
        return;
    }

    const size_t v0 = scene.mesh.vertices.size(), i0 = scene.mesh.indices.size();
    const size_t panes = FlagPanes(scene, v0, plan);
    RoomResult kitchen, living;
    {
        Kit k(b, scene, plan);
        k.Cell(cfg.Num("interior", "max_cell", 0.25f));
        kitchen = BuildKitchen(k, plan, cfg);
        living = BuildLiving(k, plan, cfg);
        for (const Room& r : plan.rooms) k.LayoutRaw(r.name + "_room", "room", r.inner.mn, r.inner.mx);
    }

    // The pendant and chandelier use separate switched channels.
    const float3 lampColour = cfg.Vec3("interior", "lamp_colour", {kDefaultLampColour[0], kDefaultLampColour[1], kDefaultLampColour[2]});
    PointLight kl{};
    kl.pos = F3(plan.xf.Point(kitchen.lamp));
    kl.range = cfg.Num("interior", "lamp_range", 3.6f);
    kl.color = lampColour;
    kl.intensity = cfg.Num("interior", "lamp_intensity", 4.5f);
    kl.routing = LightRouting(LIGHT_CHANNEL_HERO, -1, false);
    kl.indoor = 1.0f;
    kl.radius = 0.028f;
    kl.axis = {0, -1, 0};
    kl.coneCos = 0.79f;
    kl.coneSoft = 0.05f;
    kl.outside = 0.5f;
    kl.emitterTransmit = std::clamp(cfg.Num("interior", "lamp_emitter_transmit", 0.014f), 0.001f, 1.0f);
    kl.shadowSlot = cfg.Int("interior", "lamp_shadow", 1) != 0 ? 1.0f : 0.0f;   // engine's static lamp shadow cube
    scene.lights.push_back(kl);
    PointLight ll = kl;
    ll.range = cfg.Num("interior", "living_lamp_range", 3.2f);
    ll.intensity = cfg.Num("interior", "living_lamp_intensity", 3.5f) / 3.0f;
    ll.routing = LightRouting(LIGHT_CHANNEL_LIVING, -1, false);
    ll.radius = 0.022f;
    ll.axis = {0, 1, 0};
    ll.coneCos = 0.70f;
    ll.coneSoft = 0.15f;
    ll.outside = 0.8f;
    ll.emitterTransmit = std::clamp(cfg.Num("interior", "living_emitter_transmit", 0.02f), 0.001f, 1.0f);
    ll.shadowSlot = 0.0f;   // one shadow cube in the engine; kept short so it barely reaches past its walls
    const uint64_t chandelierSeed = HashU(HashU(plan.seed, 2), 61);
    const float startAngle = Hash01(chandelierSeed, 3) * 2.0f * kPi;
    for (int arm = 0; arm < 3; ++arm)
    {
        const float angle = startAngle + static_cast<float>(arm) * (2.0f * kPi / 3.0f);
        ll.pos = F3(plan.xf.Point(living.lamp + V3{0.24f * std::cos(angle), 0.095f, 0.24f * std::sin(angle)}));
        scene.lights.push_back(ll);
    }

    // Per-vertex indoor data (see the top of this file).
    const float rho = cfg.Num("interior", "bounce_albedo", 0.35f);
    float bounce[2];
    const float flux[2] = {LightFlux(kl), 3.0f * LightFlux(ll)};
    for (int r = 0; r < 2; ++r)
    {
        const V3 e = plan.rooms[static_cast<size_t>(r)].inner.mx - plan.rooms[static_cast<size_t>(r)].inner.mn;
        const float area = 2.0f * (e.x * e.z + e.x * e.y + e.y * e.z);
        bounce[r] = rho * flux[r] / (area * (1.0f - rho));
    }
    float winArea[2] = {0, 0};
    for (const Opening& o : plan.openings)
        if (o.glazed) winArea[o.room] += (o.box.mx.x - o.box.mn.x) * (o.box.mx.y - o.box.mn.y);
    size_t tris = 0;
    for (size_t v = v0; v < scene.mesh.vertices.size(); ++v)
    {
        Vertex& vx = scene.mesh.vertices[v];
        const V3 p = plan.xf.InvPoint(V(vx.pos));
        const int r = RoomOf(plan, p);
        const float dist = std::max(0.0f, p.z - plan.rooms[static_cast<size_t>(r)].windowZ);
        vx.panelPos = {1.0f, dist};
        vx.panelSize = {bounce[r], WindowViewFactor(winArea[r], dist + 0.3f)};
    }
    BakeLocalAo(scene, v0, i0, plan, cfg);
    tris = (scene.mesh.indices.size() - i0) / 3;

    // Markers at eye height in each room, looking toward the window.
    const V3 toWindow = plan.xf.Dir({0, 0, -1});
    for (const Room& r : plan.rooms)
    {
        const V3 c{0.5f * (r.inner.mn.x + r.inner.mx.x), r.inner.mn.y + kEyeHeight, 0.5f * (r.inner.mn.z + r.inner.mx.z)};
        scene.markers.push_back({"interior_" + r.name, F3(plan.xf.Point(c)), F3(toWindow)});
    }
    std::printf("[interior] %s section %d floor %d: %zu verts, %zu tris, %zu pane verts made real, 4 lights\n", plan.block.c_str(),
                plan.section, plan.floor, scene.mesh.vertices.size() - v0, tris, panes);
}

} // namespace sw::geo
