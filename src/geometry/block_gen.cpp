// block_gen.cpp - Brezhnevka-style precast panel block.
//
// Local frame: long axis = X (centred on 0), courtyard facade on z = 0 facing -Z, back facade on z = depth.
// Every facade is described by a Wall: u runs to the right as seen from outside, v is height above
// ground and d is depth behind the facade plane (positive into the building).
#include "geometry/block_gen.h"
#include "geometry/hung_cloth.h"
#include "shared/cloth_shared.h"
#include "geometry/block_roof.h"
#include "shared/roof_shared.h"
#include "shared/light_desc.h"
#include "geometry/interior_plan.h"
#include "geometry/slab_shade.h"
#include <algorithm>
#include <cstring>
#include <cstdio>

namespace sw::geo {
namespace {

constexpr float kSealDepth = 0.015f; // sealant strip behind the panel faces
constexpr V3 kUp{0, 1, 0};

// ---- mirror of shaders/noise.hlsli HashF (also in facade_life.cpp and scenery_life.cpp: one shared header is a
// follow-up for the coordinator), so a window's joinery seed can be picked for its paint colour in ShadeFrame:
// HashF(seed + 0.123) < 0.5 white enamel, < 0.82 brown, else bare grey wood.
uint32_t JoineryHashU(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float JoineryHashF(float s)
{
    uint32_t u;
    std::memcpy(&u, &s, sizeof(u));
    return static_cast<float>(JoineryHashU(u * 747796405u + 2891336453u) >> 8) * (1.0f / 16777216.0f);
}
// Flats' own wooden windows: nearly all white enamel (review/walls3/windows_refs.md, the 1-464 photo), a few brown,
// a few stripped to grey wood. Deterministic per window key.
// want: 0 white, 1 brown, 2 stripped, -1 by the flats' shares.
float JoinerySeed(uint64_t key, int want = -1)
{
    const float u = static_cast<float>((key * 0x9e3779b97f4a7c15ull) >> 40) * (1.0f / 16777216.0f);
    if (want < 0) want = u < 0.86f ? 0 : (u < 0.95f ? 1 : 2);
    for (uint32_t i = 0; i < 64; ++i)
    {
        const float s = static_cast<float>(JoineryHashU(static_cast<uint32_t>(key) ^ (i * 0x9e3779b9u)) >> 8) * (1.0f / 16777216.0f);
        const float k = JoineryHashF(s + 0.123f);
        if ((want == 0 && k < 0.5f) || (want == 1 && k >= 0.5f && k < 0.82f) || (want == 2 && k >= 0.82f)) return s;
    }
    return 0.25f;
}

struct Wall
{
    V3 O, R, N; // origin (bottom-left seen from outside), right, outward normal
    float len;
    int id;
};
inline V3 At(const Wall& w, float u, float v, float d) { return w.O + w.R * u + V3{0, v, 0} - w.N * d; }

struct Flat
{
    uint32_t glassFlags = 0;
    float seed = 0;
    bool hero = false;
};

float3 F3(V3 v) { return {v.x, v.y, v.z}; }

class BlockGen
{
public:
    BlockGen(const Config& cfg, const std::string& sec, bool isMain, MeshBuilder& b, SceneGeometry& scene)
        : b_(b), scene_(scene), isMain_(isMain), name_(sec)
    {
        float3 o = cfg.Vec3(sec, "origin", {0, 0, 0});
        origin_ = {o.x, o.y, o.z};
        facing_ = cfg.Num(sec, "facing_degrees", 0);
        floors_ = std::max(1, cfg.Int(sec, "floors", 9));
        fh_ = cfg.Num(sec, "floor_height", 2.8f);
        sections_ = std::max(1, cfg.Int(sec, "sections", 4));
        bps_ = std::max(1, cfg.Int(sec, "bays_per_section", 6));
        W_ = std::max(2.0f, cfg.Num(sec, "panel_width", 3.0f));
        pvcChance_ = cfg.Num("facade_life", "pvc_window_chance", 0.22f);   // decided here: a PVC window has no GOST box
        D_ = std::max(6.0f, cfg.Num(sec, "depth", 12.0f));
        plinth_ = cfg.Num(sec, "plinth_height", 1.2f);
        ph_ = cfg.Num(sec, "parapet_height", 0.9f);
        sw_ = cfg.Num(sec, "seam_width", 0.025f);
        for (float v : cfg.List(sec, "loggia_pattern")) pattern_.push_back(v > 0.5f ? 1 : 0);
        if (pattern_.empty()) pattern_.push_back(0);
        Ld_ = cfg.Num(sec, "loggia_depth", 1.2f);
        glazedChance_ = cfg.Num(sec, "glazed_loggia_chance", 0.4f);
        litChance_ = cfg.Num(sec, "lit_window_chance", 0.1f);
        curtainChance_ = cfg.Num(sec, "curtain_chance", 0.6f);
        stairBay_ = cfg.Int(sec, "stair_bay", 2);
        seed_ = static_cast<uint64_t>(cfg.Int(sec, "seed", 1977));
        auto hero = cfg.List(sec, "hero_window");
        if (isMain && hero.size() >= 3)
        {
            heroSec_ = static_cast<int>(hero[0]);
            heroFloor_ = static_cast<int>(hero[1]);
            heroBay_ = static_cast<int>(hero[2]);
        }
        for (float v : cfg.List(sec, "street_porch")) streetPorch_.push_back(static_cast<int>(v));
        // The modelled flat ([interior], interior*.cpp): its panes are drawn as transparent glass over real rooms.
        const interior::FlatPlan flat = interior::PlanFlat(cfg);
        if (flat.enabled && flat.block == sec)
        {
            realSec_ = flat.section;
            realFloor_ = flat.floor;
            realBays_[0] = flat.kitchenBay;
            realBays_[1] = flat.livingBay;
        }
        entranceI_ = cfg.Num(sec, "entrance_light_intensity", 2.5f);
        stairI_ = cfg.Num(sec, "stair_light_intensity", 0.9f);
        snow_ = cfg.Num("weather", "snow", 0.0f);
        nb_ = sections_ * bps_;
        L_ = static_cast<float>(nb_) * W_;
        Htop_ = plinth_ + static_cast<float>(floors_) * fh_;
        flickerSec_ = (heroSec_ >= 0 && heroSec_ < sections_) ? heroSec_ : sections_ / 2;
    }

    BlockInfo Run()
    {
        b_.xf = Xform::RotY(facing_, {origin_.x, origin_.y, origin_.z});
        Wall court{{-L_ * 0.5f, 0, 0}, {1, 0, 0}, {0, 0, -1}, L_, 0};
        Wall back{{L_ * 0.5f, 0, D_}, {-1, 0, 0}, {0, 0, 1}, L_, 1};
        Wall left{{-L_ * 0.5f, 0, D_}, {0, 0, -1}, {-1, 0, 0}, D_, 2};
        Wall right{{L_ * 0.5f, 0, 0}, {0, 0, 1}, {1, 0, 0}, D_, 3};

        BlockInfo info;
        info.name = name_;
        info.xf = b_.xf;
        info.length = L_;
        info.depth = D_;
        info.roofY = origin_.y + Htop_;
        info.parapetTopY = origin_.y + Htop_ + ph_;
        info.floors = floors_;
        info.floorHeight = fh_;
        info.plinth = plinth_;
        info.panelWidth = W_;
        info.loggiaDepth = Ld_;
        rec_ = &info;

        LongWall(court, info);
        LongWall(back, info);
        EndWall(left);
        EndWall(right);
        Roof({court, back, left, right});
        rec_ = nullptr;

        // "block_center" for the main block is added by the scenery generator (scenery.h contract).
        if (!isMain_)
        {
            std::string shortName = name_.rfind("block.", 0) == 0 ? name_.substr(6) : name_;
            AddMarker(shortName + "_block_center", {0, Htop_ * 0.5f, 0}, {0, 0, -1});
        }
        return info;
    }

private:
    MeshBuilder& b_;
    SceneGeometry& scene_;
    bool isMain_;
    std::string name_;
    V3 origin_;
    float facing_;
    int floors_, sections_, bps_, nb_;
    float fh_, W_, D_, plinth_, ph_, sw_, Ld_, L_, Htop_;
    float pvcChance_ = 0.22f;
    std::vector<int> pattern_;
    float glazedChance_, litChance_, curtainChance_;
    int stairBay_;
    uint64_t seed_;
    int heroSec_ = -1, heroFloor_ = -1, heroBay_ = -1;
    int realSec_ = -1, realFloor_ = -1, realBays_[2] = {-1, -1}; // modelled flat (courtyard wall)
    int flickerSec_ = 0;
    float entranceI_, stairI_;
    std::vector<int> streetPorch_;  // sections whose steps, canopy and entrance light the street track builds
    BlockInfo* rec_ = nullptr; // facade-life records (data only)
    int recCol_ = 0, recFloor_ = 0;

    // ------------------------------------------------------------------ helpers
    float H(uint64_t key, uint64_t salt) const { return Hash01(seed_, key, salt); }

    void AddMarker(const std::string& n, V3 localPos, V3 localNormal)
    {
        V3 p = b_.xf.Point(localPos), nn = Normalize(b_.xf.Dir(localNormal));
        scene_.markers.push_back({n, F3(p), F3(nn)});
    }

    // A bare light; the caller may give it a shade through the returned reference (valid until the next AddLight).
    PointLight& AddLight(V3 localPos, V3 color, float range, float intensity, float flicker)
    {
        PointLight l{};
        l.pos = F3(b_.xf.Point(localPos));
        l.range = range;
        l.color = F3(color);
        l.intensity = intensity;
        l.routing = LightRouting(LIGHT_CHANNEL_STAIRWELL, static_cast<int>(flicker), false);
        l.indoor = 0.0f;
        l.shadowSlot = 0.0f;
        scene_.lights.push_back(l);
        return scene_.lights.back();
    }

    void ResetState()
    {
        b_.panel = nullptr;
        b_.facade = false;
        b_.flags = 0;
        b_.uvOrigin = {};
        b_.uOff = b_.vOff = 0;
        b_.maxCell = 0.75f;
    }

    // ---- facade-life records: data only, no geometry and no random draws ----
    FacadeSlot* NewSlot(int kind, const Wall& w, float u0, float v0, float pw, float phh, const UVRect& o, float dPlane)
    {
        if (!rec_) return nullptr;
        FacadeSlot s;
        s.kind = kind;
        s.wall = w.id;
        s.column = recCol_;
        s.floor = recFloor_;
        s.panelOrigin = b_.xf.Point(At(w, u0, v0, dPlane));
        s.right = Normalize(b_.xf.Dir(w.R));
        s.normal = Normalize(b_.xf.Dir(w.N));
        s.panelW = pw;
        s.panelH = phh;
        s.x0 = o.u0 - u0;
        s.y0 = o.v0 - v0;
        s.x1 = o.u1 - u0;
        s.y1 = o.v1 - v0;
        rec_->slots.push_back(s);
        return &rec_->slots.back();
    }
    void RecordSolid(V3 a, V3 b)
    {
        if (rec_) rec_->solids.push_back({Min(a, b), Max(a, b)});
    }

    void BeginPanel(PanelMap& pm, const Wall& w, float u0, float v0, float pw, float phh, const UVRect* win, uint64_t key,
                    float dPlane = 0.0f)
    {
        pm.origin = At(w, u0, v0, dPlane);
        pm.right = w.R;
        pm.up = kUp;
        pm.normal = w.N;
        pm.w = pw;
        pm.h = phh;
        if (win)
        {
            pm.wx0 = win->u0 - u0;
            pm.wy0 = win->v0 - v0;
            pm.wx1 = win->u1 - u0;
            pm.wy1 = win->v1 - v0;
        }
        else
            pm.wx0 = pm.wy0 = pm.wx1 = pm.wy1 = 0;
        b_.panel = &pm;
        b_.facade = true;
        b_.material = MAT_PANEL;
        b_.flags = 0;
        b_.seed = H(key, 1);
        b_.uvOrigin = pm.origin;
        b_.uOff = H(key, 2) * 4.0f;
        b_.vOff = H(key, 3) * 4.0f;
    }

    // Panel face (inset by half a seam on every side) with its 1.5 cm edge returns.
    void PanelSlab(const Wall& w, float u0, float v0, float pw, float phh, const std::vector<UVRect>& holes)
    {
        float s = sw_ * 0.5f;
        std::vector<Hole> hs;
        for (const UVRect& h : holes) hs.push_back({At(w, h.u0, h.v0, 0), At(w, h.u1, h.v1, 0)});
        b_.Rect(At(w, u0 + s, v0 + s, 0), At(w, u0 + pw - s, v0 + phh - s, 0), w.N, hs);
        b_.Box(At(w, u0 + s, v0 + s, 0), At(w, u0 + pw - s, v0 + phh - s, kSealDepth), FaceBitOf(w.N) | FaceBitOf(-w.N));
    }

    // Four faces lining an opening from depth d0 to d1.
    void Reveal(const Wall& w, const UVRect& o, float d0, float d1, bool bottom = true)
    {
        b_.Rect(At(w, o.u0, o.v0, d0), At(w, o.u0, o.v1, d1), w.R);
        b_.Rect(At(w, o.u1, o.v0, d0), At(w, o.u1, o.v1, d1), -w.R);
        if (bottom) b_.Rect(At(w, o.u0, o.v0, d0), At(w, o.u1, o.v0, d1), kUp);
        uint32_t f = b_.flags;
        b_.flags |= VF_NO_SNOW;
        b_.Rect(At(w, o.u0, o.v1, d0), At(w, o.u1, o.v1, d1), -kUp);
        b_.flags = f;
    }

    // Protruding reinforced-concrete drip sill under an opening whose facade plane is at dPlane.
    void Sill(const Wall& w, const UVRect& o, float dPlane)
    {
        uint32_t m = b_.material;
        b_.material = MAT_CONCRETE;
        b_.Box(At(w, o.u0 - 0.05f, o.v0 - 0.06f, dPlane - 0.07f), At(w, o.u1 + 0.05f, o.v0, dPlane), FaceBitOf(-w.N));
        b_.material = m;
    }

    // Frame member parallel to the facade (back face omitted). keep: which side faces to emit (SIDE_*); a side
    // that butts against the reveal or a neighbouring member is never seen, so joinery keeps only its open edges.
    enum : uint32_t { SIDE_L = 1, SIDE_R = 2, SIDE_B = 4, SIDE_T = 8, SIDE_ALL = 15,
                    SIDE_IN = 16 };   // the face toward the room: only modelled rooms ever show it
    float snow_ = 0.0f;      // [weather] snow
    float barCell_ = 1.6f;   // Bar's largest AO cell (m); a balcony door's bars run from the floor's dark corner, so finer
    void Bar(const Wall& w, float u0, float v0, float u1, float v1, float d0, float d1, uint32_t keep = SIDE_ALL)
    {
        if (u1 - u0 < 1e-4f || v1 - v0 < 1e-4f) return;
        float mc = b_.maxCell;
        b_.maxCell = barCell_; // thin joinery does not need fine AO cells
        uint32_t skip = (keep & SIDE_IN) ? 0u : FaceBitOf(-w.N);
        if (!(keep & SIDE_L)) skip |= FaceBitOf(-w.R);
        if (!(keep & SIDE_R)) skip |= FaceBitOf(w.R);
        if (!(keep & SIDE_B)) skip |= FaceBitOf(-kUp);
        if (!(keep & SIDE_T)) skip |= FaceBitOf(kUp);
        b_.Box(At(w, u0, v0, d0), At(w, u1, v1, d1), skip);
        b_.maxCell = mc;
    }

    // A glass pane. Each pane's vertices carry pane-local uv (m from its lower-left) and its size as a negative
    // panelSize: ShadeGlass traces the paired window's inner sash against that rectangle (interior.hlsli,
    // GlassInnerSash). Glass never reads panelSize otherwise; the sign marks the encoding.
    void Pane(const Wall& w, float u0, float v0, float u1, float v1, float d, uint32_t glassFlags, bool plywood)
    {
        if (u1 - u0 < 1e-3f || v1 - v0 < 1e-3f) return;
        uint32_t m = b_.material, f = b_.flags;
        b_.material = plywood ? MAT_PLYWOOD : MAT_GLASS;
        b_.flags = plywood ? (glassFlags & VF_LOGGIA) : (glassFlags | VF_NO_SNOW);
        std::vector<Vertex>& vs = b_.mesh().vertices;
        const size_t first = vs.size();
        b_.Rect(At(w, u0, v0, d), At(w, u1, v1, d), w.N);
        if (!plywood && vs.size() > first)
        {
            float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
            for (size_t i = first; i < vs.size(); ++i)
                for (int k = 0; k < 2; ++k)
                {
                    const float c = k == 0 ? vs[i].uv.x : vs[i].uv.y;
                    lo[k] = std::min(lo[k], c);
                    hi[k] = std::max(hi[k], c);
                }
            for (size_t i = first; i < vs.size(); ++i)
            {
                vs[i].uv = {vs[i].uv.x - lo[0], vs[i].uv.y - lo[1]};
                vs[i].panelSize = {-(hi[0] - lo[0]), -(hi[1] - lo[1])};
            }
        }
        b_.material = m;
        b_.flags = f;
    }

    // Joinery faces toward the room carry no weather (ShadeFrame) and no snow.
    void MarkRoomSide(const Wall& w, size_t first)
    {
        for (size_t i = first; i < b_.mesh().vertices.size(); ++i)
        {
            Vertex& v = b_.mesh().vertices[i];
            if (v.material == MAT_FRAME && Dot(V3{v.normal.x, v.normal.y, v.normal.z}, w.N) < -0.9f)
                v.flags |= VF_INNER_PANE | VF_NO_SNOW;
        }
    }

    // A sash ring of stiles inside [a0,a1]x[b0,b1] (front f0, back f1), its beads, and the glass at depth g.
    // Only the open edges are emitted; `proud` keeps the outer edges too (the fortochka stands 4 mm out). `foot` is
    // the height of the bottom rail when it is not a stile's width (a balcony door's middle rail).
    void GlazedLeaf(const Wall& w, float a0, float b0, float a1, float b1, float f0, float f1, float g, float stile,
                    bool proud, uint32_t glassFlags, float foot = 0.0f, uint32_t in = 0u)
    {
        const float low = foot > 0.0f ? foot : stile;
        const uint32_t o = proud ? SIDE_ALL : 0u;
        Bar(w, a0, b0, a0 + stile, b1, f0, f1, SIDE_R | (o & SIDE_L) | (o & (SIDE_B | SIDE_T)) | in);
        Bar(w, a1 - stile, b0, a1, b1, f0, f1, SIDE_L | (o & SIDE_R) | (o & (SIDE_B | SIDE_T)) | in);
        Bar(w, a0 + stile, b0, a1 - stile, b0 + low, f0, f1, SIDE_T | (o & SIDE_B) | (foot > 0.0f ? SIDE_B : 0u) | in);
        Bar(w, a0 + stile, b1 - stile, a1 - stile, b1, f0, f1, SIDE_B | (o & SIDE_T) | in);
        const float i0 = a0 + stile, i1 = a1 - stile, j0 = b0 + low, j1 = b1 - stile;
        Beads(w, i0, j0, i1, j1, g);
        Pane(w, i0 + kBeadW, j0 + kBeadW, i1 - kBeadW, j1 - kBeadW, g, glassFlags, false);
    }

    // The four beads that hold the glass of one opening at depth g.
    static constexpr float kBeadW = 0.010f;     // bead face
    void Beads(const Wall& w, float i0, float j0, float i1, float j1, float g)
    {
        const float bw = kBeadW, bz = 0.015f;   // bead depth
        Bar(w, i0, j0, i0 + bw, j1, g - bz, g, SIDE_R);
        Bar(w, i1 - bw, j0, i1, j1, g - bz, g, SIDE_L);
        Bar(w, i0 + bw, j0, i1 - bw, j0 + bw, g - bz, g, SIDE_T);
        Bar(w, i0 + bw, j1 - bw, i1 - bw, j1, g - bz, g, SIDE_B);
    }

    // Painted wooden window with paired sashes (GOST 11214-86, type S, drawing 12): a 94 mm deep box of 55 mm
    // face, a centre mullion, and on each side a 42 mm sash stepped 14 mm behind the box face, its glass held
    // by 15 x 10 mm beads. The inner sash and pane sit 45 mm further in; ShadeGlass traces them (GlassInnerSash),
    // except in front of the modelled rooms (VF_REAL_INTERIOR, the hero flat's and its neighbours'), whose panes are
    // drawn transparent over the room and so get a real inner sash and pane.
    // One side carries a top-hung fortochka in the upper part of its sash.
    void WindowJoinery(const Wall& w, const UVRect& o, float dF, const Flat& fl, uint64_t key, uint32_t extraFlags)
    {
        b_.facade = false;
        b_.material = MAT_FRAME;
        b_.flags = extraFlags;
        b_.seed = JoinerySeed(key);
        const float bf = 0.055f, bd = 0.094f, mw = 0.0275f;          // box face, box depth, half mullion
        const float sw = 0.048f, s0 = dF + 0.014f, s1 = s0 + 0.042f;  // sash stile face, sash front/back
        const float gz = s0 + 0.022f;                                  // glass plane
        const float inner = 0.045f;                                    // inner sash/pane behind the outer
        const bool modelled = (fl.glassFlags & VF_REAL_INTERIOR) != 0u;
        const uint32_t in = modelled ? SIDE_IN : 0u;                   // a modelled room sees the box and the inner sash
        const size_t first = b_.mesh().vertices.size();
        Bar(w, o.u0, o.v0, o.u0 + bf, o.v1, dF, dF + bd, SIDE_R | in);
        Bar(w, o.u1 - bf, o.v0, o.u1, o.v1, dF, dF + bd, SIDE_L | in);
        Bar(w, o.u0 + bf, o.v0, o.u1 - bf, o.v0 + bf, dF, dF + bd, SIDE_T | in);
        Bar(w, o.u0 + bf, o.v1 - bf, o.u1 - bf, o.v1, dF, dF + bd, SIDE_B | in);
        float mid = 0.5f * (o.u0 + o.u1);
        Bar(w, mid - mw, o.v0 + bf, mid + mw, o.v1 - bf, dF, dF + bd, SIDE_L | SIDE_R | in);
        const bool hasVent = (o.v1 - o.v0) > 1.0f;
        const int ventSide = H(key, 7) < 0.5f ? 0 : 1;
        uint32_t gf = fl.glassFlags | extraFlags;   // the inner layer adds VF_INNER_PANE
        for (int layer = 0; layer < (modelled ? 2 : 1); ++layer)
        {
            const float dz = layer * inner;
            const uint32_t back = layer ? in : 0u;
            gf = fl.glassFlags | extraFlags | (layer ? VF_INNER_PANE : 0u);
            for (int side = 0; side < 2; ++side)
            {
                float a0 = side == 0 ? o.u0 + bf : mid + mw;
                float a1 = side == 0 ? mid - mw : o.u1 - bf;
                float b0 = o.v0 + bf, b1 = o.v1 - bf;
                if (hasVent && side == ventSide)
                {
                    // The sash is split by a transom rail (the lower ring's top stile); the fortochka is its own
                    // small sash above it, 4 mm proud of the sash.
                    const float ventH = 0.42f, tr = b1 - sw - ventH;
                    GlazedLeaf(w, a0, b0, a1, tr, s0 + dz, s1 + dz, gz + dz, sw, false, gf, 0.0f, back);
                    Bar(w, a0, tr, a0 + sw, b1, s0 + dz, s1 + dz, SIDE_R | back);
                    Bar(w, a1 - sw, tr, a1, b1, s0 + dz, s1 + dz, SIDE_L | back);
                    Bar(w, a0 + sw, b1 - sw, a1 - sw, b1, s0 + dz, s1 + dz, SIDE_B | back);
                    GlazedLeaf(w, a0 + sw, tr, a1 - sw, b1 - sw, s0 - 0.004f + dz, s0 + 0.036f + dz, gz - 0.002f + dz, 0.036f, true, gf, 0.0f, back);
                }
                else
                    GlazedLeaf(w, a0, b0, a1, b1, s0 + dz, s1 + dz, gz + dz, sw, false, gf, 0.0f, back);
            }
        }
        MarkRoomSide(w, first);
    }

    // Steel podyezd door at the back of the entrance recess (row 34; moscow_i-515_entrance_door.jpg, I-515/5,
    // 1967): a welded angle frame, a narrow fixed panel and one wide leaf hinged on the far jamb, of painted sheet
    // steel folded at the edges. The leaf laps 15 mm over the fixed panel and stands proud of it, so the meeting is
    // a step edge. Fittings as in the photo: a vertical pull handle on stand-offs by the meeting edge, three hinges,
    // an overhead closer, a code-lock box on the fixed panel. Painted metal (street_mat.hlsli): chips, rust, splash.
    void EntranceDoor(const Wall& w, const UVRect& o, float leafD, uint64_t key)
    {
        b_.facade = false;
        b_.material = MAT_PAINTED_METAL;
        b_.seed = H(key, 11);
        b_.flags = 0;
        const size_t vBack = b_.mesh().vertices.size();
        b_.Rect(At(w, o.u0, o.v0, leafD), At(w, o.u1, o.v1, leafD), w.N);        // the unlit vestibule behind
        const size_t v0 = b_.mesh().vertices.size();
        // Sheet steel whose rim is marked for the paint's knocks (Vertex.panelPos.y, 2 at the rim): the face is cut
        // 35 mm in from each edge, so the mark fades across real geometry, and the folded sides carry it whole.
        std::vector<size_t> rim;
        auto Sheet = [&](float u0, float s0, float u1, float s1, float d0, float d1) {
            auto& mv = b_.mesh().vertices;
            const size_t first = mv.size();
            b_.Box(At(w, u0, s0, d0), At(w, u1, s1, d1), FaceBitOf(-w.N) | FaceBitOf(w.N));
            for (size_t i = first; i < mv.size(); ++i) rim.push_back(i);
            const float in = 0.035f, us[4] = {u0, u0 + in, u1 - in, u1}, ss[4] = {s0, s0 + in, s1 - in, s1};
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i)
                {
                    const size_t f = mv.size();
                    b_.Rect(At(w, us[i], ss[j], d0), At(w, us[i + 1], ss[j + 1], d0), w.N);
                    for (size_t k = f; k < mv.size(); ++k)
                    {
                        const V3 rel = V3{mv[k].pos.x, mv[k].pos.y, mv[k].pos.z} - At(w, u0, s0, d0);
                        const float du = Dot(rel, w.R), dv = rel.y;
                        if (std::min({du, u1 - u0 - du, dv, s1 - s0 - dv}) < 0.001f) rim.push_back(k);
                    }
                }
        };
        const float fw = 0.05f, fd = 0.05f;                                         // 50 x 50 angle frame
        Bar(w, o.u0, o.v0, o.u0 + fw, o.v1, leafD - fd, leafD, SIDE_R);
        Bar(w, o.u1 - fw, o.v0, o.u1, o.v1, leafD - fd, leafD, SIDE_L);
        Bar(w, o.u0 + fw, o.v1 - fw, o.u1 - fw, o.v1, leafD - fd, leafD, SIDE_B);
        const bool fixedLeft = H(key, 12) < 0.6;
        const float fixedW = 0.38f, a0 = o.u0 + fw, a1 = o.u1 - fw, top = o.v1 - fw;
        const float split = fixedLeft ? a0 + fixedW : a1 - fixedW;
        // Fixed panel, set back; the leaf, proud and lapping over it. Both run 1 cm behind the angle frame and stop
        // 5 mm above the threshold, so no gap thinner than a pixel opens anywhere (a 15 mm gap read as dashes).
        // The leaf is one folded sheet, as in the photo: no rim bars, whose 3 mm sides also broke into dashes.
        Sheet(fixedLeft ? a0 - 0.01f : split, o.v0 + 0.005f, fixedLeft ? split : a1 + 0.01f, top + 0.01f,
              leafD - 0.025f, leafD - 0.005f);
        const float l0 = fixedLeft ? split - 0.015f : a0 - 0.01f, l1 = fixedLeft ? a1 + 0.01f : split + 0.015f;
        const float lf = leafD - 0.035f;                                            // leaf face
        Sheet(l0, o.v0 + 0.005f, l1, top + 0.01f, lf, leafD - 0.008f);
        const float rf = lf;
        // Pull handle by the meeting edge: a 25 mm bar on two stand-offs, 6.4 cm proud of the leaf (the
        // clear doorway geomtest and layoutcheck's walk path both stop there; the old handle sat at 6.5 cm).
        const float hx = fixedLeft ? l0 + 0.09f : l1 - 0.09f;
        const float hf = leafD - 0.064f, hb = leafD - 0.052f;                     // handle bar front and back
        Bar(w, hx - 0.01f, 1.0f, hx + 0.01f, 1.03f, hb, rf, SIDE_ALL);
        Bar(w, hx - 0.01f, 1.42f, hx + 0.01f, 1.45f, hb, rf, SIDE_ALL);
        Bar(w, hx - 0.0125f, 0.95f, hx + 0.0125f, 1.50f, hf, hb, SIDE_ALL);
        // Hinges on the far jamb, the closer at the head on the hinge side.
        const float hu = fixedLeft ? l1 : l0;
        for (float hv : {o.v0 + 0.28f, 0.5f * (o.v0 + top), top - 0.30f})
            Bar(w, hu - 0.018f, hv - 0.06f, hu + 0.018f, hv + 0.06f, lf - 0.02f, lf + 0.01f, SIDE_ALL);
        const float cx0 = fixedLeft ? l1 - 0.36f : l0 + 0.06f;
        Bar(w, cx0, top - 0.10f, cx0 + 0.30f, top - 0.04f, leafD - 0.064f, rf, SIDE_ALL);
        const size_t vLock = b_.mesh().vertices.size();
        const float kx = fixedLeft ? a0 + 0.5f * fixedW : a1 - 0.5f * fixedW;     // code-lock box
        Bar(w, kx - 0.06f, 1.30f, kx + 0.06f, 1.48f, leafD - 0.058f, leafD - 0.025f, SIDE_ALL);
        // Paint: mostly the brown of the photo, some green, grey or black; the lock box is bare aluminium-grey.
        const float pick = H(key, 13);
        const float3 col = pick < 0.55f ? float3{0.085f, 0.036f, 0.033f} : pick < 0.75f ? float3{0.05f, 0.10f, 0.06f}
                         : pick < 0.90f ? float3{0.20f, 0.20f, 0.19f} : float3{0.035f, 0.035f, 0.035f};
        const float ground = At(w, o.u0, 0.0f, 0.0f).y;
        const V3 hp = At(w, hx, o.v0 + 1.2f, leafD);
        const float handleQ = hp.x + hp.z;                                         // ShadePaintedMetal's along-coordinate
        auto& vs = b_.mesh().vertices;
        for (size_t i = vBack; i < v0; ++i)
        {
            vs[i].flags |= VF_ALBEDO_OVERRIDE;
            vs[i].windowRect = float4{0.015f, 0.015f, 0.015f, 0.9f};
        }
        for (size_t i = v0; i < vs.size(); ++i)
        {
            const bool lock = i >= vLock;
            vs[i].flags |= VF_ALBEDO_OVERRIDE;
            vs[i].windowRect = lock ? float4{0.42f, 0.42f, 0.40f, 0.45f} : float4{col.x, col.y, col.z, 0.45f};
            vs[i].extra.x = vs[i].pos.y - ground;                                   // road splash height
            vs[i].panelSize = {0.0f, 0.0f};
            vs[i].panelPos = {handleQ, 1.0f};   // fully sheltered (recess under the canopy), the handle's position
        }
        for (size_t i : rim) vs[i].panelPos.y = 2.0f;
    }

    // Balcony door of the paired-leaf type (GOST 11214-86, BS 22-7,5; review notes in docs/agent-reports/shading.md): the
    // window's box, 42 mm leaf, beads and inner pane, its glass 1300 mm high (appendix 4), and below it wooden cladding
    // set back into the leaf's rebates and held by beads (cl. 2.14). `rect` maps the paint's wear to the door's own
    // opening; the panes keep the window's, which places the room behind them. The rails' heights, the threshold and
    // the board width are estimates: the standard gives them only in drawings.
    void DoorJoinery(const Wall& w, const UVRect& o, float dF, const Flat& fl, uint64_t key, const PanelMap& rect,
                     uint32_t extraFlags)
    {
        const PanelMap* room = b_.panel;
        b_.facade = false;
        b_.material = MAT_FRAME;
        b_.flags = extraFlags;
        b_.seed = JoinerySeed(key);                                    // one flat's window and door were painted together
        const float bf = 0.055f, bd = 0.094f, sw = 0.048f;             // box face and depth, stile face (as the window)
        const float s0 = dF + 0.014f, s1 = s0 + 0.042f, gz = s0 + 0.022f, inner = 0.045f;
        const float a0 = o.u0 + bf, a1 = o.u1 - bf, b1 = o.v1 - bf;
        const float b0 = o.v0 + BALCONY_DOOR_THRESHOLD, foot = o.v0 + BALCONY_DOOR_FOOT, mid = o.v0 + BALCONY_DOOR_RAIL;
        const float midH = 0.07f;
        b_.panel = &rect;
        const float cell = barCell_;
        const size_t door0 = b_.mesh().vertices.size();
        if (isMain_) barCell_ = 0.45f;
        const bool modelled = (fl.glassFlags & VF_REAL_INTERIOR) != 0u;
        const uint32_t in = modelled ? SIDE_IN : 0u;                   // seen from the room, and it stops the room's lamp
        Bar(w, o.u0, o.v0, a0, o.v1, dF, dF + bd, SIDE_R | in);
        Bar(w, a1, o.v0, o.u1, o.v1, dF, dF + bd, SIDE_L | in);
        Bar(w, a0, b1, a1, o.v1, dF, dF + bd, SIDE_B | in);
        // The threshold board also closes the reveal's floor in front of the box.
        Bar(w, o.u0, o.v0, o.u1, b0, dF - 0.04f, dF + bd, SIDE_T | in);
        // Solid part: stiles, bottom rail, cladding boards with V joints 12 mm behind the leaf's face, beads around them.
        Bar(w, a0, b0, a0 + sw, mid, s0, s1, SIDE_R);
        Bar(w, a1 - sw, b0, a1, mid, s0, s1, SIDE_L);
        Bar(w, a0 + sw, b0, a1 - sw, foot, s0, s1, SIDE_T);
        const float i0 = a0 + sw, i1 = a1 - sw, bw = 0.010f, face = s0 + 0.012f, joint = 0.004f;
        Bar(w, i0, foot, i0 + bw, mid, s0 + 0.003f, face, SIDE_R);
        Bar(w, i1 - bw, foot, i1, mid, s0 + 0.003f, face, SIDE_L);
        Bar(w, i0 + bw, foot, i1 - bw, foot + bw, s0 + 0.003f, face, SIDE_T);
        Bar(w, i0 + bw, mid - bw, i1 - bw, mid, s0 + 0.003f, face, SIDE_B);
        const float p0 = i0 + bw, p1 = i1 - bw, q0 = foot + bw, q1 = mid - bw;
        const int boards = BALCONY_DOOR_BOARDS;
        // A sheet framed by proud bars. Its corners lie in the bars' dark angles, so the baked light is also taken a
        // few centimetres in; four corners alone would carry the darkest spots over the whole sheet.
        auto Sheet = [&](float l, float r, float lo, float hi, float d, V3 n, bool cutL, bool cutR) {
            const float us[4] = {l, cutL ? l + 0.03f : l, cutR ? r - 0.03f : r, r}, vsn[4] = {lo, lo + 0.03f, hi - 0.03f, hi};
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i)
                    if (us[i + 1] - us[i] > 1e-4f) b_.Rect(At(w, us[i], vsn[j], d), At(w, us[i + 1], vsn[j + 1], d), n);
        };
        const float bwid = (p1 - p0) / static_cast<float>(boards);
        // The far block's doors are never nearer than its yard: one sheet there, its joints drawn by ShadeFrame alone.
        if (!isMain_) Sheet(p0, p1, q0, q1, face, w.N, false, false);
        for (int k = 0; k < (isMain_ ? boards : 0); ++k)
        {
            const float l = p0 + bwid * static_cast<float>(k), r = l + bwid;
            const float cl = k > 0 ? l + joint : l, cr = k + 1 < boards ? r - joint : r;
            const size_t plank = b_.mesh().vertices.size();
            Sheet(cl, cr, q0, q1, face, w.N, k == 0, k + 1 == boards);
            if (k > 0)
                b_.Quad(At(w, l, q0, face + joint), At(w, cl, q0, face), At(w, cl, q1, face), At(w, l, q1, face + joint), w.N - w.R);
            if (k + 1 < boards)
                b_.Quad(At(w, cr, q0, face), At(w, r, q0, face + joint), At(w, r, q1, face + joint), At(w, cr, q1, face), w.N + w.R);
            // Each board is its own piece of timber: another stretch of the scan's grain, along and across.
            for (size_t i = plank; i < b_.mesh().vertices.size(); ++i)
            {
                float2& uv = b_.mesh().vertices[i].uv;
                uv = {uv.x + 0.37f * static_cast<float>(k), uv.y + 0.29f * static_cast<float>((k * 5) % 7)};
            }
        }
        if (modelled)
        {   // the inner leaf's solid part, toward the room: stiles, bottom rail and one smooth board 8 mm behind their face
            const float f0 = s0 + inner, f1 = s1 + inner;
            Bar(w, a0, b0, a0 + sw, mid, f0, f1, SIDE_R | in);
            Bar(w, a1 - sw, b0, a1, mid, f0, f1, SIDE_L | in);
            Bar(w, a0 + sw, b0, a1 - sw, foot, f0, f1, SIDE_T | in);
            Sheet(i0, i1, foot, mid, f1 - 0.008f, -w.N, true, true);
        }
        // Glazed part: the window's leaf ring on the middle rail. The panes take the window's rectangle.
        for (int layer = 0; layer < (modelled ? 2 : 1); ++layer)
        {
            const float dz = static_cast<float>(layer) * inner;
            const size_t first = b_.mesh().vertices.size();
            GlazedLeaf(w, a0, mid, a1, b1, s0 + dz, s1 + dz, gz + dz, sw, false,
                       fl.glassFlags | extraFlags | (layer ? VF_INNER_PANE : 0u), midH, layer ? in : 0u);
            auto& vs = b_.mesh().vertices;
            for (size_t i = first; i < vs.size(); ++i)
            {
                if (vs[i].material == MAT_GLASS && room) vs[i].windowRect = {room->wx0, room->wy0, room->wx1, room->wy1};
                if (layer) vs[i].flags |= VF_NO_SNOW;                  // between the panes
            }
        }
        // Pull handle on the stile beside the window, 1 m above the threshold (appendix 3, note 4): a painted steel bow.
        const float hu = o.u1 - BALCONY_DOOR_HANDLE_IN, hv = b0 + 1.0f, hs = 0.006f;
        Bar(w, hu - hs, hv - 0.055f, hu + hs, hv - 0.043f, s0 - 0.022f, s0, SIDE_ALL);
        Bar(w, hu - hs, hv + 0.043f, hu + hs, hv + 0.055f, s0 - 0.022f, s0, SIDE_ALL);
        Bar(w, hu - hs, hv - 0.055f, hu + hs, hv + 0.055f, s0 - 0.030f, s0 - 0.022f, SIDE_ALL);
        MarkRoomSide(w, door0);
        barCell_ = cell;
        b_.panel = room;
    }

