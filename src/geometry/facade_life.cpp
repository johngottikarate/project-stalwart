// facade_life.cpp - the residents' additions to the panel blocks, built after every block.
//
// References (docs/agent-reports/resumed-scenery.md): residents enclose loggias themselves with whatever frame
// they could get (wood, aluminium, later white PVC), so neighbouring loggias never match; some glazing is
// pushed out past the parapet. Satellite dishes are 0.55-0.6 m offset dishes on L-brackets, all aimed at
// the same satellite. Split AC units hang under windows on brackets. Laundry is dried on loggia racks and
// on lines on brackets outside windows; rugs are aired over the parapet. Old roof TV masts with guy wires
// feed coax that runs over the parapet and down the facade.
//
// Everything is emitted in world space (b.xf = identity) from BlockInfo::slots, which describe each
// window / loggia cell as panelOrigin + right * x + up * y - normal * d (d > 0 into the building).
// Clearances: at least 1.2 cm off any panel face; nothing deeper than the window reveal or loggia void.
#include "geometry/facade_life.h"
#include "geometry/block_roof.h"
#include "shared/roof_shared.h"
#include "geometry/hung_cloth.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>

namespace sw::geo {
namespace {

constexpr V3 kUp{0, 1, 0};
constexpr float kGap = 0.012f; // clearance between attached objects and the concrete

// OBox-style skip bits for CellBox (axes x = right, y = up, z = depth into the wall).
constexpr uint32_t kSkipLeft = 1u << 0, kSkipRight = 1u << 1, kSkipBottom = 1u << 2, kSkipTop = 1u << 3;
// CellBox's z axis is s.normal (outward) while d runs into the wall, so OBox's bit 4 (-z) is the face toward the wall
// and bit 5 (+z) the outward face. These two were swapped until 2026-12-19: every kSkipBack box lost its front face.
constexpr uint32_t kSkipBack = 1u << 4;  // the face toward the wall (normal = -outward)
constexpr uint32_t kSkipFront = 1u << 5; // the outward face

// ---- mirror of shaders/noise.hlsli HashF, so MAT_FRAME seeds can be picked for a paint colour ----
uint32_t ShaderHashU(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float ShaderHashF(float s)
{
    uint32_t u;
    std::memcpy(&u, &s, sizeof(u));
    return static_cast<float>(ShaderHashU(u * 747796405u + 2891336453u) >> 8) * (1.0f / 16777216.0f);
}
enum Paint { kWhite = 0, kBrown = 1, kBareWood = 2 };
// ShadeFrame: pick = HashF(seed + 0.123): < 0.5 faded white, < 0.82 brown, else bare grey wood.
float FrameSeed(Rng& r, Paint p)
{
    for (int i = 0; i < 200; ++i)
    {
        float s = r.Uniform();
        float k = ShaderHashF(s + 0.123f);
        if ((p == kWhite && k < 0.5f) || (p == kBrown && k >= 0.5f && k < 0.82f) || (p == kBareWood && k >= 0.82f)) return s;
    }
    return r.Uniform();
}

// MAT_CLOTH seed ranges (shaders/life.hlsli): [0, 0.85) laundry, [0.85, 0.92) rope, [0.92, 1) rug.
float LaundrySeed(Rng& r) { return r.Range(0.0f, 0.849f); }
float RopeSeed(Rng& r) { return r.Range(0.851f, 0.919f); }
float RugSeed(Rng& r) { return r.Range(0.921f, 0.999f); }

V3 P(const FacadeSlot& s, float x, float y, float d) { return s.panelOrigin + s.right * x + kUp * y - s.normal * d; }

struct SlotRef
{
    int block = 0;
    size_t index = 0;
};

enum Use : uint32_t
{
    U_REVEAL = 1,      // PVC replacement in the window reveal
    U_SILL = 2,        // flower box on the sill
    U_BELOW = 4,       // under the window: AC unit or laundry bracket
    U_STRIP_L = 8,     // blank panel strip left of the window (dish, cable)
    U_STRIP_R = 16,    // right of the window
    U_PARAPET = 32,    // outside of the loggia parapet: AC, lines, rug, flower box, dish, cladding
    U_INSIDE = 64,     // laundry inside the loggia
    U_GLAZED = 128,    // enclosed (by the block or here)
    U_FRONT = 256,     // glazing pushed out in front of the loggia (bump-out)
    U_LINE = 512,      // washing hung out of the window: the sill itself is free
};

struct Stats
{
    int glazed = 0, bumpOut = 0, cladding = 0, pvc = 0, lines = 0, cloths = 0, rugs = 0, dishes = 0, ac = 0, boxes = 0,
        antennas = 0, cables = 0, caps = 0, capsBroken = 0;
    size_t capTris = 0;
};

class Life
{
public:
    Life(const Config& cfg, MeshBuilder& b, std::vector<LaundryLine>* lines) : b_(b), lines_(lines), rng_(1)
    {
        const char* s = "facade_life";
        seed_ = static_cast<uint64_t>(cfg.Int(s, "seed", 1972));
        rng_ = Rng(HashU(seed_, 0xFACADE));
        glazeChance_ = cfg.Num(s, "glaze_chance", 0.3f);
        laundryChance_ = cfg.Num(s, "laundry_loggia_chance", 0.3f);
        outsideLines_ = cfg.Int(s, "laundry_outside", 8);
        rugs_ = cfg.Int(s, "rugs", 3);
        dishes_ = cfg.Int(s, "dishes", 8);
        float3 aim = cfg.Vec3(s, "dish_aim", {-0.35f, 0.40f, -0.85f});
        aim_ = Normalize(V3{aim.x, aim.y, aim.z});
        acUnits_ = cfg.Int(s, "ac_units", 5);
        boxes_ = cfg.Int(s, "flower_boxes", 14);
        antennas_ = cfg.Int(s, "roof_antennas", 5);
        cables_ = cfg.Int(s, "cables", 5);
        snow_ = cfg.Num("weather", "snow", 0.0f);
    }

    void Run(const std::vector<BlockInfo>& blocks)
    {
        blocks_ = &blocks;
        const size_t v0 = b_.mesh().vertices.size(), i0 = b_.mesh().indices.size();
        b_.xf = Xform{};
        Reset();
        for (size_t bi = 0; bi < blocks.size(); ++bi)
            for (size_t si = 0; si < blocks[bi].slots.size(); ++si)
            {
                const FacadeSlot& s = blocks[bi].slots[si];
                SlotRef r{static_cast<int>(bi), si};
                uses_[Key(r)] = s.glazed ? U_GLAZED : 0u;
                grid_[std::make_tuple(static_cast<int>(bi), s.wall, s.floor, s.column)] = r;
                if (s.kind == FacadeSlot::kWindow) windows_.push_back(r);
                if (s.kind == FacadeSlot::kLoggia) loggias_.push_back(r);
            }

        GlazeLoggias();
        Dishes();
        AntennasAndFeeds();
        AcUnits();
        PvcWindows();
        FlowerBoxes();
        Laundry();
        Cables();
        SnowCaps();   // last: snow lies on what the residents left free

        // Undersides never take snow.
        Mesh& m = b_.mesh();
        for (size_t i = v0; i < m.vertices.size(); ++i)
            if (m.vertices[i].normal.y < -0.3f && m.vertices[i].material != MAT_SNOW) m.vertices[i].flags |= VF_NO_SNOW;
        Reset();
        std::printf("[facade_life] %d glazed loggias (%d pushed out, %d clad parapets), %d PVC windows, %d lines with %d garments, "
                    "%d rugs, %d dishes, %d AC units, %d flower boxes, %d antennas, %d cables; %zu verts, %zu tris\n",
                    st_.glazed, st_.bumpOut, st_.cladding, st_.pvc, st_.lines, st_.cloths, st_.rugs, st_.dishes, st_.ac,
                    st_.boxes, st_.antennas, st_.cables, m.vertices.size() - v0, (m.indices.size() - i0) / 3);
        std::printf("[facade_life] %d snow caps on sills and rails (%d broken by an opened sash), %zu tris\n", st_.caps, st_.capsBroken, st_.capTris);
        std::fflush(stdout);
    }

private:
    MeshBuilder& b_;
    std::vector<LaundryLine>* lines_;
    float maxLen_ = 1.0f;   // of the line being hung
    static constexpr float kNearZ = 40.0f, kRearZ = 6.0f, kThirdFloorTop = 10.0f;
    Rng rng_;
    uint64_t seed_ = 1972;
    float glazeChance_, laundryChance_;
    int outsideLines_, rugs_, dishes_, acUnits_, boxes_, antennas_, cables_;
    float snow_ = 0;
    V3 aim_;
    const std::vector<BlockInfo>* blocks_ = nullptr;
    std::vector<SlotRef> windows_, loggias_;
    std::map<uint64_t, uint32_t> uses_;
    std::map<std::tuple<int, int, int, int>, SlotRef> grid_;
    Stats st_;

    // ------------------------------------------------------------------ bookkeeping
    static uint64_t Key(SlotRef r) { return (static_cast<uint64_t>(r.block) << 32) | r.index; }
    const FacadeSlot& S(SlotRef r) const { return (*blocks_)[static_cast<size_t>(r.block)].slots[r.index]; }
    const BlockInfo& Blk(SlotRef r) const { return (*blocks_)[static_cast<size_t>(r.block)]; }
    uint32_t& UseOf(SlotRef r) { return uses_[Key(r)]; }
    bool Free(SlotRef r, uint32_t mask) { return (UseOf(r) & mask) == 0; }
    float H(SlotRef r, uint64_t salt) const { return Hash01(seed_, static_cast<uint64_t>(r.block), r.index, salt); }
    // The camera mostly looks along +Z: facades facing -Z get first pick of the visible clutter.
    float Score(SlotRef r, uint64_t salt) const { return H(r, salt) + (S(r).normal.z < -0.5f ? 0.7f : 0.0f); }

    std::vector<SlotRef> Ranked(const std::vector<SlotRef>& in, uint64_t salt) const
    {
        std::vector<std::pair<float, SlotRef>> v;
        for (SlotRef r : in) v.push_back({Score(r, salt), r});
        std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<SlotRef> out;
        for (auto& p : v) out.push_back(p.second);
        return out;
    }
    bool Neighbour(SlotRef r, int dc, int df, SlotRef& out) const
    {
        const FacadeSlot& s = S(r);
        auto it = grid_.find(std::make_tuple(r.block, s.wall, s.floor + df, s.column + dc));
        if (it == grid_.end()) return false;
        out = it->second;
        return true;
    }

    // ------------------------------------------------------------------ emission
    void Reset()
    {
        b_.xf = Xform{};
        b_.panel = nullptr;
        b_.facade = false;
        b_.flags = 0;
        b_.uvOrigin = {};
        b_.uOff = b_.vOff = 0;
        b_.maxCell = 0.75f;
    }
    void Mat(uint32_t m, float seed, uint32_t flags = 0)
    {
        b_.material = m;
        b_.seed = seed;
        b_.flags = flags;
        b_.panel = nullptr;
        b_.facade = false;
    }

    // Factory finishes on MAT_PAINTED_METAL (shader_shared.h FINISH_*): colour, roughness and wear go on the vertices
    // from v0 on. `rust` gives the exposure (0..1) at a world position.
    size_t V0() const { return b_.mesh().vertices.size(); }
    void Finish(size_t v0, float finish, float3 col, float rough, float rust = 0.0f, float age = 0.0f)
    {
        auto& vs = b_.mesh().vertices;
        for (size_t i = v0; i < vs.size(); ++i)
        {
            vs[i].flags |= VF_ALBEDO_OVERRIDE;
            vs[i].windowRect = {col.x, col.y, col.z, rough};
            vs[i].panelSize = {0.0f, finish};
            vs[i].panelPos = {rust, age};
        }
    }
    // Black PVC sheath; every facade cable is this one.
    void Sheath(size_t v0) { Finish(v0, FINISH_PLASTIC, {0.035f, 0.035f, 0.036f}, 0.55f); }

    // Parallelogram o, o+U, o+U+V, o+V facing n, subdivided into cells of at most maxCell.
    void Para(V3 o, V3 U, V3 V, V3 normalHint)
    {
        V3 n = Normalize(Cross(U, V));
        if (Dot(n, normalHint) < 0) n = -n;
        V3 T, B;
        FaceAxes(n, U, V, T, B);
        int nu = std::max(1, static_cast<int>(std::ceil(Length(U) / b_.maxCell)));
        int nv = std::max(1, static_cast<int>(std::ceil(Length(V) / b_.maxCell)));
        std::vector<uint32_t> id(static_cast<size_t>((nu + 1) * (nv + 1)));
        std::vector<V3> pos(id.size());
        for (int j = 0; j <= nv; ++j)
            for (int i = 0; i <= nu; ++i)
            {
                V3 p = o + U * (static_cast<float>(i) / static_cast<float>(nu)) + V * (static_cast<float>(j) / static_cast<float>(nv));
                size_t k = static_cast<size_t>(j * (nu + 1) + i);
                pos[k] = p;
                id[k] = b_.Emit(p, n, T, B);
            }
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i)
            {
                size_t a = static_cast<size_t>(j * (nu + 1) + i), bb = a + 1, c = a + static_cast<size_t>(nu) + 2, d = a + static_cast<size_t>(nu) + 1;
                b_.Tri(id[a], id[bb], id[c], pos[a], pos[bb], pos[c], n);
                b_.Tri(id[a], id[c], id[d], pos[a], pos[c], pos[d], n);
            }
    }
    // Tangent frame for a face: vertical faces T = right as seen from outside, B = up (AxesFor convention).
    static void FaceAxes(V3 n, V3 U, V3 V, V3& T, V3& B)
    {
        if (std::fabs(n.y) < 0.7f)
        {
            T = Cross(kUp, -n);
            if (Length(T) < 1e-4f) T = Normalize(U);
            T = Normalize(T);
            B = Normalize(Cross(-n, T)); // = up-ish
            if (B.y < 0) B = -B;
        }
        else
        {
            T = Normalize(U);
            B = Normalize(V - T * Dot(V, T));
        }
    }
    // Oriented box: centre, unit axes, half extents; skip bits 1<<(axis*2 + (positive ? 1 : 0)).
    void OBox(V3 c, V3 ax, V3 ay, V3 az, V3 h, uint32_t skip = 0)
    {
        V3 axes[3] = {ax, ay, az};
        float hh[3] = {h.x, h.y, h.z};
        for (int i = 0; i < 3; ++i)
            for (int sg = -1; sg <= 1; sg += 2)
            {
                if (skip & (1u << (i * 2 + (sg > 0 ? 1 : 0)))) continue;
                V3 n = axes[i] * static_cast<float>(sg);
                V3 a1 = axes[(i + 1) % 3] * hh[(i + 1) % 3], a2 = axes[(i + 2) % 3] * hh[(i + 2) % 3];
                V3 fc = c + n * hh[i];
                Para(fc - a1 - a2, a1 * 2.0f, a2 * 2.0f, n);
            }
    }
    // Box in slot coordinates: x, y in panel metres, d into the wall (d0 < d1). Skip bits as kSkip*.
    void CellBox(const FacadeSlot& s, float x0, float y0, float d0, float x1, float y1, float d1, uint32_t skip = 0)
    {
        if (x1 < x0) std::swap(x0, x1);
        if (y1 < y0) std::swap(y0, y1);
        if (d1 < d0) std::swap(d0, d1);
        V3 c = P(s, 0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (d0 + d1));
        // axis z = outward normal: bit 4 = face toward the wall, bit 5 = outward face.
        OBox(c, s.right, kUp, s.normal, {0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (d1 - d0)}, skip);
    }
    // A flat pane in slot coordinates at depth d, facing out.
    void CellPane(const FacadeSlot& s, float x0, float y0, float x1, float y1, float d)
    {
        if (x1 - x0 < 1e-3f || y1 - y0 < 1e-3f) return;
        Para(P(s, x0, y0, d), s.right * (x1 - x0), kUp * (y1 - y0), s.normal);
    }
    void Tube(const std::vector<V3>& pts, float r, int sides, bool caps = false)
    {
        std::vector<float> rs(pts.size(), r);
        b_.Tube(pts, rs, sides, caps, caps);
    }
    void Rod(V3 a, V3 b, float r, int sides, bool caps = true)
    {
        float mc = b_.maxCell;
        b_.maxCell = 2.0f;
        b_.Pole(a, b, r, r, sides, caps, caps);
        b_.maxCell = mc;
    }
    // Sagging cable a -> b: parabolic sag (m) at mid, `n` segments, optional sideways bow.
    static std::vector<V3> Sag(V3 a, V3 b, float sag, int n, V3 bow = {})
    {
        std::vector<V3> pts;
        for (int i = 0; i <= n; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(n);
            float k = 4.0f * t * (1.0f - t);
            pts.push_back(Lerp(a, b, t) - kUp * (sag * k) + bow * k);
        }
        return pts;
    }
    static void Append(std::vector<V3>& a, const std::vector<V3>& b)
    {
        for (size_t i = 0; i < b.size(); ++i)
            if (!(i == 0 && !a.empty() && Length(a.back() - b[0]) < 1e-4f)) a.push_back(b[i]);
    }
    PanelMap SlotPanel(const FacadeSlot& s, float wx0, float wy0, float wx1, float wy1) const
    {
        PanelMap pm;
        pm.origin = s.panelOrigin;
        pm.right = s.right;
        pm.up = kUp;
        pm.normal = s.normal;
        pm.w = s.panelW;
        pm.h = s.panelH;
        pm.wx0 = wx0;
        pm.wy0 = wy0;
        pm.wx1 = wx1;
        pm.wy1 = wy1;
        return pm;
    }

    // ------------------------------------------------------------------ 1. glazed-in loggias
    // Glass behind a frame grid: nS sashes between x0..x1 at plane d, optional transom row, lower row
    // optionally solid (plywood or corrugated plastic).
    void GlazeLoggias()
    {
        for (SlotRef r : loggias_)
        {
            const FacadeSlot& s = S(r);
            if (s.glazed || H(r, 1) >= glazeChance_) continue;
            float style = H(r, 2);
            bool bump = style < 0.3f && s.floor > 0;
            Glaze(r, bump, style);
            UseOf(r) |= U_GLAZED | U_INSIDE | (bump ? U_FRONT | U_PARAPET : 0u);
            ++st_.glazed;
            if (bump) ++st_.bumpOut;
        }
        // Residents clad the parapet front of enclosed loggias with profiled sheet or painted boards.
        for (SlotRef r : loggias_)
        {
            if (Free(r, U_GLAZED) || !Free(r, U_PARAPET | U_FRONT) || H(r, 3) > 0.45f) continue;
            Cladding(r);
            UseOf(r) |= U_PARAPET;
            ++st_.cladding;
        }
    }

    void Glaze(SlotRef r, bool bump, float style)
    {
        const FacadeSlot& s = S(r);
        Rng rr(HashU(seed_, 11, Key(r)));
        // Frame family: white PVC, brown-painted wood with a plywood pane, or aluminium (rust-metal) sliders.
        int fam = style < 0.45f ? 0 : (style < 0.75f ? 1 : 2);
        if (bump) fam = rr.Chance(0.6f) ? 0 : 2;
        uint32_t frameMat = fam == 2 ? MAT_RUST_METAL : MAT_FRAME;
        float frameSeed = fam == 0 ? FrameSeed(rr, kWhite) : (fam == 1 ? FrameSeed(rr, rr.Chance(0.7f) ? kBrown : kBareWood) : rr.Uniform());
        const float t = fam == 0 ? 0.07f : (fam == 1 ? 0.055f : 0.04f); // frame member width
        const float depth = fam == 0 ? 0.07f : 0.05f;
        const float x0 = s.x0, x1 = s.x1;
        float yb = s.parapetY + kGap;               // sits on the parapet top
        float yt = s.y1 - 0.004f;                    // under the slab soffit
        float dF = bump ? -0.30f : 0.02f + rr.Range(0.0f, 0.03f); // front of the frame
        if (bump) yt = s.y1 + 0.02f;                // pushed-out frames reach a little higher, under a visor
        float xa = x0 + 0.004f, xb = x1 - 0.004f;
        if (bump) { xa = x0 - 0.06f; xb = x1 + 0.06f; }
        // Frame grid.
        int nS = 2 + static_cast<int>(rr.Uniform() * 3.0f); // 2..4 sashes
        bool transom = rr.Chance(0.55f);
        float ty = yt - rr.Range(0.32f, 0.55f);
        bool lowerSolid = fam == 1 ? rr.Chance(0.6f) : rr.Chance(0.15f);
        float ly = yb + rr.Range(0.35f, 0.6f); // top of a solid lower band (when lowerSolid)
        Mat(frameMat, frameSeed, VF_LOGGIA);
        CellBox(s, xa, yb, dF, xb, yb + t, dF + depth);       // bottom rail
        CellBox(s, xa, yt - t, dF, xb, yt, dF + depth);       // head
        float span = (xb - xa) / static_cast<float>(nS);
        for (int k = 0; k <= nS; ++k)
        {
            float u = Clamp(xa + span * static_cast<float>(k) - 0.5f * t, xa, xb - t);
            CellBox(s, u, yb + t, dF - 0.003f, u + t, yt - t, dF + depth);
        }
        if (transom) CellBox(s, xa + t, ty, dF, xb - t, ty + t * 0.8f, dF + depth);
        if (lowerSolid) CellBox(s, xa + t, ly, dF, xb - t, ly + t * 0.8f, dF + depth);
        // Panes.
        PanelMap pm = SlotPanel(s, x0, s.parapetY, x1, s.y1);
        float gd = dF + depth * 0.5f;
        uint32_t gflags = VF_LOGGIA | VF_NO_SNOW | VF_GLASS_ENCLOSURE |
                          ((s.curtain || rr.Chance(0.35f)) ? VF_CURTAIN : 0u);
        for (int k = 0; k < nS; ++k)
        {
            float a = xa + span * static_cast<float>(k) + 0.5f * t, c = xa + span * static_cast<float>(k + 1) - 0.5f * t;
            if (k == 0) a = xa + t;
            if (k == nS - 1) c = xb - t;
            float lo = yb + t, hi = yt - t;
            if (lowerSolid)
            {
                // Plywood (bare grey wood) or a sheet of corrugated plastic over the lower band.
                bool corr = rr.Chance(0.5f);
                Mat(MAT_FRAME, corr ? FrameSeed(rr, kWhite) : FrameSeed(rr, kBareWood), VF_LOGGIA);
                if (corr)
                    Corrugated(s, a, lo, c, ly, gd - 0.006f, 0.012f, false);
                else
                    CellPane(s, a, lo, c, ly, gd);
                lo = ly + t * 0.8f;
            }
            float mid = transom ? ty : hi;
            bool ply = rr.Chance(fam == 1 ? 0.12f : 0.03f);
            Mat(ply ? MAT_PLYWOOD : MAT_GLASS, ply ? FrameSeed(rr, kBareWood) : s.flatSeed, ply ? VF_LOGGIA : gflags);
            if (!ply) b_.panel = &pm;
            CellPane(s, a, lo, c, mid, gd);
            b_.panel = nullptr;
            if (transom)
            {
                Mat(MAT_GLASS, s.flatSeed, gflags);
                b_.panel = &pm;
                CellPane(s, a, ty + t * 0.8f, c, hi, gd);
                b_.panel = nullptr;
            }
        }
        if (!bump) return;
        // Pushed-out glazing: side returns back to the facade, a sill board over the parapet, a visor.
        const float back = -kGap, front = dF + depth;
        const float paneBack = back - t;
        const float width = paneBack - front, height = yt - yb - 2.0f * t;
        Mat(frameMat, frameSeed, VF_LOGGIA);
        for (int side = 0; side < 2; ++side)
        {
            float u = side == 0 ? xa : xb - t;
            if (width <= 0.05f || height <= 0.05f)
            {
                CellBox(s, u, yb, front, u + t, yt, back, kSkipBack);
                continue;
            }
            CellBox(s, u, yb, front, u + t, yb + t, back);
            CellBox(s, u, yt - t, front, u + t, yt, back);
            CellBox(s, u, yb + t, paneBack, u + t, yt - t, back);
            // The side pane uses the same horizontal axis for its panel coordinates and interior ray.
            const V3 n = side == 0 ? -s.right : s.right;
            const V3 right = Normalize(Cross(kUp, -n));
            const V3 paneSpan = -s.normal * width;
            const V3 o = P(s, u + 0.5f * t, yb + t, front);
            const V3 bottomLeft = Dot(right, paneSpan) > 0 ? o : o + paneSpan;
            PanelMap sidePanel{bottomLeft, right, kUp, n, width, height, 0.0f, 0.0f, width, height};
            Mat(MAT_GLASS, s.flatSeed, gflags);
            b_.panel = &sidePanel;
            Para(o, paneSpan, kUp * height, n);
            Mat(frameMat, frameSeed, VF_LOGGIA);
        }
        // Sill board from the frame back over the parapet top (raised kGap above it).
        Mat(MAT_RUST_METAL, rr.Uniform(), VF_LOGGIA);
        CellBox(s, xa, yb - 0.025f, dF - 0.04f, xb, yb, s.parapetT + 0.03f);
        // Visor: sloped sheet from the facade above the opening out over the frame.
        V3 a = P(s, xa - 0.04f, yt + 0.22f, -kGap), bq = P(s, xb + 0.04f, yt + 0.22f, -kGap);
        V3 c = P(s, xb + 0.04f, yt + 0.01f, dF - 0.06f), d = P(s, xa - 0.04f, yt + 0.01f, dF - 0.06f);
        V3 up = Normalize(Cross(bq - a, d - a));
        if (up.y < 0) up = -up;
        Mat(MAT_RUST_METAL, rr.Uniform(), 0);
        Para(a, bq - a, d - a, up);
        Para(a - kUp * 0.004f, bq - a, d - a, -up);
        // Visor front lip and its little side cheeks.
        Para(d - kUp * 0.004f, c - d, kUp * 0.004f, Normalize(c - d) * 0.0f + Normalize(Cross(c - d, kUp)) * (Dot(Cross(c - d, kUp), s.normal) > 0 ? 1.0f : -1.0f));
    }

    // Corrugated sheet between x0..x1, y0..y1 at depth d (ribs vertical, amplitude amp toward the outside).
    void Corrugated(const FacadeSlot& s, float x0, float y0, float x1, float y1, float d, float amp, bool facadeSide)
    {
        (void)facadeSide;
        const float pitch = 0.076f;
        int n = std::max(2, static_cast<int>((x1 - x0) / (pitch * 0.5f)));
        float step = (x1 - x0) / static_cast<float>(n);
        for (int i = 0; i < n; ++i)
        {
            float xa = x0 + step * static_cast<float>(i), xb = xa + step;
            float da = d - ((i % 2) == 0 ? 0.0f : amp), db = d - ((i % 2) == 0 ? amp : 0.0f);
            V3 a = P(s, xa, y0, da), bq = P(s, xb, y0, db);
            V3 e = bq - a;
            V3 n2 = Normalize(Cross(e, kUp));
            if (Dot(n2, s.normal) < 0) n2 = -n2;
            Para(a, e, kUp * (y1 - y0), n2);
        }
    }

    void Cladding(SlotRef r)
    {
        const FacadeSlot& s = S(r);
        Rng rr(HashU(seed_, 12, Key(r)));
        float x0 = s.x0 - 0.1f, x1 = s.x1 + 0.1f, top = s.parapetY + 0.03f, bot = 0.03f;
        if (rr.Chance(0.6f))
        {
            Mat(MAT_RUST_METAL, rr.Uniform(), 0); // profiled steel sheet
            Corrugated(s, x0, bot, x1, top, -0.016f, 0.018f, true);
        }
        else
        {
            Mat(MAT_FRAME, FrameSeed(rr, rr.Chance(0.5f) ? kBrown : kWhite), 0); // painted boards / siding
            int nb = 5 + static_cast<int>(rr.Uniform() * 3.0f);
            float h = (top - bot) / static_cast<float>(nb);
            for (int k = 0; k < nb; ++k)
                CellBox(s, x0, bot + h * static_cast<float>(k), -0.016f - 0.008f * static_cast<float>(k % 2), x1,
                        bot + h * static_cast<float>(k + 1) - 0.004f, -kGap, kSkipBack);
        }
        // Cap flashing over the top edge.
        Mat(MAT_RUST_METAL, rr.Uniform(), 0);
        CellBox(s, x0 - 0.01f, top, -0.045f, x1 + 0.01f, top + 0.012f, 0.0f, 0);
    }

    // ------------------------------------------------------------------ 3a. satellite dishes
    void Dishes()
    {
        std::vector<SlotRef> cands;
        for (SlotRef r : windows_)
            if (S(r).floor > 0 && Dot(Normalize(V3{S(r).normal.x, 0, S(r).normal.z}), Normalize(V3{aim_.x, 0, aim_.z})) > 0.3f)
                cands.push_back(r);
        for (SlotRef r : loggias_)
            if (S(r).floor > 0 && Dot(Normalize(V3{S(r).normal.x, 0, S(r).normal.z}), Normalize(V3{aim_.x, 0, aim_.z})) > 0.3f)
                cands.push_back(r);
        int placed = 0;
        for (SlotRef r : Ranked(cands, 20))
        {
            if (placed >= dishes_) break;
            const FacadeSlot& s = S(r);
            bool right = H(r, 21) < 0.5f;
            if (s.kind == FacadeSlot::kWindow)
            {
                uint32_t m = right ? U_STRIP_R : U_STRIP_L;
                if (!Free(r, m)) continue;
                // Keep neighbours apart: no dish in the column next door on the same floor.
                SlotRef nb;
                if (Neighbour(r, right ? 1 : -1, 0, nb) && !Free(nb, right ? U_STRIP_L : U_STRIP_R)) continue;
                float x = right ? s.x1 + 0.375f : s.x0 - 0.375f;
                float y = s.y0 + 0.75f + H(r, 22) * 0.5f;
                Dish(s, x, y, 0.0f, r, true);
                UseOf(r) |= m;
            }
            else
            {
                if (!Free(r, U_PARAPET | U_FRONT)) continue;
                float x = right ? s.x1 - 0.45f : s.x0 + 0.45f;
                Dish(s, x, s.parapetY - 0.35f, 0.0f, r, false);
                UseOf(r) |= U_PARAPET;
            }
            ++placed;
        }
        st_.dishes = placed;
    }

    // Wall bracket at panel point (x, y) on the facade plane; offset dish facing aim_.
    void Dish(const FacadeSlot& s, float x, float y, float d, SlotRef r, bool window)
    {
        Rng rr(HashU(seed_, 21, Key(r)));
        const V3 N = s.normal;
        // Dish face: the aim tilted 22 degrees toward the horizon (offset dish).
        V3 aimH = Normalize(V3{aim_.x, 0, aim_.z});
        V3 F = Normalize(Lerp(aim_, aimH, 0.45f));
        const float rx = rr.Range(0.28f, 0.31f), ry = rx * 0.92f, dep = 0.055f;
        V3 X = Normalize(Cross(kUp, F)), Y = Normalize(Cross(F, X));
        V3 wall = P(s, x, y, d - kGap);
        V3 M = wall + N * 0.36f + kUp * 0.18f;    // mast clamp
        V3 C = M + F * 0.09f;                     // dish centre (rim plane)
        // Bracket: wall plate, horizontal arm, strut, short vertical mast.
        float ps = rr.Uniform();
        Mat(MAT_RUST_METAL, ps, 0);
        CellBox(s, x - 0.06f, y - 0.16f, d - kGap - 0.01f, x + 0.06f, y + 0.06f, d - kGap, kSkipBack);
        V3 armEnd = M - kUp * 0.18f;
        Rod(wall + N * 0.01f, armEnd, 0.016f, 6);
        Rod(P(s, x, y - 0.14f, d - kGap - 0.01f), Lerp(wall, armEnd, 0.6f), 0.01f, 5);
        Rod(armEnd - kUp * 0.04f, M + kUp * 0.08f, 0.019f, 8);
        Rod(M, C - F * dep * 0.2f, 0.02f, 6, true);
        // Dish shell (two-sided, 4 mm thick, rim band).
        // Polyester powder coat on phosphated or galvanised steel, light grey RAL 7035 or anthracite RAL 7016 (makers'
        // sheets, shading.md), a few years dusty. It rusts from the rim, where the pressing was cut, most at the bottom.
        const bool light = rr.Chance(0.8f);
        const float3 coat = light ? float3{0.54f, 0.565f, 0.545f} : float3{0.050f, 0.056f, 0.062f};
        const float dishAge = rr.Range(0.2f, 1.0f);
        Mat(MAT_PAINTED_METAL, rr.Uniform(), 0);
        const size_t vShell = V0();
        const int rings = 5, segs = 40;   // 40: the rim's facets stay under 1 mm
        auto at = [&](float a, float bb) { return C + X * (rx * a) + Y * (ry * bb) + F * (dep * (a * a + bb * bb)); };
        auto nrm = [&](float a, float bb) {
            V3 da = X * rx + F * (2.0f * dep * a), db = Y * ry + F * (2.0f * dep * bb);
            V3 n = Normalize(Cross(da, db));
            return Dot(n, F) > 0 ? n : -n;
        };
        for (int side = 0; side < 2; ++side)
        {
            float sg = side == 0 ? 1.0f : -1.0f;
            V3 off = side == 0 ? V3{} : -F * 0.004f;
            std::vector<uint32_t> id;
            std::vector<V3> pos;
            uint32_t ci = b_.Emit(at(0, 0) + off, F * sg, X, Y);
            V3 cp = at(0, 0) + off;
            for (int i = 1; i <= rings; ++i)
                for (int k = 0; k < segs; ++k)
                {
                    float rad = static_cast<float>(i) / static_cast<float>(rings);
                    float ang = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(segs);
                    float a = rad * std::cos(ang), bb = rad * std::sin(ang);
                    V3 p = at(a, bb) + off;
                    V3 n = nrm(a, bb) * sg;
                    V3 tangent = Normalize(X * rx + F * (2.0f * dep * a));
                    V3 bitangent = Cross(n, tangent);
                    if (Dot(bitangent, Y) < 0) bitangent = -bitangent;
                    pos.push_back(p);
                    id.push_back(b_.Emit(p, n, tangent, bitangent));
                }
            auto I = [&](int i, int k) { return static_cast<size_t>((i - 1) * segs + ((k % segs) + segs) % segs); };
            for (int k = 0; k < segs; ++k)
            {
                size_t p0 = I(1, k), p1 = I(1, k + 1);
                b_.Tri(ci, id[p0], id[p1], cp, pos[p0], pos[p1], F * sg);
                for (int i = 1; i < rings; ++i)
                {
                    size_t a0 = I(i, k), a1 = I(i, k + 1), c0 = I(i + 1, k), c1 = I(i + 1, k + 1);
                    V3 hn = F * sg;
                    b_.Tri(id[a0], id[c0], id[c1], pos[a0], pos[c0], pos[c1], hn);
                    b_.Tri(id[a0], id[c1], id[a1], pos[a0], pos[c1], pos[a1], hn);
                }
            }
        }
        // Rim band.
        for (int k = 0; k < segs; ++k)
        {
            float a0 = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(segs), a1 = 2.0f * kPi * static_cast<float>(k + 1) / static_cast<float>(segs);
            V3 p0 = at(std::cos(a0), std::sin(a0)), p1 = at(std::cos(a1), std::sin(a1));
            V3 out = Normalize(X * std::cos(0.5f * (a0 + a1)) + Y * std::sin(0.5f * (a0 + a1)));
            Para(p0 - F * 0.004f, p1 - p0, F * 0.004f, out);
        }
        Finish(vShell, FINISH_COATED_STEEL, coat, 0.45f, 0.0f, dishAge);
        for (size_t i = vShell; i < V0(); ++i)
        {
            Vertex& v = b_.mesh().vertices[i];
            const V3 rel = V3{v.pos.x, v.pos.y, v.pos.z} - C;
            const float a = Dot(rel, X) / rx, bb = Dot(rel, Y) / ry, rad = std::sqrt(a * a + bb * bb);
            const float edge = Clamp((rad - 0.8f) / 0.2f, 0.0f, 1.0f), bolt = Clamp(1.0f - rad / 0.2f, 0.0f, 1.0f);
            v.panelPos.x = std::max(edge * (0.40f - 0.35f * bb), 0.35f * bolt);
        }
        // Feed arm from the lower rim to the LNB, LNB pointing back at the dish.
        Mat(MAT_RUST_METAL, ps, 0);
        V3 a0 = at(0, -0.96f) - F * 0.01f;
        V3 lnb = C + F * 0.42f - Y * 0.06f;
        Rod(a0, lnb - Normalize(lnb - a0) * 0.05f, 0.011f, 5);
        V3 la = Normalize(C - lnb), lx = Normalize(Cross(kUp, la)), ly = Cross(la, lx);
        Mat(MAT_PAINTED_METAL, rr.Uniform(), 0);
        const size_t vLnb = V0();
        OBox(lnb, lx, ly, la, {0.028f, 0.028f, 0.065f});
        Finish(vLnb, FINISH_PLASTIC, {0.52f, 0.52f, 0.49f}, 0.5f);
        // Coax: down the arm, along the bracket, then a slack loop into the window (or over the parapet).
        Mat(MAT_PAINTED_METAL, 0.05f, VF_NO_SNOW);
        std::vector<V3> cab;
        V3 armOff = -Y * 0.016f;
        cab.push_back(lnb - la * 0.06f + armOff);
        cab.push_back(a0 + armOff);
        cab.push_back(armEnd - kUp * 0.03f + N * 0.02f);
        V3 q;
        std::vector<V3> tail;
        if (window)
        {
            bool rightOfWin = x > s.x1;
            float ex = rightOfWin ? s.x1 + 0.03f : s.x0 - 0.03f;
            q = P(s, ex, s.y1 - 0.12f, -0.018f);
            tail.push_back(q);
            tail.push_back(P(s, rightOfWin ? s.x1 - 0.03f : s.x0 + 0.03f, s.y1 - 0.12f, 0.06f));
        }
        else
        {
            q = P(s, x, s.parapetY + 0.03f, -0.02f);
            tail.push_back(q);
            tail.push_back(P(s, x, s.parapetY + 0.03f, s.parapetT + 0.05f));
            tail.push_back(P(s, x, s.parapetY - 0.4f, s.parapetT + 0.05f));
        }
        Append(cab, Sag(cab.back(), q, rr.Range(0.06f, 0.2f), 8));
        Append(cab, tail);
        const size_t vCab = V0();
        Tube(cab, 0.0035f, 4);
        Sheath(vCab);
        ++st_.cables;
    }

    // ------------------------------------------------------------------ 3b. roof TV antennas and feeds
    bool RoofFree(const BlockInfo& bl, V3 mn, V3 mx) const
    {
        if (mn.x < -bl.length * 0.5f + 0.45f || mx.x > bl.length * 0.5f - 0.45f || mn.z < 0.45f || mx.z > bl.depth - 0.45f) return false;
        for (const LocalBox& bx : bl.solids)
            if (mn.x < bx.mx.x && mx.x > bx.mn.x && mn.z < bx.mx.z && mx.z > bx.mn.z && bx.mx.y > bl.roofY - bl.xf.t.y - 0.5f) return false;
        return true;
    }
    bool SegmentFree(const BlockInfo& bl, V3 a, V3 bq) const
    {
        for (int i = 0; i <= 40; ++i)
        {
            V3 p = Lerp(a, bq, static_cast<float>(i) / 40.0f);
            for (const LocalBox& bx : bl.solids)
                if (p.x > bx.mn.x - 0.1f && p.x < bx.mx.x + 0.1f && p.z > bx.mn.z - 0.1f && p.z < bx.mx.z + 0.1f && bx.mx.y > bl.roofY - bl.xf.t.y + 0.05f)
                    return false;
        }
        return true;
    }

    void AntennasAndFeeds()
    {
        // Feeds: a coax down the facade from a roof mast to a top-floor window, clipped every ~1.3 m.
        int feeds = std::min(2, antennas_);
        int made = 0, feedMade = 0;
        std::vector<SlotRef> tops;
        for (SlotRef r : windows_)
        {
            const FacadeSlot& s = S(r);
            if (s.floor >= Blk(r).floors - 3 && s.floor < Blk(r).floors) tops.push_back(r);
        }
        for (SlotRef r : Ranked(tops, 30))
        {
            if (feedMade >= feeds) break;
            const BlockInfo& bl = Blk(r);
            const FacadeSlot& s = S(r);
            // The strip right of this window must be free on every floor above.
            bool ok = true;
            for (int f = s.floor; f < bl.floors && ok; ++f)
            {
                SlotRef o;
                if (!Neighbour(r, 0, f - s.floor, o) || !Free(o, U_STRIP_R)) ok = false;
            }
            if (!ok) continue;
            float cx = s.x1 + 0.3f;
            V3 top = P(s, cx, 0, 0);
            V3 lt = bl.xf.InvPoint(top); // block-local
            V3 inward = bl.xf.InvDir(-s.normal);
            Rng rr(HashU(seed_, 31, Key(r)));
            bool placed = false;
            for (int attempt = 0; attempt < 30 && !placed; ++attempt)
            {
                V3 base{lt.x + rr.Range(-2.0f, 2.0f), 0, 0};
                float dist = rr.Range(2.5f, 5.0f);
                base.z = lt.z + inward.z * dist;
                base.x += inward.x * dist;
                float reach = 1.1f;
                if (!RoofFree(bl, base - V3{reach, 0, reach}, base + V3{reach, 0, reach})) continue;
                V3 edge = {lt.x + inward.x * 0.25f, 0, lt.z + inward.z * 0.25f};
                if (!SegmentFree(bl, base, edge)) continue;
                V3 mastFoot = Antenna(bl, base, rr);
                // Cable: along the roof to the parapet, up its inner face, over the cap, down the facade.
                float ry = bl.roofY - bl.xf.t.y; // local roof height
                float cap = bl.parapetTopY - bl.xf.t.y + 0.035f;
                std::vector<V3> loc;
                loc.push_back(mastFoot + V3{0, 0.25f, 0});
                loc.push_back(mastFoot + V3{0.03f, 0.012f, 0.03f});
                V3 e0 = edge + inward * 0.012f;
                Append(loc, Sag(V3{loc.back().x, ry + 0.012f, loc.back().z}, V3{e0.x, ry + 0.012f, e0.z}, 0.0f, 6));
                loc.push_back(V3{e0.x, cap - 0.06f, e0.z});
                loc.push_back(V3{lt.x + inward.x * 0.2f, cap + 0.012f, lt.z + inward.z * 0.2f});
                loc.push_back(V3{lt.x - inward.x * 0.065f, cap + 0.005f, lt.z - inward.z * 0.065f});
                std::vector<V3> cab;
                for (V3 p : loc) cab.push_back(bl.xf.Point(p));
                // Down the facade (world) on the strip, bowing out between clips.
                float yTop = bl.parapetTopY - s.panelOrigin.y - 0.02f;
                float yEnd = s.y1 + 0.12f;
                int clips = std::max(2, static_cast<int>((yTop - yEnd) / 1.3f));
                cab.push_back(P(s, cx, yTop - 0.06f, -0.068f));
                for (int k = 1; k <= clips; ++k)
                {
                    float ya = yTop - 0.06f - (yTop - 0.06f - yEnd) * static_cast<float>(k - 1) / static_cast<float>(clips);
                    float yb = yTop - 0.06f - (yTop - 0.06f - yEnd) * static_cast<float>(k) / static_cast<float>(clips);
                    V3 a = P(s, cx, ya, k == 1 ? -0.068f : -0.02f), bq = P(s, cx, yb, -0.02f);
                    Append(cab, Sag(a, bq, 0.0f, 3, -s.normal * -0.025f + s.right * rr.Range(-0.03f, 0.03f)));
                }
                // Into the window head.
                Append(cab, Sag(cab.back(), P(s, s.x1 + 0.03f, s.y1 - 0.06f, -0.018f), 0.05f, 4));
                cab.push_back(P(s, s.x1 - 0.03f, s.y1 - 0.06f, 0.06f));
                Mat(MAT_PAINTED_METAL, 0.03f, VF_NO_SNOW);
                const size_t vCab = V0();
                Tube(cab, 0.004f, 4);
                Sheath(vCab);
                // Plastic clips.
                Mat(MAT_PAINTED_METAL, rr.Uniform(), 0);
                const size_t vClips = V0();
                for (int k = 1; k < clips; ++k)
                {
                    float yb = yTop - 0.06f - (yTop - 0.06f - yEnd) * static_cast<float>(k) / static_cast<float>(clips);
                    CellBox(s, cx - 0.012f, yb - 0.012f, -0.028f, cx + 0.012f, yb + 0.012f, -kGap, kSkipBack);
                }
                Finish(vClips, FINISH_PLASTIC, {0.50f, 0.49f, 0.45f}, 0.5f);
                for (int f = s.floor; f < bl.floors; ++f)
                {
                    SlotRef o;
                    if (Neighbour(r, 0, f - s.floor, o)) UseOf(o) |= U_STRIP_R;
                }
                placed = true;
                ++made;
                ++feedMade;
                ++st_.cables;
            }
        }
        // Free-standing masts elsewhere on the roofs.
        Rng rr(HashU(seed_, 32));
        for (int attempt = 0; attempt < 400 && made < antennas_; ++attempt)
        {
            const BlockInfo& bl = (*blocks_)[static_cast<size_t>(rr.IRange(0, static_cast<int>(blocks_->size()) - 1))];
            V3 base{rr.Range(-bl.length * 0.5f + 1.5f, bl.length * 0.5f - 1.5f), 0, rr.Range(1.5f, bl.depth - 1.5f)};
            if (!RoofFree(bl, base - V3{1.1f, 0, 1.1f}, base + V3{1.1f, 0, 1.1f})) continue;
            Antenna(bl, base, rr);
            ++made;
        }
        st_.antennas = made;
    }

    // Yagi TV antenna on a guyed mast. `base` is block-local (y ignored). Returns the local mast foot.
    V3 Antenna(const BlockInfo& bl, V3 base, Rng& rr)
    {
        const Xform& xf = bl.xf;
        float ry = bl.roofY - xf.t.y;
        float h = rr.Range(2.2f, 3.6f);
        V3 foot{base.x, ry, base.z};
        V3 top = foot + V3{rr.Range(-0.12f, 0.12f), h, rr.Range(-0.12f, 0.12f)};
        // Footing: a concrete block.
        Mat(MAT_CONCRETE, rr.Uniform(), 0);
        V3 wf = xf.Point(foot);
        OBox(wf + kUp * 0.09f, Normalize(xf.Dir({1, 0, 0})), kUp, Normalize(xf.Dir({0, 0, 1})), {0.2f, 0.09f, 0.2f}, kSkipBottom);
        Mat(MAT_RUST_METAL, rr.Uniform(), VF_NO_SNOW);
        V3 wt = xf.Point(top);
        Rod(wf + kUp * 0.18f, wt, 0.022f, 6);
        // Three guy wires to the roof.
        float a0 = rr.Range(0.0f, 2.0f * kPi);
        for (int k = 0; k < 3; ++k)
        {
            float a = a0 + 2.0f * kPi * static_cast<float>(k) / 3.0f;
            V3 g = foot + V3{std::cos(a) * 1.0f, 0.02f, std::sin(a) * 1.0f};
            V3 gw = xf.Point(g);
            Rod(Lerp(wf, wt, 0.7f), gw, 0.0025f, 3, false);
            OBox(gw + kUp * 0.01f, Normalize(xf.Dir({1, 0, 0})), kUp, Normalize(xf.Dir({0, 0, 1})), {0.03f, 0.01f, 0.03f}, kSkipBottom);
        }
        // Boom with dipole and directors, pointing at the distant broadcast tower; often sagging.
        float yaw = rr.Range(0.0f, 2.0f * kPi);
        V3 dir = Normalize(V3{std::cos(yaw), -rr.Range(0.0f, 0.12f), std::sin(yaw)});
        V3 bc = wt - kUp * 0.08f;
        float boom = rr.Range(0.8f, 1.1f);
        V3 b0 = bc - dir * (boom * 0.35f), b1 = bc + dir * (boom * 0.65f);
        V3 wb0 = b0, wb1 = b1; // already world (wt is world)
        Rod(wb0, wb1, 0.012f, 5);
        V3 side = Normalize(Cross(kUp, dir));
        int el = rr.IRange(5, 8);
        for (int k = 0; k < el; ++k)
        {
            float t = static_cast<float>(k) / static_cast<float>(el - 1);
            V3 c = Lerp(wb0, wb1, t);
            float half = (k == 0 ? 0.3f : (k == 1 ? 0.25f : 0.22f - 0.05f * t)) * rr.Range(0.9f, 1.05f);
            V3 droop = -kUp * rr.Range(0.0f, 0.04f);
            Rod(c - side * half + droop, c + side * half + droop * 0.3f, 0.0045f, 3);
        }
        ++st_.antennas;
        --st_.antennas; // counted by the caller
        return foot;
    }

    // ------------------------------------------------------------------ 3c. AC units
    void AcUnits()
    {
        std::vector<SlotRef> cands;
        for (SlotRef r : windows_)
            if (S(r).floor > 0 && !S(r).hero) cands.push_back(r);
        for (SlotRef r : loggias_)
            if (S(r).floor > 0 && !Free(r, U_GLAZED)) cands.push_back(r);
        int placed = 0;
        for (SlotRef r : Ranked(cands, 40))
        {
            if (placed >= acUnits_) break;
            const FacadeSlot& s = S(r);
            if (s.kind == FacadeSlot::kWindow)
            {
                if (!Free(r, U_BELOW)) continue;
                AcUnit(s, 0.5f * (s.x0 + s.x1) + (H(r, 41) - 0.5f) * 0.4f, 0.18f, 0.0f, r);
                UseOf(r) |= U_BELOW;
            }
            else
            {
                if (!Free(r, U_FRONT)) continue;
                bool clad = !Free(r, U_PARAPET);
                if (clad && H(r, 42) < 0.5f) continue;
                AcUnit(s, 0.5f * (s.x0 + s.x1) + (H(r, 41) - 0.5f) * 0.9f, 0.3f, clad ? -0.04f : 0.0f, r);
                UseOf(r) |= U_PARAPET;
            }
            ++placed;
        }
        st_.ac = placed;
    }

    // Split AC outdoor unit, its bottom at panel height y, centred on x, on two wall brackets.
    void AcUnit(const FacadeSlot& s, float x, float y, float d, SlotRef r)
    {
        Rng rr(HashU(seed_, 41, Key(r)));
        const float w = rr.Range(0.70f, 0.82f), h = rr.Range(0.5f, 0.56f), dp = rr.Range(0.25f, 0.29f);
        const float back = d - 0.06f, front = back - dp;
        const float xa = x - 0.5f * w, xb = x + 0.5f * w;
        // Casing: ivory powder coat on galvanised sheet. The front is cut round the louvre and into columns under the
        // two service-panel screws, so a rust run starts at each screw and fades down real vertices.
        const float acAge = rr.Range(0.3f, 1.0f);
        const float3 ivory{0.60f, 0.585f, 0.52f};
        const float lx0 = xa + w * 0.76f, lx1 = xb - 0.03f, ly0 = y + 0.16f, ly1 = y + h - 0.06f;   // louvre opening
        Mat(MAT_PAINTED_METAL, rr.Uniform(), 0);
        const size_t vCase = V0();
        CellBox(s, xa, y, front, xb, y + h, back, kSkipFront);
        const float sy = y + 0.125f, runW = 0.012f;              // screw row; half width of a run
        const float sx[2] = {lx0 + 0.012f, lx1 - 0.012f};
        const float gx[9] = {xa, lx0 - 0.02f, sx[0] - runW, sx[0], sx[0] + runW, sx[1] - runW, sx[1], sx[1] + runW, xb};
        const float gy[6] = {y, y + 0.03f, sy, ly0, ly1, y + h};
        for (int j = 0; j < 5; ++j)
            for (int i = 0; i < 8; ++i)
            {
                if (j == 3 && i >= 2 && i <= 6) continue;   // the louvre opening
                CellPane(s, gx[i], gy[j], gx[i + 1], gy[j + 1], front);
            }
        Finish(vCase, FINISH_COATED_STEEL, ivory, 0.42f, 0.0f, acAge);
        {
            auto& vs = b_.mesh().vertices;
            const V3 o = P(s, 0.0f, 0.0f, 0.0f);
            for (size_t i = vCase; i < vs.size(); ++i)
            {
                const V3 rel = V3{vs[i].pos.x, vs[i].pos.y, vs[i].pos.z} - o;
                const float px = Dot(rel, s.right), py = rel.y;
                const bool run = std::min(std::abs(px - sx[0]), std::abs(px - sx[1])) < 0.002f && py < sy + 0.002f;
                const float drop = (sy - py) / (sy - y);          // 0 at the screw, 1 at the bottom seam
                vs[i].panelPos.x = run ? 0.95f - 0.45f * drop : (py < y + 0.002f ? 0.45f : 0.0f);
            }
        }
        // Louvre: a dark opening 20 mm deep behind pressed slats that shed rain outwards.
        Mat(MAT_PAINTED_METAL, rr.Uniform(), VF_NO_SNOW);
        {
            const float ox0 = gx[2], ox1 = gx[7], od = front + 0.02f;
            size_t v = V0();
            CellPane(s, ox0, ly0, ox1, ly1, od);
            Finish(v, FINISH_COATED_STEEL, {0.03f, 0.03f, 0.03f}, 0.8f);
            v = V0();
            const V3 in = -s.normal * 0.02f, U = s.right * (ox1 - ox0), V = kUp * (ly1 - ly0);
            Para(P(s, ox0, ly0, front), U, in, kUp);
            Para(P(s, ox0, ly1, front), U, in, -kUp);
            Para(P(s, ox0, ly0, front), V, in, s.right);
            Para(P(s, ox1, ly0, front), V, in, -s.right);
            const int slats = 9;
            const float pitch = (ly1 - ly0) / static_cast<float>(slats);
            const V3 fall = Normalize(s.normal * 0.6f - kUp);     // a slat's slope: out and down
            const V3 face = Normalize(Cross(s.right, fall));
            for (int k = 0; k < slats; ++k)
                OBox(P(s, 0.5f * (ox0 + ox1), ly0 + (static_cast<float>(k) + 0.5f) * pitch, front + 0.006f), s.right, fall, face,
                     {0.5f * (ox1 - ox0), 0.40f * pitch, 0.0008f});
            Finish(v, FINISH_COATED_STEEL, ivory, 0.42f, 0.0f, acAge);
            v = V0();
            for (float px : sx)
                Rod(P(s, px, sy, front), P(s, px, sy, front - 0.003f), 0.005f, 6);
            Finish(v, FINISH_COATED_STEEL, {0.30f, 0.29f, 0.27f}, 0.5f, 0.9f, 1.0f);
        }
        // Fan grille: a dark disc with a guard ring, on the left two thirds of the front.
        float fx = xa + w * 0.38f, fy = y + h * 0.5f, fr = h * 0.4f;
        Mat(MAT_PAINTED_METAL, rr.Uniform(), 0);
        const size_t vFan = V0();
        const int segs = 40;
        V3 c = P(s, fx, fy, front - 0.012f);
        uint32_t ci = b_.Emit(c, s.normal, s.right, kUp);
        std::vector<uint32_t> ids;
        std::vector<V3> ps;
        for (int k = 0; k < segs; ++k)
        {
            float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(segs);
            V3 p = P(s, fx + std::cos(a) * fr, fy + std::sin(a) * fr, front - 0.012f);
            ps.push_back(p);
            ids.push_back(b_.Emit(p, s.normal, s.right, kUp));
        }
        for (int k = 0; k < segs; ++k)
        {
            size_t k1 = static_cast<size_t>((k + 1) % segs);
            b_.Tri(ci, ids[static_cast<size_t>(k)], ids[k1], c, ps[static_cast<size_t>(k)], ps[k1], s.normal);
        }
        Finish(vFan, FINISH_COATED_STEEL, {0.035f, 0.035f, 0.036f}, 0.7f);
        // The pressed collar that joins the disc to the casing, and the wire guard: rings on spokes, coated like the casing.
        const size_t vGuard = V0();
        auto rimAt = [&](int k, float r, float dd) {
            const float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(segs);
            return P(s, fx + std::cos(a) * r, fy + std::sin(a) * r, dd);
        };
        for (int k = 0; k < segs; ++k)
        {
            const V3 r0 = rimAt(k, fr, front), r1 = rimAt(k + 1, fr, front);
            Para(r0, r1 - r0, s.normal * 0.012f, (r0 + r1) * 0.5f - P(s, fx, fy, front));
        }
        for (int q = 2; q <= 9; ++q)
        {
            std::vector<V3> ring;
            for (int k = 0; k <= segs; ++k) ring.push_back(rimAt(k, fr * static_cast<float>(q) / 9.0f, front - 0.020f));
            Tube(ring, 0.0022f, 3);
        }
        for (int k = 0; k < 4; ++k)   // spokes in front of the disc, under the rings they carry
        {
            float a = kPi * (static_cast<float>(k) + 0.5f) / 4.0f;
            V3 e = s.right * std::cos(a) + kUp * std::sin(a);
            Rod(c - e * fr + s.normal * 0.005f, c + e * fr + s.normal * 0.005f, 0.003f, 3);
        }
        Rod(P(s, fx, fy, front - 0.012f), P(s, fx, fy, front - 0.022f), fr * 0.2f, 20);   // the badge plate at the hub
        Finish(vGuard, FINISH_COATED_STEEL, ivory, 0.45f, 0.25f, acAge);
        // Brackets: L angles from the wall under the unit.
        Mat(MAT_RUST_METAL, rr.Uniform(), 0);
        for (int k = 0; k < 2; ++k)
        {
            float bx = k == 0 ? xa + 0.08f : xb - 0.12f;
            CellBox(s, bx, y - 0.035f, front - 0.03f, bx + 0.04f, y - 0.002f, d - kGap, kSkipBack);  // arm
            CellBox(s, bx, y - 0.4f, d - kGap - 0.035f, bx + 0.04f, y - 0.035f, d - kGap, kSkipBack); // upright
            Rod(P(s, bx + 0.02f, y - 0.36f, d - kGap - 0.02f), P(s, bx + 0.02f, y - 0.04f, front + 0.02f), 0.008f, 4);
        }
        // Refrigerant pipes (insulated) from the right end into the wall, and a drain hose.
        const float3 lagging = rr.Chance(0.5f) ? float3{0.50f, 0.49f, 0.45f} : float3{0.045f, 0.045f, 0.045f};  // vinyl tape or bare foam
        Mat(MAT_PAINTED_METAL, rr.Uniform(), VF_NO_SNOW);
        const size_t vPipe = V0();
        for (int k = 0; k < 2; ++k)
        {
            float py = y + 0.1f + 0.07f * static_cast<float>(k);
            float dd = back - 0.05f - 0.03f * static_cast<float>(k);
            std::vector<V3> pts{P(s, xb - 0.01f, py, dd), P(s, xb + 0.06f, py, dd), P(s, xb + 0.1f, py + 0.05f, d - 0.05f),
                                P(s, xb + 0.1f, py + 0.12f, d - kGap - 0.015f), P(s, xb + 0.1f, py + 0.2f, d + 0.02f)};
            Tube(pts, 0.012f, 6);
        }
        Finish(vPipe, FINISH_PLASTIC, lagging, 0.6f);
        Mat(MAT_PAINTED_METAL, 0.1f, VF_NO_SNOW);
        const size_t vHose = V0();
        float hl = rr.Range(0.25f, 0.6f);
        std::vector<V3> hose{P(s, xb - 0.06f, y + 0.005f, front + 0.06f), P(s, xb - 0.05f, y - 0.08f, front + 0.05f),
                             P(s, xb - 0.03f, y - hl, front + 0.04f + rr.Range(-0.02f, 0.02f))};
        Tube(hose, 0.006f, 4, true);
        Finish(vHose, FINISH_PLASTIC, {0.36f, 0.36f, 0.34f}, 0.5f);
    }

    // ------------------------------------------------------------------ PVC replacement windows
    void PvcWindows()
    {
        // block_gen decided which openings were refitted (FacadeSlot::pvc) and left them without the wooden box.
        // The usual Russian refit of a 1.5 m opening is one fixed pane and one tilt-turn sash with its handle on the
        // meeting side; a quarter get two sashes. Every pane sits in a black EPDM gasket.
        for (SlotRef r : windows_)
        {
            const FacadeSlot& s = S(r);
            if (!s.pvc) continue;
            Rng rr(HashU(seed_, 51, Key(r)));
            float seed = FrameSeed(rr, rr.Chance(0.85f) ? kWhite : kBrown);
            const float ft = 0.06f, d0 = 0.045f, d1 = 0.105f, st = 0.055f, gw = 0.006f;
            // The frame runs 1 cm into the reveal at the jambs and head, as the foam and trim close that joint: a
            // 5 mm gap read as a dashed sliver at every distance. The bottom rail sits on the sill.
            float x0 = s.x0 - 0.01f, x1 = s.x1 + 0.01f, y0 = s.y0 + 0.005f, y1 = s.y1 + 0.01f;
            PanelMap pm = SlotPanel(s, s.x0, s.y0, s.x1, s.y1);
            // Mat() clears the panel map; frames keep it (their shading needs the opening, for sill yellowing).
            auto MatP = [&](uint32_t m, float sd, uint32_t fl) { Mat(m, sd, fl); b_.panel = &pm; };
            MatP(MAT_PVC_FRAME, seed, 0);
            CellBox(s, x0, y0, d0, x0 + ft, y1, d1, kSkipLeft | kSkipBack);
            CellBox(s, x1 - ft, y0, d0, x1, y1, d1, kSkipRight | kSkipBack);
            CellBox(s, x0 + ft, y0, d0, x1 - ft, y0 + ft, d1, kSkipBottom | kSkipBack);
            CellBox(s, x0 + ft, y1 - ft, d0, x1 - ft, y1, d1, kSkipTop | kSkipBack);
            bool twoSash = rr.Chance(0.25f);
            int sashSide = rr.Chance(0.5f) ? 1 : 0;
            float split = twoSash ? 0.5f * (x0 + x1) : x0 + (x1 - x0) * (rr.Chance(0.5f) ? 0.45f : 0.55f);
            CellBox(s, split - 0.035f, y0 + ft, d0 - 0.004f, split + 0.035f, y1 - ft, d1, kSkipBack);
            uint32_t gf = VF_NO_SNOW | (s.lit ? VF_GLASS_LIT : 0u) | (s.curtain ? VF_CURTAIN : 0u);
            const float gd = 0.08f;
            for (int side = 0; side < 2; ++side)
            {
                float a = side == 0 ? x0 + ft : split + 0.035f, c = side == 0 ? split - 0.035f : x1 - ft;
                bool sash = twoSash || side == sashSide;
                float ia = a, ic = c, iy0 = y0 + ft, iy1 = y1 - ft;
                float gz = gd;   // the pane's depth (a sash holds it nearer the front)
                MatP(MAT_PVC_FRAME, seed, 0);
                if (sash)
                {
                    // A tilt-turn sash laps 8 mm over the frame and mullion and stands 12 mm proud of them, so its
                    // outline is a step edge with a shadow under it (a flush 2 mm step read as a dashed sliver).
                    const float lap = 0.008f, sf = d0 - 0.016f;
                    float la = a - lap, lc = c + lap, ly0 = iy0 - lap, ly1 = iy1 + lap;
                    CellBox(s, la, ly0, sf, a + st, ly1, d0 + 0.04f, kSkipBack);
                    CellBox(s, c - st, ly0, sf, lc, ly1, d0 + 0.04f, kSkipBack);
                    CellBox(s, a + st, ly0, sf, c - st, iy0 + st, d0 + 0.04f, kSkipBack);
                    CellBox(s, a + st, iy1 - st, sf, c - st, ly1, d0 + 0.04f, kSkipBack);
                    // handle on the meeting side, at mid height (tilt-turn)
                    float hx = side == 1 ? a + st * 0.5f : c - st * 0.5f;
                    CellBox(s, hx - 0.01f, 0.5f * (iy0 + iy1) - 0.07f, sf - 0.024f, hx + 0.01f, 0.5f * (iy0 + iy1) + 0.02f, sf, kSkipBack);
                    ia += st;
                    ic -= st;
                    iy0 += st;
                    iy1 -= st;
                }
                // EPDM gasket: a 6 mm black lip on the pane's face, all round (sealant material: dark, a little glossy).
                MatP(MAT_SEALANT, seed, VF_NO_SNOW);
                const float g0 = gz - 0.004f;
                CellBox(s, ia, iy0, g0, ia + gw, iy1, gz, kSkipBack);
                CellBox(s, ic - gw, iy0, g0, ic, iy1, gz, kSkipBack);
                CellBox(s, ia + gw, iy0, g0, ic - gw, iy0 + gw, gz, kSkipBack);
                CellBox(s, ia + gw, iy1 - gw, g0, ic - gw, iy1, gz, kSkipBack);
                MatP(MAT_GLASS, s.flatSeed, gf);
                CellPane(s, ia, iy0, ic, iy1, gz);
            }
            // New white powder-coated steel drip sill over the old concrete one (the PVC white, no wood grain).
            Mat(MAT_PVC_FRAME, seed, 0);
            CellBox(s, s.x0 - 0.03f, s.y0 + kGap, -0.1f, s.x1 + 0.03f, s.y0 + kGap + 0.008f, 0.04f);
            CellBox(s, s.x0 - 0.03f, s.y0 + kGap - 0.02f, -0.1f, s.x1 + 0.03f, s.y0 + kGap, -0.094f, kSkipTop);   // drip edge
            UseOf(r) |= U_REVEAL;
            ++st_.pvc;
        }
    }

    // ------------------------------------------------------------------ 3e. snow on the sills and the open loggias' rails
    void SnowCaps()
    {
        const V3 wind{SCENE_WIND_TO_X, 0.0f, SCENE_WIND_TO_Z};
        for (size_t bi = 0; bi < blocks_->size(); ++bi)
            for (size_t si = 0; si < (*blocks_)[bi].slots.size(); ++si)
            {
                const SlotRef r{static_cast<int>(bi), si};
                const FacadeSlot& s = S(r);
                const float facing = -Dot(s.normal, wind), up = (s.panelOrigin.y + s.y0) / std::max(Blk(r).roofY, 1.0f);
                SnowLedge l;
                l.right = s.right;
                l.out = s.normal;
                l.seed = H(r, 120);
                l.coarse = bi != 0;
                float cover = 0.0f, melt = 0.0f, nook = 0.0f;
                if (s.kind == FacadeSlot::kLoggia)
                {
                    // The rail top, 8 cm wide. The slab above is flush with it: only a slanting fall reaches it.
                    if (!Free(r, U_GLAZED | U_FRONT | U_PARAPET)) continue;
                    l.back = P(s, s.x0, s.parapetY, s.parapetT - 0.004f);
                    l.width = s.x1 - s.x0;
                    l.depth = s.parapetT - 0.008f;
                    l.openBack = true;
                    cover = 1.0f - 0.65f * Clamp(1.2f * facing, 0.0f, 1.0f);
                }
                else
                {
                    const bool washing = !Free(r, U_LINE);
                    if (!Free(r, U_SILL) && !washing) continue;   // a flower box stands there
                    // From the frame's face to just short of the drip edge (PvcWindows fits its own steel sill).
                    const float back = s.pvc ? 0.028f : s.frameD - 0.001f, drip = s.pvc ? -0.099f : -0.069f;
                    l.back = P(s, s.x0, s.y0 + (s.pvc ? kGap + 0.008f : 0.0f), back);
                    l.width = s.x1 - s.x0;
                    l.depth = back - drip;
                    // Every flat is heated: about one window in three is tight and its sill cold, most leak a little, some a lot;
                    // a lit room and washing hung out thin the snow further. The stairs are colder.
                    const bool warm = s.lit || s.hero;
                    const float leak = H(r, 121), cold = s.kind == FacadeSlot::kStair ? 0.5f : 0.36f, t = H(r, 125);
                    melt = leak < cold ? 0.12f * t : (leak < 0.82f ? 0.42f + 0.22f * t : 0.78f + 0.18f * t);
                    if (warm) melt = std::max(melt, 0.72f + 0.2f * t);
                    if (s.kind == FacadeSlot::kWindow && (washing || (melt > 0.3f && H(r, 122) < 0.34f)))
                    {   // aired since the last fall, or leaned over to hang the washing: one sash's half of the sill is swept
                        const float half = 0.5f * l.width, w = half * (0.6f + 0.3f * H(r, 123));
                        l.gap0 = (H(r, 124) < 0.5f ? 0.0f : half) + 0.5f * (half - w);
                        l.gap1 = l.gap0 + w;
                    }
                    l.over = 0.014f;
                    nook = 1.0f;
                }
                l.settled = LedgeSnowDepth(facing, up, cover, melt, snow_, nook);
                const size_t n = BuildLedgeCap(b_, l);
                if (n == 0) continue;
                ++st_.caps;
                st_.capsBroken += l.gap1 > l.gap0 ? 1 : 0;
                st_.capTris += n;
            }
        Reset();
    }

    // ------------------------------------------------------------------ 3d. flower boxes
    void FlowerBoxes()
    {
        std::vector<SlotRef> cands = windows_;
        for (SlotRef r : loggias_)
            if (Free(r, U_GLAZED)) cands.push_back(r);
        int placed = 0;
        for (SlotRef r : Ranked(cands, 60))
        {
            if (placed >= boxes_) break;
            const FacadeSlot& s = S(r);
            if (s.hero) continue;
            Rng rr(HashU(seed_, 61, Key(r)));
            if (s.kind == FacadeSlot::kWindow)
            {
                if (!Free(r, U_SILL)) continue;
                float y = s.y0 + kGap + (Free(r, U_REVEAL) ? 0.0f : 0.012f);
                float len = rr.Range(0.6f, 1.25f);
                float cx = 0.5f * (s.x0 + s.x1) + rr.Range(-0.1f, 0.1f);
                FlowerBox(s, cx - 0.5f * len, cx + 0.5f * len, y, -0.015f, rr, true);
                UseOf(r) |= U_SILL;
            }
            else
            {
                if (!Free(r, U_PARAPET | U_FRONT)) continue;
                float len = rr.Range(0.8f, 1.6f);
                float cx = 0.5f * (s.x0 + s.x1) + rr.Range(-0.4f, 0.4f);
                FlowerBox(s, cx - 0.5f * len, cx + 0.5f * len, s.parapetY - 0.12f, -kGap - 0.003f, rr, false);
                UseOf(r) |= U_PARAPET;
            }
            ++placed;
        }
        st_.boxes = placed;
    }

    void FlowerBox(const FacadeSlot& s, float x0, float x1, float y, float dBack, Rng& rr, bool onSill)
    {
        const float h = rr.Range(0.15f, 0.2f), dep = rr.Range(0.17f, 0.22f), wall = 0.015f;
        float front = dBack - dep;
        bool plastic = rr.Chance(0.5f);
        float seed = plastic ? FrameSeed(rr, kWhite) : FrameSeed(rr, rr.Chance(0.6f) ? kBrown : kBareWood);
        Mat(plastic ? MAT_PVC_FRAME : MAT_FRAME, seed, 0);
        CellBox(s, x0, y, front, x1, y + h, dBack, kSkipTop);
        // Inner walls and the soil, 2.5 cm below the rim.
        float ys = y + h - 0.025f;
        CellPane(s, x0 + wall, ys, x1 - wall, y + h, front + wall); // inner face of the front wall faces in: emit facing -N
        {
            // the pane above faces outward; add the inward-facing one too so the rim reads from above
            V3 o = P(s, x0 + wall, ys, front + wall);
            Para(o, s.right * (x1 - x0 - 2 * wall), kUp * (y + h - ys), -s.normal);
        }
        Para(P(s, x0 + wall, ys, dBack - wall), s.right * (x1 - x0 - 2 * wall), kUp * (y + h - ys), s.normal);
        Para(P(s, x0 + wall, ys, front + wall), -s.normal * (dep - 2 * wall), kUp * (y + h - ys), s.right);
        Para(P(s, x1 - wall, ys, front + wall), -s.normal * (dep - 2 * wall), kUp * (y + h - ys), -s.right);
        // Rim top.
        auto rim = [&](float xa, float da, float xb, float db) {
            Para(P(s, xa, y + h, da), s.right * (xb - xa), -s.normal * (db - da), kUp);
        };
        rim(x0, front, x1, front + wall);
        rim(x0, dBack - wall, x1, dBack);
        rim(x0, front + wall, x0 + wall, dBack - wall);
        rim(x1 - wall, front + wall, x1, dBack - wall);
        // Dry potting soil: peat and loam, darker than the yard's bare earth (0.17); the dirt scan carries the crumbs.
        Mat(MAT_DIRT, rr.Uniform(), 0);
        const size_t vSoil = V0();
        Para(P(s, x0 + wall, ys, front + wall), s.right * (x1 - x0 - 2 * wall), -s.normal * (dep - 2 * wall), kUp);
        Finish(vSoil, FINISH_POTTING_SOIL, {0.105f, 0.082f, 0.060f}, 0.0f);
        // Dead stems from last summer.
        Mat(MAT_BARK, rr.Uniform(), 0);
        int stems = rr.IRange(3, 9);
        const size_t vStems = V0();
        for (int k = 0; k < stems; ++k)
        {
            float sx = rr.Range(x0 + 0.04f, x1 - 0.04f), sd = rr.Range(front + 0.04f, dBack - 0.04f);
            float sh = rr.Range(0.08f, 0.32f);
            V3 a = P(s, sx, ys, sd);
            V3 lean = s.right * rr.Range(-0.06f, 0.06f) - s.normal * rr.Range(0.0f, 0.06f);
            std::vector<V3> pts{a, a + kUp * (sh * 0.5f) + lean * 0.3f, a + kUp * sh + lean - kUp * rr.Range(0.0f, 0.05f)};
            Tube(pts, 0.0028f, 3);
        }
        for (size_t i = vStems; i < V0(); ++i)   // straw, not the tree material's birch
        {
            b_.mesh().vertices[i].flags |= VF_ALBEDO_OVERRIDE;
            b_.mesh().vertices[i].windowRect = {0.21f, 0.165f, 0.10f, 0.9f};
        }
        // Brackets.
        Mat(MAT_RUST_METAL, rr.Uniform(), 0);
        for (int k = 0; k < 2; ++k)
        {
            float bx = k == 0 ? x0 + 0.08f : x1 - 0.1f;
            CellBox(s, bx, y - 0.012f, front, bx + 0.02f, y - 0.002f, onSill ? -0.075f : dBack, 0);
            float yTop = onSill ? -0.07f : 0.0f;
            V3 wa = P(s, bx + 0.01f, y + yTop - 0.22f, -kGap - 0.008f), wb = P(s, bx + 0.01f, y - 0.008f, front + 0.02f);
            Rod(wa, wb, 0.006f, 4);
            CellBox(s, bx - 0.01f, y + yTop - 0.26f, -kGap - 0.006f, bx + 0.03f, y + yTop - 0.18f, -kGap, kSkipBack);
            if (!onSill) // hooks over the parapet top
                CellBox(s, bx, s.parapetY + kGap, -kGap - 0.006f, bx + 0.02f, s.parapetY + kGap + 0.006f, s.parapetT + 0.01f);
        }
        ++st_.boxes;
        --st_.boxes;
    }

    // ------------------------------------------------------------------ 2. laundry
    struct Garment { float w, len; Washing kind; };
    Garment PickGarment(Rng& rr, float maxLen)
    {
        float k = rr.Uniform();
        Garment g;
        if (k < 0.22f) g = {rr.Range(0.45f, 0.6f), rr.Range(0.7f, 0.95f), Washing::Towel};
        else if (k < 0.34f) g = {rr.Range(1.0f, 1.5f), rr.Range(0.8f, 1.1f), Washing::Sheet};       // or a duvet cover
        else if (k < 0.52f) g = {rr.Range(0.45f, 0.55f), rr.Range(0.6f, 0.75f), Washing::Shirt};    // pegged by the hem
        else if (k < 0.66f) g = {rr.Range(0.36f, 0.44f), rr.Range(0.85f, 1.05f), Washing::Trousers};
        else if (k < 0.78f) g = {rr.Range(0.55f, 0.7f), rr.Range(0.45f, 0.55f), Washing::Pillowcase};
        else g = {rr.Range(0.1f, 0.25f), rr.Range(0.15f, 0.32f), Washing::Small};
        if (g.kind == Washing::Small && g.w < 0.16f) g.kind = Washing::Sock;
        g.len = std::min(g.len, maxLen);
        return g;
    }

    // Arc-length parameterised point on a polyline.
    static V3 Along(const std::vector<V3>& pts, const std::vector<float>& acc, float s)
    {
        for (size_t i = 0; i + 1 < pts.size(); ++i)
            if (s <= acc[i + 1] || i + 2 == pts.size())
            {
                float seg = std::max(acc[i + 1] - acc[i], 1e-6f);
                return Lerp(pts[i], pts[i + 1], Clamp((s - acc[i]) / seg, 0.0f, 1.0f));
            }
        return pts.back();
    }

    // Hangs garments along a line. `side` is the horizontal unit normal of the front side;
    // maxLen limits the garment length. wind (m/s) and the free depth in front
    // and behind (m) limit how far a piece leans.
    struct Air { float wind, front, back; };
    void HangLine(std::vector<V3> pts, float radius, bool ownTube, V3 side, Air air, float maxLen, float fill,
                  uint32_t flags, Rng& rr, float ropeSeed)
    {
        LaundryLine line;
        line.points = pts;
        line.radius = radius;
        line.ownTube = ownTube;
        Mesh& m = b_.mesh();
        if (ownTube)
        {
            line.firstVertex = static_cast<uint32_t>(m.vertices.size());
            line.firstIndex = static_cast<uint32_t>(m.indices.size());
            Mat(MAT_CLOTH, ropeSeed, flags | VF_NO_SNOW);
            Tube(pts, radius, pts.front().z > kNearZ ? 3 : 5);
            line.vertexCount = static_cast<uint32_t>(m.vertices.size()) - line.firstVertex;
            line.indexCount = static_cast<uint32_t>(m.indices.size()) - line.firstIndex;
        }
        maxLen_ = maxLen;
        std::vector<float> acc{0};
        for (size_t i = 1; i < pts.size(); ++i) acc.push_back(acc.back() + Length(pts[i] - pts[i - 1]));
        const float total = acc.back();
        float sPos = rr.Range(0.05f, 0.2f);
        while (sPos < total - 0.12f)
        {
            Garment g = PickGarment(rr, maxLen);
            if (sPos + g.w > total - 0.04f) g.w = total - 0.04f - sPos;
            if (g.w < 0.09f) break;
            if (rr.Uniform() < fill)
                line.cloths.push_back(Garment3D(pts, acc, total, sPos, g, side, radius, air, flags, rr));
            sPos += g.w + rr.Range(0.03f, 0.14f);
        }
        st_.cloths += static_cast<int>(line.cloths.size());
        ++st_.lines;
        if (lines_) lines_->push_back(std::move(line));
    }

    LaundryCloth Garment3D(const std::vector<V3>& pts, const std::vector<float>& acc, float total, float s0, Garment g,
                           V3 side, float radius, Air air, uint32_t flags, Rng& rr)
    {
        HungSpec h;
        h.kind = g.kind;
        // A narrow remnant at the end of the line cannot be a sheet or a shirt: it is whatever fits there.
        if (g.w < 0.16f) h.kind = Washing::Sock;
        else if (g.w < 0.34f && (g.kind == Washing::Shirt || g.kind == Washing::Trousers)) h.kind = Washing::Small;
        h.w = g.w;
        h.len = h.kind == Washing::Sock ? std::min(g.len, 0.28f) : g.len;
        h.maxLen = std::max(maxLen_, h.len);
        h.seed = LaundrySeed(rr);
        h.side = side;
        h.lineRadius = radius;
        h.wind = air.wind;
        h.roomFront = air.front;
        h.roomBack = air.back;
        // Mesh spacing by how near anyone gets. Rows go first: the folds run down the cloth, and its smooth normals and
        // the shader's fine folds hide missing rows, while the columns draw the folds of the top edge and the hem.
        const V3 at = pts.front();
        if (at.z > kNearZ) h.cell = 0.19f;                                  // the block across the yard, over 50 m
        else if (at.z > kRearZ) { h.cell = 0.120f; h.rowAspect = 2.6f; }    // the rear facade, over 12 m from any camera with a view of it
        else if (at.y > kThirdFloorTop) { h.cell = 0.076f; h.rowAspect = 2.4f; }
        else h.cell = 0.060f;                                               // over the yard's walks
        for (int i = 0; i < 3; ++i) rr.Uniform();             // the old generator's draws, so every line keeps its pieces
        Mat(MAT_CLOTH, h.seed, flags | VF_NO_SNOW);
        return HangPiece(b_, [&](float s) { return Along(pts, acc, s); }, total, s0, h);
    }

    // The piece's size for cloth_shared.h: the lower hem, a towel's second band, a rug's border and centre.
    void SetClothSize(const LaundryCloth& c)
    {
        for (uint32_t i = 0; i < c.vertexCount; ++i) b_.mesh().vertices[c.firstVertex + i].panelSize = {c.width, c.length};
    }

    void Laundry()
    {
        // (a) Inside open loggias: on the block's drying rack, or on two lines strung between the side fins.
        for (SlotRef r : Ranked(loggias_, 70))
        {
            const FacadeSlot& s = S(r);
            if (!Free(r, U_GLAZED | U_INSIDE) || H(r, 71) >= laundryChance_ * 1.6f) continue;
            if (H(r, 72) >= 0.62f) continue; // keeps the share near laundryChance_ of the open loggias
            Rng rr(HashU(seed_, 71, Key(r)));
            V3 side = s.normal;
            const float floorClear = s.crate ? s.crateTop + 0.1f : 0.25f;
            if (s.rackRods > 0)
            {
                for (int k = 0; k < s.rackRods; ++k)
                {
                    float d = 0.25f + 0.2f * static_cast<float>(k);
                    if (k > 0 && rr.Chance(0.35f)) continue;
                    const std::vector<V3> dense = CordPoints(P(s, s.x0, s.rackY, d), P(s, s.x1, s.rackY, d), s.rackSag, 4);   // the block's cord
                    HangLine(dense, kRackCord, false, side, {0.6f, 0.17f, 0.17f}, std::min(1.0f, s.rackY - s.rackSag - floorClear - 0.05f), 0.75f,
                             VF_LOGGIA, rr, 0);
                }
            }
            else
            {
                float y = s.y1 - 0.12f;
                int n = rr.Chance(0.5f) ? 2 : 1;
                for (int k = 0; k < n; ++k)
                {
                    float d = 0.33f + 0.3f * static_cast<float>(k);
                    std::vector<V3> pts = Sag(P(s, s.x0 + 0.004f, y, d), P(s, s.x1 - 0.004f, y + rr.Range(-0.03f, 0.03f), d),
                                              rr.Range(0.03f, 0.07f), 6);
                    HangLine(pts, 0.002f, true, side, {0.6f, 0.27f, 0.27f}, std::min(1.0f, y - 0.07f - floorClear), 0.8f, VF_LOGGIA, rr,
                             RopeSeed(rr));
                }
            }
            UseOf(r) |= U_INSIDE;
        }
        // (b) Lines on brackets outside windows and outside loggia parapets.
        std::vector<SlotRef> cands;
        for (SlotRef r : windows_)
            if (S(r).floor > 0 && !S(r).hero) cands.push_back(r);
        for (SlotRef r : loggias_)
            if (S(r).floor > 0) cands.push_back(r);
        int placed = 0;
        for (SlotRef r : Ranked(cands, 80))
        {
            if (placed >= outsideLines_) break;
            const FacadeSlot& s = S(r);
            Rng rr(HashU(seed_, 81, Key(r)));
            float xa, xb, y, maxLen;
            if (s.kind == FacadeSlot::kWindow)
            {
                if (!Free(r, U_BELOW | U_SILL)) continue;
                xa = s.x0 + 0.08f;
                xb = s.x1 - 0.08f;
                y = s.y0 - 0.1f;
                maxLen = 0.7f;
                UseOf(r) |= U_BELOW | U_SILL | U_LINE;
            }
            else
            {
                if (!Free(r, U_PARAPET | U_FRONT)) continue;
                xa = s.x0 + 0.1f;
                xb = s.x1 - 0.1f;
                y = s.parapetY - 0.06f;
                maxLen = 0.75f;
                UseOf(r) |= U_PARAPET;
            }
            // Arms: square tube out from the wall, with a strut; 3-4 lines between them.
            Mat(MAT_RUST_METAL, rr.Uniform(), 0);
            const float reach = rr.Range(0.5f, 0.65f);
            float droopArm = rr.Range(0.0f, 0.06f);
            for (int k = 0; k < 2; ++k)
            {
                float x = k == 0 ? xa : xb;
                V3 a = P(s, x, y, -kGap - 0.01f), bq = P(s, x, y - droopArm, -reach);
                Rod(a, bq, 0.011f, 4);
                Rod(P(s, x, y - 0.3f, -kGap - 0.008f), Lerp(a, bq, 0.55f), 0.008f, 4);
                CellBox(s, x - 0.03f, y - 0.34f, -kGap - 0.008f, x + 0.03f, y + 0.03f, -kGap, kSkipBack);
            }
            int nl = rr.IRange(3, 4);
            for (int k = 0; k < nl; ++k)
            {
                float t = (static_cast<float>(k) + 1.0f) / static_cast<float>(nl);
                float d = -kGap - 0.01f - (reach - 0.03f) * t;
                float yy = y - droopArm * t + 0.012f;
                std::vector<V3> pts = Sag(P(s, xa + 0.012f, yy, d), P(s, xb - 0.012f, yy, d), rr.Range(0.01f, 0.035f), 6);
                // nearest line first: between it and the wall there is only its own reach
                const float step = (reach - 0.03f) / static_cast<float>(nl);
                HangLine(pts, 0.002f, true, s.normal, {1.2f, k + 1 < nl ? step : 0.5f, step * static_cast<float>(k + 1)}, maxLen, 0.7f, 0, rr, RopeSeed(rr));
            }
            ++placed;
        }
        // (c) Rugs aired over open loggia parapets.
        int rugs = 0;
        for (SlotRef r : Ranked(loggias_, 90))
        {
            if (rugs >= rugs_) break;
            const FacadeSlot& s = S(r);
            if (!Free(r, U_GLAZED | U_PARAPET | U_FRONT) || s.floor == 0) continue;
            Rng rr(HashU(seed_, 91, Key(r)));
            float w = rr.Range(1.2f, 1.9f), len = rr.Range(0.55f, 0.85f);
            float xa = 0.5f * (s.x0 + s.x1) - 0.5f * w + rr.Range(-0.2f, 0.2f);
            xa = Clamp(xa, s.x0 - 0.1f, s.x1 + 0.1f - w);
            Rug(s, xa, w, len, rr);
            UseOf(r) |= U_PARAPET;
            ++rugs;
        }
        st_.rugs = rugs;
    }

    // A rug over the parapet: row 0 on the inner edge of the top, row 1 on the outer edge, then down the face.
    void Rug(const FacadeSlot& s, float xa, float w, float len, Rng& rr)
    {
        LaundryLine line;
        line.points = {P(s, xa, s.parapetY + kGap, -kGap - 0.004f), P(s, xa + w, s.parapetY + kGap, -kGap - 0.004f)};
        line.ownTube = false;
        LaundryCloth c;
        c.cols = std::clamp(static_cast<int>(std::lround(w / 0.2f)), 4, 10);
        c.rows = 5;
        c.width = w;
        c.length = len + s.parapetT;
        c.seed = RugSeed(rr);
        c.side = s.normal;
        const int nc = c.cols + 1, nr = c.rows + 1;
        for (int i = 0; i < nc; ++i)
        {
            c.pinned.push_back(true);
            c.lineT.push_back(static_cast<float>(i) / static_cast<float>(c.cols));
        }
        const float off = kGap + 0.004f;
        for (int j = 0; j < nr; ++j)
            for (int i = 0; i < nc; ++i)
            {
                float x = xa + w * static_cast<float>(i) / static_cast<float>(c.cols);
                V3 p;
                if (j == 0) p = P(s, x, s.parapetY + off, s.parapetT + 0.02f);
                else
                {
                    float v = static_cast<float>(j - 1) / static_cast<float>(c.rows - 1);
                    float wave = 0.006f * std::sin(static_cast<float>(i) * 1.7f) * v;
                    // rounded over the edge, then straight down the face
                    p = P(s, x, s.parapetY + off - len * v, -off - wave - 0.01f * v);
                }
                c.rest.push_back(p);
            }
        Mesh& m = b_.mesh();
        c.firstVertex = static_cast<uint32_t>(m.vertices.size());
        c.firstIndex = static_cast<uint32_t>(m.indices.size());
        Mat(MAT_CLOTH, c.seed, VF_NO_SNOW);
        std::vector<V3> nrm(c.rest.size());
        // The corner row belongs to both surfaces of the fold.
        const V3 foldNormal = Normalize(kUp + s.normal);
        for (int j = 0; j < nr; ++j)
        {
            const V3 rowNormal = j == 0 ? kUp : (j == 1 ? foldNormal : s.normal);
            for (int i = 0; i < nc; ++i)
                nrm[static_cast<size_t>(j * nc + i)] = rowNormal;
        }
        for (int sd = 0; sd < 2; ++sd)
        {
            float sg = sd == 0 ? 1.0f : -1.0f;
            uint32_t base = static_cast<uint32_t>(m.vertices.size());
            for (int j = 0; j < nr; ++j)
                for (int i = 0; i < nc; ++i)
                {
                    size_t k = static_cast<size_t>(j * nc + i);
                    V3 n = nrm[k] * sg;
                    V3 T = s.right * sg;
                    V3 B = Normalize(Cross(n, T));
                    if (std::fabs(n.y) < 0.5f && B.y < 0) B = -B;
                    float vAcc = j == 0 ? 0.0f : s.parapetT + 0.03f + len * static_cast<float>(j - 1) / static_cast<float>(c.rows - 1);
                    b_.EmitUV(c.rest[k] + n * 0.001f, n, T, B, w * static_cast<float>(i) / static_cast<float>(c.cols), -vAcc);
                }
            for (int j = 0; j < c.rows; ++j)
                for (int i = 0; i < c.cols; ++i)
                {
                    uint32_t a = base + static_cast<uint32_t>(j * nc + i), bq = a + 1, cc = a + static_cast<uint32_t>(nc) + 1,
                             d = a + static_cast<uint32_t>(nc);
                    auto PV = [&](uint32_t id) { return V3{m.vertices[id].pos.x, m.vertices[id].pos.y, m.vertices[id].pos.z}; };
                    V3 hint = Normalize(nrm[static_cast<size_t>(j * nc + i)] + nrm[static_cast<size_t>((j + 1) * nc + i)]) * sg;
                    b_.Tri(a, bq, cc, PV(a), PV(bq), PV(cc), hint);
                    b_.Tri(a, cc, d, PV(a), PV(cc), PV(d), hint);
                }
        }
        c.vertexCount = static_cast<uint32_t>(m.vertices.size()) - c.firstVertex;
        c.indexCount = static_cast<uint32_t>(m.indices.size()) - c.firstIndex;
        SetClothSize(c);
        line.cloths.push_back(std::move(c));
        ++st_.cloths;
        if (lines_) lines_->push_back(std::move(line));
    }

    // ------------------------------------------------------------------ 3e. drooping cables between windows
    void Cables()
    {
        int placed = 0;
        for (SlotRef r : Ranked(windows_, 100))
        {
            if (placed >= cables_) break;
            const FacadeSlot& s = S(r);
            if (s.floor == 0) continue;
            SlotRef nb;
            int dc = 1;
            if (!Neighbour(r, dc, 0, nb)) continue;
            const FacadeSlot& t = S(nb);
            if (t.kind == FacadeSlot::kStair) continue;
            if (!Free(r, U_STRIP_R) || !Free(nb, U_STRIP_L | U_FRONT)) continue;
            Rng rr(HashU(seed_, 101, Key(r)));
            float ya = s.y1 - rr.Range(0.05f, 0.25f);
            V3 a = P(s, s.x1 + 0.05f, ya, -0.016f);
            V3 bq;
            std::vector<V3> tail;
            if (t.kind == FacadeSlot::kWindow)
            {
                bq = P(t, t.x0 - 0.05f, t.y1 - rr.Range(0.05f, 0.25f), -0.016f);
                tail = {P(t, t.x0 + 0.03f, t.y1 - 0.05f, 0.06f)};
            }
            else
            {
                bq = P(t, 0.07f, t.parapetY + rr.Range(0.2f, 0.9f), -0.016f);
                tail = {P(t, 0.07f, t.y1 - 0.02f, -0.016f)};
            }
            std::vector<V3> cab{P(s, s.x1 - 0.03f, ya + 0.04f, 0.06f), P(s, s.x1 + 0.02f, ya + 0.02f, -0.016f)};
            Append(cab, Sag(a, bq, rr.Range(0.12f, 0.4f), 14, -s.normal * 0.0f));
            Append(cab, tail);
            Mat(MAT_PAINTED_METAL, 0.02f + rr.Uniform() * 0.1f, VF_NO_SNOW);
            const size_t vCab = V0();
            Tube(cab, rr.Range(0.003f, 0.005f), 4);
            Sheath(vCab);
            UseOf(r) |= U_STRIP_R;
            UseOf(nb) |= U_STRIP_L;
            ++placed;
            ++st_.cables;
        }
    }
};

} // namespace

void BuildFacadeLife(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene,
                     std::vector<LaundryLine>* lines)
{
    (void)scene;
    Life life(cfg, b, lines);
    life.Run(blocks);
    b.xf = Xform{};
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
}

void BuildFacadeLife(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene)
{
    BuildFacadeLife(cfg, blocks, b, scene, nullptr);
}

} // namespace sw::geo