    Flat FlatFor(int wallId, int sec, int bay, int floor) const
    {
        Flat fl;
        uint64_t fk = HashU(static_cast<uint64_t>(wallId), static_cast<uint64_t>(sec), static_cast<uint64_t>(bay / 2),
                            static_cast<uint64_t>(floor));
        fl.seed = H(fk, 11);
        bool heroFlat = isMain_ && wallId == 0 && sec == heroSec_ && floor == heroFloor_ && bay / 2 == heroBay_ / 2;
        fl.hero = heroFlat && bay == heroBay_;
        bool lit = !heroFlat && H(fk, 12) < litChance_;
        bool curtain = H(fk, 13) < curtainChance_;
        fl.glassFlags = (lit ? VF_GLASS_LIT : 0u) | (curtain ? VF_CURTAIN : 0u) | (fl.hero ? VF_HERO : 0u);
        if (wallId == 0 && sec == realSec_ && floor == realFloor_ && (bay == realBays_[0] || bay == realBays_[1]))
            fl.glassFlags = VF_REAL_INTERIOR | (fl.hero ? VF_HERO : 0u);
        return fl;
    }

    // ------------------------------------------------------------------ cells
    void WindowPanel(const Wall& w, float u0, float v0, const Flat& fl, uint64_t key)
    {
        float ww = std::min(1.5f, W_ * 0.6f);
        UVRect o{u0 + 0.5f * (W_ - ww), v0 + 0.85f, u0 + 0.5f * (W_ + ww), v0 + 0.85f + 1.45f};
        PanelMap pm;
        BeginPanel(pm, w, u0, v0, W_, fh_, &o, key);
        PanelSlab(w, u0, v0, W_, fh_, {o});
        Reveal(w, o, 0.0f, 0.22f);
        Sill(w, o, 0.0f);
        // A PVC replacement takes out the whole wooden box (facade_life fits the PVC window), so its opening gets no
        // joinery. Never the hero window or the modelled rooms' windows.
        bool pvc = !fl.hero && (fl.glassFlags & VF_REAL_INTERIOR) == 0u && H(key, 0x5CC) < pvcChance_;
        if (!pvc) WindowJoinery(w, o, 0.12f, fl, key, 0);
        if (fl.hero) AddMarker("hero_window", At(w, 0.5f * (o.u0 + o.u1), 0.5f * (o.v0 + o.v1), 0.155f), w.N);
        if (FacadeSlot* s = NewSlot(FacadeSlot::kWindow, w, u0, v0, W_, fh_, o, 0.0f))
        {
            s->frameD = 0.12f;
            s->flatSeed = fl.seed;
            s->lit = (fl.glassFlags & VF_GLASS_LIT) != 0;
            s->curtain = (fl.glassFlags & VF_CURTAIN) != 0;
            s->hero = fl.hero;
            s->pvc = pvc;
        }
        ResetState();
    }

    void BlankPanel(const Wall& w, float u0, float v0, float pw, float phh, uint64_t key)
    {
        PanelMap pm;
        BeginPanel(pm, w, u0, v0, pw, phh, nullptr, key);
        PanelSlab(w, u0, v0, pw, phh, {});
        ResetState();
    }

    void LoggiaCell(const Wall& w, float u0, float v0, const Flat& fl, uint64_t key)
    {
        const float ft = 0.14f, slabT = 0.22f, parH = 1.0f, parT = 0.08f;
        UVRect op{u0 + ft, v0 + parH, u0 + W_ - ft, v0 + fh_ - slabT};
        PanelMap pm;
        BeginPanel(pm, w, u0, v0, W_, fh_, &op, key);
        PanelSlab(w, u0, v0, W_, fh_, {op});
        b_.Rect(At(w, op.u0, op.v0, 0), At(w, op.u1, op.v0, parT), kUp); // parapet top (the loggia "sill")

        // Interior of the recess.
        b_.facade = false;
        b_.flags = VF_LOGGIA;
        b_.Rect(At(w, op.u0, v0, parT), At(w, op.u1, op.v0, parT), -w.N); // parapet back
        {   // floor slab: walked concrete (MAT_TREAD), worn most at the balcony door's threshold (roof_shared.h)
            const float dc = op.u0 + 0.575f;   // the door's centre (door below)
            PanelMap fm;
            fm.origin = At(w, dc, v0, Ld_);
            fm.right = w.R;
            fm.up = w.N;
            fm.normal = kUp;
            fm.w = std::max(dc - op.u0, op.u1 - dc);
            fm.h = Ld_ - parT;
            fm.wx0 = 0.15f;   // traffic: one flat's balcony
            fm.wy1 = 1.0f;
            const uint32_t mat = b_.material;
            b_.panel = &fm;
            b_.material = MAT_TREAD;
            b_.Rect(At(w, op.u0, v0, parT), At(w, op.u1, v0, Ld_), kUp);
            b_.material = mat;
            b_.panel = &pm;
        }
        b_.flags = VF_LOGGIA | VF_NO_SNOW;
        b_.Rect(At(w, op.u0, op.v1, 0), At(w, op.u1, op.v1, Ld_), -kUp);   // soffit of the slab above
        b_.flags = VF_LOGGIA;
        b_.Rect(At(w, op.u0, v0, 0), At(w, op.u0, op.v1, Ld_), w.R);       // side fins
        b_.Rect(At(w, op.u1, v0, 0), At(w, op.u1, op.v1, Ld_), -w.R);

        UVRect door{op.u0 + 0.2f, v0, op.u0 + 0.95f, v0 + 2.1f};
        UVRect win{op.u0 + 1.1f, v0 + 0.85f, op.u1 - 0.2f, v0 + 2.25f};
        b_.Rect(At(w, op.u0, v0, Ld_), At(w, op.u1, op.v1, Ld_), w.N,
                {{At(w, door.u0, door.v0, Ld_), At(w, door.u1, door.v1, Ld_)}, {At(w, win.u0, win.v0, Ld_), At(w, win.u1, win.v1, Ld_)}});
        Reveal(w, door, Ld_, Ld_ + 0.12f, false);
        Reveal(w, win, Ld_, Ld_ + 0.12f);

        // Joinery of the flat's back wall: the window's own rect drives the interior room.
        PanelMap bp = pm;
        bp.wx0 = win.u0 - u0;
        bp.wy0 = win.v0 - v0;
        bp.wx1 = win.u1 - u0;
        bp.wy1 = win.v1 - v0;
        b_.panel = &bp;
        WindowJoinery(w, win, Ld_ + 0.04f, fl, key, VF_LOGGIA);
        PanelMap dp = pm;
        dp.wx0 = door.u0 - u0;
        dp.wy0 = door.v0 - v0;
        dp.wx1 = door.u1 - u0;
        dp.wy1 = door.v1 - v0;
        DoorJoinery(w, door, Ld_ + 0.04f, fl, key, dp, VF_LOGGIA);
        if (fl.hero) AddMarker("hero_window", At(w, 0.5f * (win.u0 + win.u1), 0.5f * (win.v0 + win.v1), Ld_ + 0.075f), w.N);
        b_.panel = &pm;

        if (FacadeSlot* s = NewSlot(FacadeSlot::kLoggia, w, u0, v0, W_, fh_, op, 0.0f))
        {
            s->frameD = Ld_;
            s->bx0 = win.u0 - u0;
            s->by0 = win.v0 - v0;
            s->bx1 = win.u1 - u0;
            s->by1 = win.v1 - v0;
            s->flatSeed = fl.seed;
            s->lit = (fl.glassFlags & VF_GLASS_LIT) != 0;
            s->curtain = (fl.glassFlags & VF_CURTAIN) != 0;
            s->hero = fl.hero;
            s->parapetY = parH;
            s->parapetT = parT;
            s->glazed = H(key, 30) < glazedChance_;
            if (s->glazed)
            {
                float gd = 0.02f + H(key, 34) * 0.06f;
                s->glazeD0 = gd - 0.004f;
                s->glazeD1 = gd + 0.06f;
            }
            else
            {
                if (H(key, 41) < 0.35f)
                {
                    int rods = 3 + static_cast<int>(H(key, 42) * 2.0f);
                    for (int r = 0; r < rods; ++r)
                        if (0.25f + 0.2f * static_cast<float>(r) <= Ld_ - 0.15f) ++s->rackRods;
                    s->rackSag = 0.02f + H(key, 43) * 0.05f;
                    s->rackY = op.v1 - 0.22f - v0;
                }
                s->downPipe = H(key, 44) < 0.2f;
                s->crate = H(key, 45) < 0.3f;
                if (s->crate)
                {
                    s->crateX0 = op.u0 + 0.05f + H(key, 46) * 1.4f - u0;
                    s->crateTop = 0.35f + H(key, 47) * 0.3f;
                }
            }
        }

        if (H(key, 30) < glazedChance_)
            GlazedLoggia(w, op, key, fl);
        else
            LoggiaClutter(w, op, v0, key);
        ResetState();
    }

    // Residents' enclosure above the parapet: mismatched frames, sash counts, the odd plywood pane.
    void GlazedLoggia(const Wall& w, const UVRect& op, uint64_t key, const Flat& fl)
    {
        b_.facade = false;
        b_.flags = VF_LOGGIA;
        b_.material = H(key, 31) < 0.55f ? MAT_FRAME : MAT_RUST_METAL;
        b_.seed = H(key, 32);
        int nS = 3 + static_cast<int>(H(key, 33) * 2.999f);
        float gd = 0.02f + H(key, 34) * 0.06f;
        float t = 0.045f + H(key, 35) * 0.02f;
        float fdp = 0.06f;
        float transom = H(key, 36) < 0.5f ? op.v1 - 0.38f - H(key, 37) * 0.15f : -1.0f;
        Bar(w, op.u0, op.v0, op.u1, op.v0 + t, gd, gd + fdp);
        Bar(w, op.u0, op.v1 - t, op.u1, op.v1, gd, gd + fdp);
        float span = (op.u1 - op.u0) / static_cast<float>(nS);
        for (int k = 0; k <= nS; ++k)
        {
            float uk = op.u0 + span * static_cast<float>(k);
            float a = Clamp(uk - t * 0.5f, op.u0, op.u1 - t);
            Bar(w, a, op.v0 + t, a + t, op.v1 - t, gd - 0.004f, gd + fdp);
        }
        uint32_t paneFlags = (fl.glassFlags & (VF_CURTAIN | VF_REAL_INTERIOR)) | VF_LOGGIA | VF_GLASS_ENCLOSURE;
        for (int k = 0; k < nS; ++k)
        {
            float a = op.u0 + span * static_cast<float>(k) + t * 0.5f;
            float c = op.u0 + span * static_cast<float>(k + 1) - t * 0.5f;
            if (k == 0) a = op.u0 + t;
            if (k == nS - 1) c = op.u1 - t;
            bool ply = H(key, 50 + static_cast<uint64_t>(k)) < 0.08f;
            if (transom > 0)
            {
                Bar(w, a, transom, c, transom + t, gd, gd + fdp);
                Pane(w, a, op.v0 + t, c, transom, gd + 0.03f, paneFlags, ply);
                Pane(w, a, transom + t, c, op.v1 - t, gd + 0.03f, paneFlags, false);
            }
            else
                Pane(w, a, op.v0 + t, c, op.v1 - t, gd + 0.03f, paneFlags, ply);
        }
    }

    // Washing lines, a down pipe or a crate inside open loggias.
    void LoggiaClutter(const Wall& w, const UVRect& op, float v0, uint64_t key)
    {
        b_.facade = false;
        b_.flags = VF_LOGGIA;
        b_.material = MAT_RUST_METAL;
        b_.seed = H(key, 40);
        if (H(key, 41) < 0.35f)
        {
            int rods = 3 + static_cast<int>(H(key, 42) * 2.0f);
            float sag = 0.02f + H(key, 43) * 0.05f;
            b_.material = MAT_CLOTH;   // washing line, not rod
            b_.seed = ClothSeed(CLOTH_ROPE, H(key, 40));
            b_.flags = VF_LOGGIA | VF_NO_SNOW;
            for (int r = 0; r < rods; ++r)
            {
                float d = 0.25f + 0.2f * static_cast<float>(r);
                if (d > Ld_ - 0.15f) break;
                float y = op.v1 - 0.22f;
                const std::vector<V3> pts = CordPoints(At(w, op.u0, y, d), At(w, op.u1, y, d), sag, 4);
                b_.Tube(pts, std::vector<float>(pts.size(), kRackCord), 5, false, false);
            }
        }
        b_.flags = VF_LOGGIA;
        b_.material = MAT_RUST_METAL;
        b_.seed = H(key, 40);
        if (H(key, 44) < 0.2f)
            b_.Pole(At(w, op.u1 - 0.1f, v0, Ld_ - 0.1f), At(w, op.u1 - 0.1f, op.v1, Ld_ - 0.1f), 0.03f, 0.03f, 8, false, false);
        if (H(key, 45) < 0.3f)
        {
            b_.material = MAT_FRAME;
            float a = op.u0 + 0.05f + H(key, 46) * 1.4f;
            b_.Box(At(w, a, v0, Ld_ - 0.6f), At(w, a + 0.5f, v0 + 0.35f + H(key, 47) * 0.3f, Ld_ - 0.08f), F_NY);
        }
    }

    // Stair tower: protrudes 0.3 m, half-floor-offset stairwell glazing, entrance, canopy, steps, lights.
    void StairTower(const Wall& w, int sec, float u0)
    {
        const float P = entrance::kTowerOut, s = sw_ * 0.5f;
        // Entrance canopy: a cast slab out from the tower face, its under-face and top heights, and the bulb under it.
        const float canOut = 1.5f, canHalf = 1.4f, canUnder = 2.62f, canTop = 2.78f, bulbOut = 0.5f, bulbY = 2.42f;
        const float tu0 = u0 + s, tu1 = u0 + W_ - s, cu = u0 + 0.5f * W_;
        const float Ttop = Htop_ + ph_;
        const uint64_t tkey = HashU(77, static_cast<uint64_t>(sec));
        std::vector<float> bnd{0.0f};
        for (int k = 0; k + 1 < floors_; ++k) bnd.push_back(plinth_ + (static_cast<float>(k) + 0.5f) * fh_ + 0.1f);
        bnd.push_back(Ttop);
        UVRect door{cu - entrance::kHalfWidth, entrance::kSill, cu + entrance::kHalfWidth, entrance::kHead};
        const float leafD = entrance::kLeafD;
        // One storey of the tower: a cast box of the facade's series (MAT_PANEL, its own crop, no crack twice) with half an
        // open joint at every neighbour. The joint runs round the corners, 1.5 cm deep, to the sealant below.
        auto towerPanel = [&](size_t i, const UVRect& hole) {
            const float j = sw_ * 0.5f, v0 = bnd[i] + (i > 0 ? j : 0.0f), v1 = bnd[i + 1] - (i + 2 < bnd.size() ? j : 0.0f);
            b_.Rect(At(w, tu0, v0, -P), At(w, tu1, v1, -P), w.N, {{At(w, hole.u0, hole.v0, -P), At(w, hole.u1, hole.v1, -P)}});
            auto lips = [&](float ua, float ub, float da, float db) {
                if (i > 0) b_.Rect(At(w, ua, v0, da), At(w, ub, v0, db), -kUp);
                if (i + 2 < bnd.size()) b_.Rect(At(w, ua, v1, da), At(w, ub, v1, db), kUp);
            };
            lips(tu0, tu1, -P, kSealDepth - P);
            // The two sides are the same casting: the front's seed (its tone), and a panel map of their own for the scan.
            const PanelMap* front = b_.panel;
            for (int side = 0; side < 2; ++side)
            {
                const float u = side ? tu1 : tu0, in = side ? tu1 - kSealDepth : tu0 + kSealDepth;
                PanelMap sm;
                sm.origin = At(w, u, bnd[i], side ? -P : 0.0f);
                sm.right = side ? -w.N : w.N;   // left to right as seen from outside
                sm.up = kUp;
                sm.normal = side ? w.R : -w.R;
                sm.w = P;
                sm.h = bnd[i + 1] - bnd[i];
                sm.wx0 = sm.wy0 = sm.wx1 = sm.wy1 = 0;
                b_.panel = &sm;
                b_.Rect(At(w, u, v0, -P), At(w, u, v1, 0), sm.normal);
                lips(std::min(u, in), std::max(u, in), kSealDepth - P, 0.0f);
            }
            b_.panel = front;
        };

        for (size_t i = 0; i + 1 < bnd.size(); ++i)
        {
            float sv0 = bnd[i], sv1 = bnd[i + 1];
            uint64_t key = HashU(tkey, i);
            if (i == 0)
            {
                PanelMap pm;
                BeginPanel(pm, w, u0, sv0, W_, sv1 - sv0, &door, key, -P);
                towerPanel(i, door);
                b_.material = MAT_CONCRETE;
                Reveal(w, door, -P, leafD);
                EntranceDoor(w, door, leafD, key);
                ResetState();
                if (isMain_) AddMarker("entrance_" + std::to_string(sec), At(w, cu, 1.5f, 0.08f), w.N);
                if (std::find(streetPorch_.begin(), streetPorch_.end(), sec) != streetPorch_.end())
                    continue;  // the street track builds this porch (geometry/street*.cpp)
                // Steps (three risers), canopy slab, bulb.
                {   // precast steps with worn nosings (block_roof.cpp); same 2.5 m x 1.7 m footprint as before
                    PorchSteps ps;
                    ps.base = At(w, cu, 0, -P);
                    ps.right = w.R;
                    ps.out = w.N;
                    ps.seed = H(tkey, 6);
                    BuildPorchSteps(b_, ps);
                }
                b_.material = MAT_CONCRETE;
                b_.seed = H(tkey, 6);
                b_.Box(At(w, cu - canHalf, canUnder, -P - canOut), At(w, cu + canHalf, canTop, -P), FaceBitOf(-w.N) | F_NY);
                {   // the snow lying on it
                    SnowLedge cap;
                    cap.back = At(w, cu - canHalf, canTop, -P);
                    cap.right = w.R;
                    cap.out = w.N;
                    cap.width = 2.0f * canHalf;
                    cap.depth = canOut;
                    const V3 n = b_.xf.Dir(w.N);
                    cap.settled = LedgeSnowDepth(-(n.x * SCENE_WIND_TO_X + n.z * SCENE_WIND_TO_Z), 0.0f, 0.0f, 0.0f, snow_);
                    cap.coarse = !isMain_;
                    cap.wander = 0.05f;
                    cap.seed = H(tkey, 7);
                    BuildLedgeCap(b_, cap);
                }
                b_.flags = VF_NO_SNOW;
                b_.Rect(At(w, cu - canHalf, canUnder, -P - canOut), At(w, cu + canHalf, canUnder, -P), -kUp);
                b_.material = MAT_LAMP;
                b_.Box(At(w, cu - 0.07f, 2.5f, -P - 0.16f), At(w, cu + 0.07f, canUnder, -P), FaceBitOf(-w.N) | F_PY);
                ResetState();
                {
                    // The slab hides the bulb from everything above it: the shade it forms (slab_shade.h), fitted
                    // to its open lower outline and limited to receivers above its under-face, so the fog, the
                    // wall above and the bake stop at the slab while the soffit, door and steps stay lit.
                    PointLight& bulb = AddLight(At(w, cu, bulbY, -P - bulbOut), {1.0f, 0.62f, 0.3f}, 7.0f, entranceI_, -1.0f);
                    const V3 outline[4] = {b_.xf.Point(At(w, cu - canHalf, canUnder, -P)),
                                           b_.xf.Point(At(w, cu - canHalf, canUnder, -P - canOut)),
                                           b_.xf.Point(At(w, cu + canHalf, canUnder, -P - canOut)),
                                           b_.xf.Point(At(w, cu + canHalf, canUnder, -P))};
                    ShadeUnderSlab(bulb, outline, canTop - canUnder, b_.xf.Point(At(w, cu, canUnder, -P)).y);
                }
                continue;
            }
            int k = static_cast<int>(i) - 1;
            float wv0 = plinth_ + (static_cast<float>(k) + 0.5f) * fh_ + 0.9f;
            UVRect win{cu - 0.6f, wv0, cu + 0.6f, wv0 + 1.2f};
            PanelMap pm;
            BeginPanel(pm, w, u0, sv0, W_, sv1 - sv0, &win, key, -P);
            towerPanel(i, win);
            b_.material = MAT_CONCRETE;
            Reveal(w, win, -P, -P + 0.2f);
            Sill(w, win, -P);
            // Stairwell joinery, of the flats' profiles: a box, a mullion and two plain sashes with no fortochka, the odd
            // pane boarded up. The housing office painted a whole stairwell at once and in its own dark brown, not in the
            // tenants' white (refphotos/tomsk_panel_khrushchyovka.jpg, the column above the entrance).
            b_.facade = false;
            b_.material = MAT_FRAME;
            const float paint = JoinerySeed(tkey, 1), room = H(tkey, 5);   // the glass's seed is the stairwell's paint
            b_.seed = paint;
            const float bf = 0.055f, bd = 0.094f, mw = 0.0275f, sw = 0.048f, dF = -P + 0.1f;
            const float s0 = dF + 0.014f, s1 = s0 + 0.042f, gz = s0 + 0.022f;
            Bar(w, win.u0, win.v0, win.u0 + bf, win.v1, dF, dF + bd, SIDE_R);
            Bar(w, win.u1 - bf, win.v0, win.u1, win.v1, dF, dF + bd, SIDE_L);
            Bar(w, win.u0 + bf, win.v0, win.u1 - bf, win.v0 + bf, dF, dF + bd, SIDE_T);
            Bar(w, win.u0 + bf, win.v1 - bf, win.u1 - bf, win.v1, dF, dF + bd, SIDE_B);
            Bar(w, cu - mw, win.v0 + bf, cu + mw, win.v1 - bf, dF, dF + bd, SIDE_L | SIDE_R);
            const float lap = 0.002f;                    // the sash runs under the box's edge: no light through the seam
            const float b0 = win.v0 + bf - lap, b1 = win.v1 - bf + lap;
            const float j0 = b0 + sw + lap, j1 = b1 - sw - lap;
            const float bead = isMain_ ? kBeadW : 0.0f;   // beads of 10 mm do not show across the yard
            for (int side = 0; side < 2; ++side)
            {
                const float a0 = (side == 0 ? win.u0 + bf : cu + mw) - lap, a1 = (side == 0 ? cu - mw : win.u1 - bf) + lap;
                const float i0 = a0 + sw + lap, i1 = a1 - sw - lap;
                Bar(w, a0, b0, i0, b1, s0, s1, SIDE_R);
                Bar(w, i1, b0, a1, b1, s0, s1, SIDE_L);
                Bar(w, i0, b0, i1, j0, s0, s1, SIDE_T);
                Bar(w, i0, j1, i1, b1, s0, s1, SIDE_B);
                if (isMain_) Beads(w, i0, j0, i1, j1, gz);
                b_.seed = room;
                Pane(w, i0 + bead, j0 + bead, i1 - bead, j1 - bead, gz, VF_STAIRWELL,
                     H(key, 60 + static_cast<uint64_t>(side)) < 0.12f);
                b_.seed = paint;
            }
            recFloor_ = k;
            if (FacadeSlot* slot = NewSlot(FacadeSlot::kStair, w, u0, sv0, W_, sv1 - sv0, win, -P))
                slot->frameD = 0.1f;
            ResetState();
        }
        RecordSolid(At(w, tu0, 0, -P), At(w, tu1, Ttop + 0.05f, 0));
        RecordSolid(At(w, cu - 1.25f, 0, -P - 1.7f), At(w, cu + 1.25f, 0.45f, -P));
        RecordSolid(At(w, cu - canHalf, 2.5f, -P - canOut), At(w, cu + canHalf, canTop, -P));
        // The sealant at the back of the tower's joints, on the front and both sides.
        b_.material = MAT_SEALANT;
        b_.seed = H(tkey, 11);
        for (size_t i = 1; i + 1 < bnd.size(); ++i)
            b_.Box(At(w, tu0 + kSealDepth, bnd[i] - sw_ * 0.75f, kSealDepth - P), At(w, tu1 - kSealDepth, bnd[i] + sw_ * 0.75f, 0),
                   FaceBitOf(-w.N) | F_PY | F_NY);
        // The flashing cap.
        b_.material = MAT_RUST_METAL;
        b_.Box(At(w, tu0 - 0.03f, Ttop, -P - 0.04f), At(w, tu1 + 0.03f, Ttop + 0.05f, -0.05f), FaceBitOf(-w.N));
        ResetState();

        // Cold tube lights on two landings; one per block stutters on flicker channel 0.
        Rng rng(HashU(seed_, tkey, 9));
        int nL = std::max(1, floors_ - 1);
        int k1 = (sec == flickerSec_) ? 0 : rng.IRange(0, nL - 1);
        int k2 = rng.IRange(0, nL - 1);
        if (k2 == k1) k2 = (k1 + nL / 2 + 1) % nL;
        for (int j = 0; j < 2; ++j)
        {
            int k = j == 0 ? k1 : k2;
            if (j == 1 && k2 == k1) break;
            float y = plinth_ + (static_cast<float>(k) + 0.5f) * fh_ + 1.9f;
            float flick = (sec == flickerSec_ && j == 0) ? 0.0f : -1.0f;
            AddLight(At(w, cu, y, 0.25f), {0.72f, 1.0f, 0.82f}, 4.5f, stairI_, flick);
        }
    }

    // ------------------------------------------------------------------ walls
    void Seams(const Wall& w, int ncol, float pw, const std::vector<bool>& skipCol)
    {
        ResetState();
        b_.material = MAT_SEALANT;
        b_.seed = H(static_cast<uint64_t>(w.id), 90);
        float hw = sw_ * 0.75f;
        for (int k = 0; k <= ncol; ++k)
        {
            float u = static_cast<float>(k) * pw;
            b_.Rect(At(w, u - hw, plinth_, kSealDepth), At(w, u + hw, Htop_ + ph_, kSealDepth), w.N);
        }
        for (int c = 0; c < ncol; ++c)
        {
            if (skipCol[static_cast<size_t>(c)]) continue;
            for (int f = 0; f <= floors_; ++f)
            {
                float v = plinth_ + static_cast<float>(f) * fh_;
                b_.Rect(At(w, static_cast<float>(c) * pw + hw, v - hw, kSealDepth + 0.001f),
                        At(w, static_cast<float>(c + 1) * pw - hw, v + hw, kSealDepth + 0.001f), w.N);
            }
        }
    }

    // gaps: u ranges the band must leave open. The stair towers have their own ground-floor wall in front
    // of the facade, and a band running behind them would close the recessed entrance doors (on a real block
    // the entrance floor is a step above the pavement, below the plinth top, so the doorway cuts the plinth).
    // Each gap ends on a tower side face, which closes the band's cut end and its top ledge.
    void Plinth(const Wall& w, float ext, const std::vector<float>& ventU, const std::vector<std::pair<float, float>>& gaps = {})
    {
        ResetState();
        b_.material = MAT_CONCRETE;
        b_.seed = H(static_cast<uint64_t>(w.id), 91);
        const float pd = -0.04f;
        float ua = -ext, ub = w.len + ext;
        std::vector<Hole> holes;
        std::vector<UVRect> vents;
        for (float uc : ventU)
        {
            UVRect v{uc - 0.25f, 0.3f, uc + 0.25f, 0.55f};
            vents.push_back(v);
            holes.push_back({At(w, v.u0, v.v0, pd), At(w, v.u1, v.v1, pd)});
        }
        std::vector<std::pair<float, float>> runs;  // the band between the gaps, left to right
        float start = ua;
        std::vector<std::pair<float, float>> sorted = gaps;
        std::sort(sorted.begin(), sorted.end());
        for (const auto& g : sorted)
        {
            if (g.first > start) runs.push_back({start, std::min(g.first, ub)});
            start = std::max(start, g.second);
        }
        if (start < ub) runs.push_back({start, ub});
        for (const auto& r : runs)
        {
            std::vector<Hole> runHoles;
            for (size_t i = 0; i < vents.size(); ++i)
                if (vents[i].u0 >= r.first && vents[i].u1 <= r.second) runHoles.push_back(holes[i]);
            b_.Rect(At(w, r.first, 0, pd), At(w, r.second, plinth_, pd), w.N, runHoles);
            b_.Rect(At(w, r.first, plinth_, pd), At(w, r.second, plinth_, 0), kUp);
        }
        if (ext > 0)
        {
            b_.Rect(At(w, ua, 0, pd), At(w, ua, plinth_, 0), -w.R);
            b_.Rect(At(w, ub, 0, pd), At(w, ub, plinth_, 0), w.R);
        }
        for (size_t i = 0; i < vents.size(); ++i)
        {
            const UVRect& v = vents[i];
            b_.material = MAT_CONCRETE;
            b_.flags = VF_NO_SNOW;
            Reveal(w, v, pd, 0.14f);
            float h = H(HashU(static_cast<uint64_t>(w.id), i), 92);
            b_.material = h < 0.55f ? MAT_RUST_METAL : (h < 0.85f ? MAT_SEALANT : MAT_FRAME);
            b_.Rect(At(w, v.u0, v.v0, 0.14f), At(w, v.u1, v.v1, 0.14f), w.N);
            b_.flags = 0;
        }
    }

    void LongWall(const Wall& w, BlockInfo& info)
    {
        std::vector<bool> skip(static_cast<size_t>(nb_), false);
        std::vector<float> vents;
        std::vector<std::pair<float, float>> towerGaps;
        for (int c = 0; c < nb_; ++c)
        {
            int sec = c / bps_, bay = c % bps_;
            float u0 = w.id == 0 ? static_cast<float>(c) * W_ : L_ - static_cast<float>(c + 1) * W_;
            int col = static_cast<int>(std::lround(u0 / W_));
            bool tower = w.id == 0 && bay == stairBay_;
            if (tower)
            {
                skip[static_cast<size_t>(col)] = true;
                recCol_ = col;
                StairTower(w, sec, u0);
                // The band stops on the tower's side faces (half a seam inside the bay), not on the bay line:
                // ending it at the bay line left a 12.5 mm see-through slit beside every tower below the
                // plinth top, where no panel or sealant closes the wall.
                towerGaps.push_back({u0 + 0.5f * sw_, u0 + W_ - 0.5f * sw_});
                info.entranceX.push_back(-L_ * 0.5f + u0 + 0.5f * W_);
                continue;
            }
            if (bay % 2 == 1) vents.push_back(u0 + 0.5f * W_);
            bool loggia = pattern_[static_cast<size_t>(bay) % pattern_.size()] == 1;
            for (int f = 0; f < floors_; ++f)
            {
                float v0 = plinth_ + static_cast<float>(f) * fh_;
                uint64_t key = HashU(static_cast<uint64_t>(w.id), static_cast<uint64_t>(c), static_cast<uint64_t>(f), 5);
                Flat fl = FlatFor(w.id, sec, bay, f);
                recCol_ = col;
                recFloor_ = f;
                if (loggia)
                    LoggiaCell(w, u0, v0, fl, key);
                else
                    WindowPanel(w, u0, v0, fl, key);
            }
            BlankPanel(w, u0, Htop_, W_, ph_, HashU(static_cast<uint64_t>(w.id), static_cast<uint64_t>(c), 999));
        }
        Seams(w, nb_, W_, skip);
        Plinth(w, 0.04f, vents, towerGaps);
    }

    void EndWall(const Wall& w)
    {
        int n = std::max(1, static_cast<int>(std::lround(D_ / W_)));
        float pw = D_ / static_cast<float>(n);
        for (int i = 0; i < n; ++i)
        {
            float u0 = static_cast<float>(i) * pw;
            for (int f = 0; f < floors_; ++f)
                BlankPanel(w, u0, plinth_ + static_cast<float>(f) * fh_, pw, fh_,
                           HashU(static_cast<uint64_t>(w.id), static_cast<uint64_t>(i), static_cast<uint64_t>(f), 6));
            BlankPanel(w, u0, Htop_, pw, ph_, HashU(static_cast<uint64_t>(w.id), static_cast<uint64_t>(i), 998));
        }
        Seams(w, n, pw, std::vector<bool>(static_cast<size_t>(n), false));
        Plinth(w, 0.0f, {D_ * 0.3f, D_ * 0.7f});
    }

    // ------------------------------------------------------------------ roof
    void Roof(const std::vector<Wall>& walls)
    {
        ResetState();
        const V3 windLocal{b_.xf.c * SCENE_WIND_TO_X - b_.xf.s * SCENE_WIND_TO_Z, 0.0f,
                           b_.xf.s * SCENE_WIND_TO_X + b_.xf.c * SCENE_WIND_TO_Z};
        for (const Wall& w : walls)
        {
            b_.material = MAT_CONCRETE;
            b_.seed = H(static_cast<uint64_t>(w.id), 93);
            b_.Rect(At(w, 0.25f, Htop_, 0.25f), At(w, w.len - 0.25f, Htop_ + ph_, 0.25f), -w.N);
            float ua = w.id < 2 ? -0.05f : 0.3f, ub = w.id < 2 ? w.len + 0.05f : w.len - 0.3f;
            b_.material = MAT_RUST_METAL;
            const bool butts = w.id >= 2;   // the end caps butt the long ones
            RoofLedgeBox(b_, At(w, ua, Htop_ + ph_, -0.05f), At(w, ub, Htop_ + ph_ + 0.035f, 0.3f), windLocal,
                         butts && std::fabs(w.N.z) > 0.5f, butts && std::fabs(w.N.x) > 0.5f);
        }
        // The membrane is emitted after the roof furniture (BuildRoofMembrane, block_roof.cpp), which shelters, scours
        // and melts its snow; the wind is the scene's (roof_shared.h) turned into this block's frame.
        RoofSite site;
        site.x0 = -L_ * 0.5f + 0.25f;
        site.x1 = L_ * 0.5f - 0.25f;
        site.z0 = 0.25f;
        site.z1 = D_ - 0.25f;
        site.y = Htop_;
        site.parapetH = ph_;
        site.windLocal = windLocal;
        site.seed = H(94, 0);

        Rng rng(HashU(seed_, 4242));
        int antennas = 0;
        for (int sec = 0; sec < sections_; ++sec)
        {
            float sx0 = -L_ * 0.5f + static_cast<float>(sec * bps_) * W_;
            float sx1 = sx0 + static_cast<float>(bps_) * W_;
            float sc = sx0 + (static_cast<float>(stairBay_) + 0.5f) * W_;
            // Elevator machine room over the stair.
            b_.material = MAT_CONCRETE;
            b_.seed = rng.Uniform();
            b_.Box({sc - 1.6f, Htop_, 0.9f}, {sc + 1.6f, Htop_ + 2.4f, 4.1f}, F_NY);
            b_.material = MAT_RUST_METAL;
            RoofLedgeBox(b_, {sc - 1.68f, Htop_ + 2.4f, 0.82f}, {sc + 1.68f, Htop_ + 2.46f, 4.18f}, windLocal);
            // the exit door stands on a raised threshold (SP 17.13330.2017: the membrane turned up 250-300 mm at every
            // wall, doors included): a 0.3 m concrete sill block the door sits on, and a low step out onto the roof
            b_.Box({sc - 0.45f, Htop_ + 0.3f, 4.1f}, {sc + 0.45f, Htop_ + 2.2f, 4.14f}, F_NY | F_NZ);
            b_.material = MAT_CONCRETE;
            b_.Box({sc - 0.55f, Htop_, 4.1f}, {sc + 0.55f, Htop_ + 0.3f, 4.3f}, F_NY);
            b_.Box({sc - 0.55f, Htop_, 4.3f}, {sc + 0.55f, Htop_ + 0.15f, 4.6f}, F_NY);
            RecordSolid({sc - 1.68f, Htop_, 0.82f}, {sc + 1.68f, Htop_ + 2.46f, 4.18f});
            RecordSolid({sc - 0.55f, Htop_, 4.1f}, {sc + 0.55f, Htop_ + 0.3f, 4.6f});
            site.obstacles.push_back({sc - 1.6f, 0.9f, sc + 1.6f, 4.1f, 2.4f, 0.0f, sc - 0.55f, sc + 0.55f});
            site.walks.push_back({sc, 4.6f, sc, 6.5f});   // off the door's step (the door faces +z)
            // Roof drain: an internal funnel in its sump mid-roof, well over 0.6 m from the parapets (BuildRoofDrains).
            float xd = 0.5f * (sx0 + sx1) + rng.Range(-2.0f, 2.0f);
            site.drains.push_back({xd, D_ * 0.5f});
            RecordSolid({xd - 0.19f, Htop_ - 0.02f, D_ * 0.5f - 0.19f}, {xd + 0.19f, Htop_ + 0.11f, D_ * 0.5f + 0.19f});
            // Vent stacks.
            int nv = rng.IRange(2, 3);
            for (int i = 0; i < nv; ++i)
            {
                float x = rng.Range(sx0 + 1.0f, sx1 - 1.0f);
                if (std::fabs(x - sc) < 2.2f) x = sc + (x < sc ? -2.4f : 2.4f);
                float z = rng.Range(5.5f, D_ - 1.5f);
                float h = rng.Range(0.7f, 1.3f);
                b_.material = MAT_CONCRETE;
                b_.seed = rng.Uniform();
                b_.Box({x - 0.25f, Htop_, z - 0.25f}, {x + 0.25f, Htop_ + h, z + 0.25f}, F_NY);
                b_.material = MAT_RUST_METAL;
                RoofLedgeBox(b_, {x - 0.32f, Htop_ + h + 0.1f, z - 0.32f}, {x + 0.32f, Htop_ + h + 0.14f, z + 0.32f}, windLocal);
                b_.Pole({x, Htop_ + h, z}, {x, Htop_ + h + 0.1f, z}, 0.04f, 0.04f, 6, false, false);
                RecordSolid({x - 0.32f, Htop_, z - 0.32f}, {x + 0.32f, Htop_ + h + 0.14f, z + 0.32f});
                site.obstacles.push_back({x - 0.25f, z - 0.25f, x + 0.25f, z + 0.25f, h, 1.0f});   // warm flat air
            }
            // Bent TV antennas.
            int na = rng.IRange(0, 2);
            if (sec == sections_ - 1 && antennas < 3) na = std::max(na, 3 - antennas);
            for (int i = 0; i < na; ++i, ++antennas)
            {
                float x = rng.Range(sx0 + 1.0f, sx1 - 1.0f), z = rng.Range(5.0f, D_ - 1.0f);
                float h = rng.Range(2.4f, 4.0f);
                V3 base{x, Htop_, z};
                V3 top = base + V3{rng.Range(-0.25f, 0.25f), h, rng.Range(-0.25f, 0.25f)};
                b_.material = MAT_CONCRETE;
                b_.Box({x - 0.15f, Htop_, z - 0.15f}, {x + 0.15f, Htop_ + 0.2f, z + 0.15f}, F_NY);
                site.obstacles.push_back({x - 0.15f, z - 0.15f, x + 0.15f, z + 0.15f, 0.2f, 0.0f});
                site.walks.push_back({sc, 6.5f, x, z});   // the technician's line to the antenna
                b_.material = MAT_RUST_METAL;
                b_.seed = rng.Uniform();
                b_.Pole(base + V3{0, 0.2f, 0}, top, 0.025f, 0.017f, 6, false, true);
                int bars = rng.IRange(2, 4);
                V3 mast = Normalize(top - base);
                RecordSolid(Min(base, top) - V3{0.8f, 0, 0.8f}, Max(base, top) + V3{0.8f, 0.05f, 0.8f});
                for (int k = 0; k < bars; ++k)
                {
                    float t = 0.72f + 0.28f * static_cast<float>(k) / static_cast<float>(std::max(1, bars - 1));
                    V3 c = Lerp(base, top, t);
                    float ang = rng.Range(0.0f, 2.0f * kPi);
                    V3 d = Normalize(V3{std::cos(ang), 0, std::sin(ang)} - mast * Dot(V3{std::cos(ang), 0, std::sin(ang)}, mast));
                    float l = rng.Range(0.7f, 1.5f) * (1.0f - 0.35f * t);
                    V3 droop{0, -rng.Range(0.0f, 0.35f), 0};
                    std::vector<V3> pts{c - d * (l * 0.5f) + droop * rng.Range(0.0f, 0.6f), c, c + d * (l * 0.5f) + droop};
                    b_.Tube(pts, {0.011f, 0.011f, 0.009f}, 6, true, true);
                }
            }
        }
        BuildRoofMembrane(b_, site);
        BuildRoofDetails(b_, site);
        BuildRoofDrains(b_, site);
        ResetState();
    }
};

} // namespace

BlockInfo BuildBlock(const Config& cfg, const std::string& section, bool isMain, MeshBuilder& b, SceneGeometry& scene)
{
    BlockGen g(cfg, section, isMain, b, scene);
    BlockInfo info = g.Run();
    b.xf = Xform{};
    return info;
}

// Same keys and clamps as BlockGen's constructor and LongWall's tower placement; geomtest checks every frame
// against the built mesh (doorway clear, plinth closed at the jambs, entrance markers where the frames say).
std::vector<EntranceFrame> EntranceFrames(const Config& cfg)
{
    std::vector<EntranceFrame> out;
    for (const std::string& sec : cfg.SectionsWithPrefix("block."))
    {
        const float3 o = cfg.Vec3(sec, "origin", {0, 0, 0});
        const Xform xf = Xform::RotY(cfg.Num(sec, "facing_degrees", 0), {o.x, o.y, o.z});
        const int sections = std::max(1, cfg.Int(sec, "sections", 4)), bps = std::max(1, cfg.Int(sec, "bays_per_section", 6));
        const int stairBay = cfg.Int(sec, "stair_bay", 2);
        if (stairBay < 0 || stairBay >= bps) continue; // LongWall never meets the tower bay
        const float W = std::max(2.0f, cfg.Num(sec, "panel_width", 3.0f)), sw = cfg.Num(sec, "seam_width", 0.025f);
        const float L = static_cast<float>(sections * bps) * W;
        std::vector<float> porches = cfg.List(sec, "street_porch");
        for (int s = 0; s < sections; ++s)
        {
            EntranceFrame f;
            f.block = sec;
            f.section = s;
            f.streetPorch = std::find(porches.begin(), porches.end(), static_cast<float>(s)) != porches.end();
            const float cx = -0.5f * L + (static_cast<float>(s * bps + stairBay) + 0.5f) * W;
            f.sill = xf.Point({cx, entrance::kSill, -entrance::kTowerOut});
            f.right = Normalize(xf.Dir({1, 0, 0}));
            f.out = Normalize(xf.Dir({0, 0, -1}));
            f.halfWidth = entrance::kHalfWidth;
            f.sillY = entrance::kSill;
            f.headY = entrance::kHead;
            f.recess = entrance::kTowerOut + entrance::kLeafD;
            f.jamb = 0.5f * W - 0.5f * sw;
            f.plinth = cfg.Num(sec, "plinth_height", 1.2f);
            out.push_back(f);
        }
    }
    return out;
}

} // namespace sw::geo
