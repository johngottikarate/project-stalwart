// ao_bake.cpp - per-vertex ambient visibility baked by CPU ray casting (AO agent).
//
// Pipeline
//   1. Gather the mesh's non-degenerate triangles (v0, e1, e2 precomputed for Moller-Trumbore).
//   2. Build a BVH: binned SAH (12 bins, 3 axes per pass), leaves of at most 4 triangles, nodes in
//      one flattened depth-first array (left child = node + 1, right child stored), triangles
//      reordered into leaf order. Large subtrees near the root are built on worker threads into
//      private arrays and spliced back in a fixed order, so the layout never depends on timing.
//   3. Deduplicate vertices: (position, normal) quantised to 0.1 mm / 1e-4 are keyed in an
//      open-addressing table filled serially in vertex order. Flat-shaded and triangle-soup
//      geometry repeats the same (pos, normal) many times; each distinct key is baked once by its
//      first vertex and the result is copied to the rest.
//   4. Bake each distinct key on std::thread workers (atomic chunk counter). Rays: a Hammersley
//      set ((i + 0.5) / N, radical inverse base 2), Cranley-Patterson rotated by two hashes of the
//      quantised key, mapped to a cosine-weighted hemisphere around the normal. Origin =
//      pos + normal * normalOffset. Each result depends only on that vertex's own inputs, so the
//      output is bitwise identical for any thread count.
//
// Weighting (documented choice)
//   ao = 1 - (1/N) * sum_i w(t_i), with t_i the CLOSEST hit along ray i inside maxDistance and
//   w(t) = 1 - (t / maxDistance)^2 (w = 0 for a miss). Near hits count fully, hits close to
//   maxDistance fade out, so there is no visible "shell" where geometry just enters the search
//   radius (important for a courtyard where the opposite facade sits near the 8 m limit). Because
//   cosine-weighted sampling already carries the Lambert term, the plain mean is the estimator.
//   The falloff needs the closest hit, so traversal is ordered (near child first) with a
//   shrinking tmax. With the falloff disabled (test hook below) the bake is a pure any-hit
//   occlusion query with early-out, and ao is the cosine-weighted unoccluded fraction.
#include "geometry/ao_bake.h"
#include "geometry/geo_util.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

namespace sw::geo {

// Test-only entry point (declared by tools/aotest.cpp, not in the header): distanceFalloff = false
// gives the unweighted occlusion fraction; uniqueKeysOut (optional) receives the number of
// distinct (pos, normal) keys that were actually ray cast.
AoStats BakeAmbientVisibilityTest(Mesh& mesh, const AoSettings& settings, bool distanceFalloff,
                                  size_t* uniqueKeysOut);

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr int kBins = 12;
constexpr uint32_t kMaxLeaf = 4;
constexpr int kMaxSahDepth = 96;     // deeper than this: plain median splits (bounded depth)
constexpr int kStackSize = 192;      // > kMaxSahDepth + log2(max triangles)
constexpr int kParallelDepth = 5;    // up to 2^5 concurrent subtree builds
constexpr uint32_t kParallelMin = 32768;
constexpr float kBaryEps = 1e-5f;    // slight triangle expansion: closes cracks on shared edges
constexpr float kTMin = 1e-5f;

struct Box
{
    V3 lo{kInf, kInf, kInf};
    V3 hi{-kInf, -kInf, -kInf};
    void Grow(V3 p) { lo = Min(lo, p); hi = Max(hi, p); }
    void Grow(const Box& b) { lo = Min(lo, b.lo); hi = Max(hi, b.hi); }
    float Area() const
    {
        if (!(hi.x >= lo.x)) return 0.0f;
        V3 e = hi - lo;
        return 2.0f * (e.x * e.y + e.y * e.z + e.z * e.x);
    }
};

struct Node // 32 bytes
{
    float lo[3];
    uint32_t link;  // interior: index of the right child (left = this + 1); leaf: first triangle
    float hi[3];
    uint32_t count; // 0 = interior, else number of triangles in the leaf
};
static_assert(sizeof(Node) == 32, "Node layout");

struct Tri // Moller-Trumbore precomputation
{
    V3 v0, e1, e2;
};

struct BuildInput
{
    const V3* cen;
    const Box* box;
    uint32_t* idx;
    bool parallel;
};

void BuildRec(const BuildInput& in, uint32_t b, uint32_t e, int depth, std::vector<Node>& out)
{
    Box nb, cb;
    for (uint32_t i = b; i < e; ++i)
    {
        uint32_t t = in.idx[i];
        nb.Grow(in.box[t]);
        cb.Grow(in.cen[t]);
    }
    const uint32_t self = static_cast<uint32_t>(out.size());
    {
        Node nd{};
        nd.lo[0] = nb.lo.x; nd.lo[1] = nb.lo.y; nd.lo[2] = nb.lo.z;
        nd.hi[0] = nb.hi.x; nd.hi[1] = nb.hi.y; nd.hi[2] = nb.hi.z;
        out.push_back(nd);
    }
    const uint32_t n = e - b;
    if (n <= 1)
    {
        out[self].link = b;
        out[self].count = n;
        return;
    }

    // ---- binned SAH over all three axes in one pass ----
    int bestAxis = -1, bestSplit = 0;
    float bestCost = kInf;
    float scale[3] = {0, 0, 0};
    if (depth < kMaxSahDepth)
    {
        struct Bin { Box b; uint32_t n = 0; };
        Bin bins[3][kBins];
        bool any = false;
        for (int a = 0; a < 3; ++a)
        {
            float ext = cb.hi[a] - cb.lo[a];
            if (ext > 1e-9f) { scale[a] = static_cast<float>(kBins) * 0.99999f / ext; any = true; }
        }
        if (any)
        {
            for (uint32_t i = b; i < e; ++i)
            {
                uint32_t t = in.idx[i];
                V3 c = in.cen[t];
                for (int a = 0; a < 3; ++a)
                {
                    if (scale[a] <= 0.0f) continue;
                    int k = static_cast<int>((c[a] - cb.lo[a]) * scale[a]);
                    k = std::clamp(k, 0, kBins - 1);
                    bins[a][k].b.Grow(in.box[t]);
                    bins[a][k].n++;
                }
            }
            for (int a = 0; a < 3; ++a)
            {
                if (scale[a] <= 0.0f) continue;
                float rightArea[kBins];
                uint32_t rightCount[kBins];
                Box acc;
                uint32_t cnt = 0;
                for (int k = kBins - 1; k > 0; --k)
                {
                    acc.Grow(bins[a][k].b);
                    cnt += bins[a][k].n;
                    rightArea[k] = acc.Area();
                    rightCount[k] = cnt;
                }
                acc = Box{};
                cnt = 0;
                for (int k = 1; k < kBins; ++k) // split between bin k-1 and k
                {
                    acc.Grow(bins[a][k - 1].b);
                    cnt += bins[a][k - 1].n;
                    if (cnt == 0 || rightCount[k] == 0) continue;
                    float cost = acc.Area() * static_cast<float>(cnt) +
                                 rightArea[k] * static_cast<float>(rightCount[k]);
                    if (cost < bestCost) { bestCost = cost; bestAxis = a; bestSplit = k; }
                }
            }
        }
    }

    // SAH: traversal cost 1, triangle cost 1.
    const float area = nb.Area();
    const float splitCost = (bestAxis >= 0 && area > 0.0f) ? 1.0f + bestCost / area : kInf;
    if (n <= kMaxLeaf && splitCost >= static_cast<float>(n))
    {
        out[self].link = b;
        out[self].count = n;
        return;
    }

    uint32_t mid = b;
    if (bestAxis >= 0)
    {
        const int a = bestAxis;
        const float lo = cb.lo[a], sc = scale[a];
        const int split = bestSplit;
        uint32_t* p = std::partition(in.idx + b, in.idx + e, [&](uint32_t t) {
            int k = std::clamp(static_cast<int>((in.cen[t][a] - lo) * sc), 0, kBins - 1);
            return k < split;
        });
        mid = static_cast<uint32_t>(p - in.idx);
    }
    if (mid == b || mid == e)
    {
        // Object median along the widest centroid axis (deterministic tie-break on index).
        V3 ext = cb.hi - cb.lo;
        int a = (ext.x >= ext.y && ext.x >= ext.z) ? 0 : (ext.y >= ext.z ? 1 : 2);
        mid = b + n / 2;
        std::nth_element(in.idx + b, in.idx + mid, in.idx + e, [&](uint32_t x, uint32_t y) {
            float cx = in.cen[x][a], cy = in.cen[y][a];
            return cx < cy || (cx == cy && x < y);
        });
    }

    if (in.parallel && depth < kParallelDepth && n >= kParallelMin)
    {
        std::vector<Node> right;
        std::thread th([&] { BuildRec(in, mid, e, depth + 1, right); });
        BuildRec(in, b, mid, depth + 1, out);
        th.join();
        const uint32_t base = static_cast<uint32_t>(out.size());
        out[self].link = base;
        out[self].count = 0;
        for (Node nd : right)
        {
            if (nd.count == 0) nd.link += base;
            out.push_back(nd);
        }
    }
    else
    {
        BuildRec(in, b, mid, depth + 1, out);
        out[self].link = static_cast<uint32_t>(out.size());
        out[self].count = 0;
        BuildRec(in, mid, e, depth + 1, out);
    }
}

struct Bvh
{
    std::vector<Node> nodes;
    std::vector<Tri> tris;
    std::vector<uint32_t> sourceTriangles;
};

inline bool BoxHit(const Node& nd, V3 o, V3 inv, float tmax, float& tEntry)
{
    float tx0 = (nd.lo[0] - o.x) * inv.x, tx1 = (nd.hi[0] - o.x) * inv.x;
    float ty0 = (nd.lo[1] - o.y) * inv.y, ty1 = (nd.hi[1] - o.y) * inv.y;
    float tz0 = (nd.lo[2] - o.z) * inv.z, tz1 = (nd.hi[2] - o.z) * inv.z;
    float tn = std::max(std::max(std::min(tx0, tx1), std::min(ty0, ty1)), std::max(std::min(tz0, tz1), 0.0f));
    float tf = std::min(std::min(std::max(tx0, tx1), std::max(ty0, ty1)), std::min(std::max(tz0, tz1), tmax));
    tEntry = tn;
    return tn <= tf * 1.0000004f; // conservative: rounding must not cull flat (zero-thickness) boxes
}

// Returns the closest hit distance in (kTMin, tmax), or -1. With anyHit the first hit found is
// returned (not necessarily the closest).
template<bool TrackHit = false>
float Trace(const Bvh& bvh, V3 o, V3 d, float tmax, bool anyHit, MeshRayHit* details = nullptr)
{
    if (bvh.nodes.empty()) return -1.0f;
    auto rcp = [](float v) { return 1.0f / (std::fabs(v) > 1e-20f ? v : std::copysign(1e-20f, v)); };
    const V3 inv{rcp(d.x), rcp(d.y), rcp(d.z)};
    const Node* nodes = bvh.nodes.data();
    const Tri* tris = bvh.tris.data();

    float best = tmax;
    bool hit = false;
    struct Entry { uint32_t node; float t; };
    Entry stack[kStackSize];
    int sp = 0;

    float t0;
    if (!BoxHit(nodes[0], o, inv, best, t0)) return -1.0f;
    uint32_t ni = 0;
    for (;;)
    {
        const Node& nd = nodes[ni];
        if (nd.count)
        {
            const Tri* tp = tris + nd.link;
            for (uint32_t k = 0; k < nd.count; ++k)
            {
                const Tri& tr = tp[k];
                V3 p = Cross(d, tr.e2);
                float det = Dot(tr.e1, p);
                if (std::fabs(det) < 1e-30f) continue;
                float id = 1.0f / det;
                V3 s = o - tr.v0;
                float u = Dot(s, p) * id;
                if (u < -kBaryEps || u > 1.0f + kBaryEps) continue;
                V3 q = Cross(s, tr.e1);
                float v = Dot(d, q) * id;
                if (v < -kBaryEps || u + v > 1.0f + kBaryEps) continue;
                float t = Dot(tr.e2, q) * id;
                if (t > kTMin && t < best)
                {
                    best = t;
                    hit = true;
                    if (anyHit) return best;
                    if constexpr (TrackHit)
                        *details = {t, u, v, bvh.sourceTriangles[nd.link + k]};
                }
            }
        }
        else
        {
            uint32_t a = ni + 1, c = nd.link;
            float ta, tc;
            bool ha = BoxHit(nodes[a], o, inv, best, ta);
            bool hc = BoxHit(nodes[c], o, inv, best, tc);
            if (ha && hc)
            {
                if (tc < ta) { std::swap(a, c); std::swap(ta, tc); }
                stack[sp++] = {c, tc};
                ni = a;
                continue;
            }
            if (ha) { ni = a; continue; }
            if (hc) { ni = c; continue; }
        }
        // pop, skipping subtrees that start beyond the current closest hit
        for (;;)
        {
            if (sp == 0) return hit ? best : -1.0f;
            --sp;
            if (stack[sp].t <= best) { ni = stack[sp].node; break; }
        }
    }
}

inline float RadicalInverse2(uint32_t i)
{
    i = (i << 16) | (i >> 16);
    i = ((i & 0x00FF00FFu) << 8) | ((i & 0xFF00FF00u) >> 8);
    i = ((i & 0x0F0F0F0Fu) << 4) | ((i & 0xF0F0F0F0u) >> 4);
    i = ((i & 0x33333333u) << 2) | ((i & 0xCCCCCCCCu) >> 2);
    i = ((i & 0x55555555u) << 1) | ((i & 0xAAAAAAAAu) >> 1);
    return static_cast<float>(i >> 8) * (1.0f / 16777216.0f);
}

inline float Frac(float x)
{
    float f = x - std::floor(x);
    return std::min(f, 0.99999994f);
}

struct Key
{
    int32_t q[6];
    bool operator==(const Key& o) const { return std::memcmp(q, o.q, sizeof(q)) == 0; }
};

inline uint64_t KeyHash(const Key& k)
{
    auto u = [](int32_t v) { return static_cast<uint64_t>(static_cast<uint32_t>(v)); };
    return HashU(u(k.q[0]) | (u(k.q[1]) << 32), u(k.q[2]) | (u(k.q[3]) << 32), u(k.q[4]) | (u(k.q[5]) << 32));
}

struct BakeParams
{
    int rays;
    float maxDist, offset;
    bool falloff;
};

float BakeVertex(const Bvh& bvh, const BakeParams& bp, V3 pos, V3 nrm, uint64_t seed)
{
    const V3 n = Normalize(nrm);
    const V3 t = AnyPerp(n);
    const V3 bt = Cross(n, t);
    const V3 o = pos + n * bp.offset;
    const float r0 = Hash01(seed, 0xA0);
    const float r1 = Hash01(seed, 0xA1);
    const float invN = 1.0f / static_cast<float>(bp.rays);
    const float invD2 = 1.0f / (bp.maxDist * bp.maxDist);
    float occ = 0.0f;
    for (int i = 0; i < bp.rays; ++i)
    {
        const float u = Frac((static_cast<float>(i) + 0.5f) * invN + r0);
        const float v = Frac(RadicalInverse2(static_cast<uint32_t>(i)) + r1);
        const float r = std::sqrt(u);
        const float phi = 2.0f * kPi * v;
        const float x = r * std::cos(phi), y = r * std::sin(phi), z = std::sqrt(std::max(0.0f, 1.0f - u));
        const V3 d = t * x + bt * y + n * z;
        const float th = Trace(bvh, o, d, bp.maxDist, !bp.falloff);
        if (th >= 0.0f) occ += bp.falloff ? std::max(0.0f, 1.0f - th * th * invD2) : 1.0f;
    }
    return Clamp(1.0f - occ * invN, 0.0f, 1.0f);
}

using Clock = std::chrono::steady_clock;
double Seconds(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

Bvh BuildBvh(const Mesh& mesh, bool parallel, bool omitEmitters, bool keepSourceTriangles)
{
    const size_t nv = mesh.vertices.size();
    const size_t triangleCount = mesh.indices.size() / 3;
    std::vector<Tri> raw;
    std::vector<V3> cen;
    std::vector<Box> boxes;
    std::vector<uint32_t> sourceTriangles;
    raw.reserve(triangleCount);
    cen.reserve(triangleCount);
    boxes.reserve(triangleCount);
    if (keepSourceTriangles) sourceTriangles.reserve(triangleCount);
    auto P = [&](uint32_t i) { const auto& p = mesh.vertices[i].pos; return V3{p.x, p.y, p.z}; };
    for (size_t t = 0; t < triangleCount; ++t)
    {
        uint32_t i0 = mesh.indices[3 * t], i1 = mesh.indices[3 * t + 1], i2 = mesh.indices[3 * t + 2];
        if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
        const uint32_t material = mesh.vertices[i0].material;
        if (omitEmitters && (material == MAT_BULB || material == MAT_LAMP)) continue;
        V3 a = P(i0), b = P(i1), c = P(i2);
        V3 e1 = b - a, e2 = c - a;
        V3 cr = Cross(e1, e2);
        float a2 = Dot(cr, cr);
        if (!(a2 > 1e-24f) || !std::isfinite(a2)) continue; // degenerate or non-finite
        raw.push_back({a, e1, e2});
        Box bx;
        bx.Grow(a); bx.Grow(b); bx.Grow(c);
        boxes.push_back(bx);
        cen.push_back((a + b + c) * (1.0f / 3.0f));
        if (keepSourceTriangles) sourceTriangles.push_back(static_cast<uint32_t>(t));
    }

    // ---- 2. BVH ----
    Bvh bvh;
    if (!raw.empty())
    {
        const uint32_t nt = static_cast<uint32_t>(raw.size());
        std::vector<uint32_t> idx(nt);
        for (uint32_t i = 0; i < nt; ++i) idx[i] = i;
        bvh.nodes.reserve(static_cast<size_t>(nt) * 2 / 3 + 16);
        BuildInput in{cen.data(), boxes.data(), idx.data(), parallel};
        BuildRec(in, 0, nt, 0, bvh.nodes);
        bvh.tris.resize(nt);
        for (uint32_t i = 0; i < nt; ++i) bvh.tris[i] = raw[idx[i]];
        if (keepSourceTriangles)
        {
            bvh.sourceTriangles.resize(nt);
            for (uint32_t i = 0; i < nt; ++i) bvh.sourceTriangles[i] = sourceTriangles[idx[i]];
        }
    }
    return bvh;
}

AoStats BakeImpl(Mesh& mesh, const AoSettings& s, bool falloff, size_t* uniqueOut)
{
    const auto tStart = Clock::now();
    AoStats st;
    const size_t nv = mesh.vertices.size();
    st.vertices = nv;
    st.triangles = mesh.indices.size() / 3;
    if (uniqueOut) *uniqueOut = 0;
    if (nv == 0) return st;

    unsigned threads = s.threads > 0 ? static_cast<unsigned>(s.threads) : std::thread::hardware_concurrency();
    threads = std::max(1u, threads);

    const Bvh bvh = BuildBvh(mesh, threads > 1, false, false);
    st.bvhNodes = bvh.nodes.size();
    st.bvhSeconds = Seconds(tStart, Clock::now());

    // ---- 3. dedupe (serial, vertex order => deterministic representatives) ----
    std::vector<uint32_t> group(nv, UINT32_MAX);   // vertex -> distinct key index
    std::vector<uint32_t> rep;                     // distinct key -> first vertex
    std::vector<uint64_t> repSeed;
    {
        size_t cap = 16;
        while (cap < nv * 2) cap <<= 1;
        std::vector<uint32_t> table(cap, UINT32_MAX);
        std::vector<Key> keys;
        keys.reserve(nv / 2 + 16);
        rep.reserve(nv / 2 + 16);
        repSeed.reserve(nv / 2 + 16);
        auto q = [](float v, float scale, bool& ok) {
            double x = static_cast<double>(v) * scale;
            if (!(std::fabs(x) < 2.0e9)) { ok = false; return 0; }
            return static_cast<int32_t>(std::llround(x));
        };
        for (size_t i = 0; i < nv; ++i)
        {
            const Vertex& vx = mesh.vertices[i];
            V3 n = Normalize(V3{vx.normal.x, vx.normal.y, vx.normal.z});
            bool ok = true;
            Key k{{q(vx.pos.x, 1e4f, ok), q(vx.pos.y, 1e4f, ok), q(vx.pos.z, 1e4f, ok),
                   q(n.x, 1e4f, ok), q(n.y, 1e4f, ok), q(n.z, 1e4f, ok)}};
            if (!ok) continue; // non-finite / absurd position: left as UINT32_MAX -> ao = 1
            const uint64_t h = KeyHash(k);
            size_t slot = static_cast<size_t>(h) & (cap - 1);
            for (;;)
            {
                uint32_t g = table[slot];
                if (g == UINT32_MAX)
                {
                    g = static_cast<uint32_t>(rep.size());
                    table[slot] = g;
                    keys.push_back(k);
                    rep.push_back(static_cast<uint32_t>(i));
                    repSeed.push_back(h);
                    group[i] = g;
                    break;
                }
                if (keys[g] == k) { group[i] = g; break; }
                slot = (slot + 1) & (cap - 1);
            }
        }
    }
    if (uniqueOut) *uniqueOut = rep.size();

    // ---- 4. bake distinct keys in parallel ----
    std::vector<float> result(rep.size(), 1.0f);
    if (s.rays > 0 && s.maxDistance > 0.0f && !bvh.nodes.empty() && !rep.empty())
    {
        const BakeParams bp{s.rays, s.maxDistance, std::max(0.0f, s.normalOffset), falloff};
        constexpr size_t kChunk = 256;
        const size_t nChunks = (rep.size() + kChunk - 1) / kChunk;
        std::atomic<size_t> next{0};
        auto worker = [&] {
            for (;;)
            {
                size_t c = next.fetch_add(1, std::memory_order_relaxed);
                if (c >= nChunks) return;
                size_t e = std::min(rep.size(), (c + 1) * kChunk);
                for (size_t g = c * kChunk; g < e; ++g)
                {
                    const Vertex& vx = mesh.vertices[rep[g]];
                    result[g] = BakeVertex(bvh, bp, V3{vx.pos.x, vx.pos.y, vx.pos.z},
                                           V3{vx.normal.x, vx.normal.y, vx.normal.z}, repSeed[g]);
                }
            }
        };
        const unsigned nThreads = static_cast<unsigned>(std::min<size_t>(threads, nChunks));
        std::vector<std::thread> pool;
        pool.reserve(nThreads);
        for (unsigned t = 1; t < nThreads; ++t) pool.emplace_back(worker);
        worker();
        for (auto& th : pool) th.join();
    }

    // ---- 5. scatter + stats ----
    double sum = 0.0;
    for (size_t i = 0; i < nv; ++i)
    {
        float ao = group[i] == UINT32_MAX ? 1.0f : result[group[i]];
        mesh.vertices[i].ao = ao;
        sum += ao;
    }
    st.meanAo = static_cast<float>(sum / static_cast<double>(nv));
    st.seconds = Seconds(tStart, Clock::now());
    return st;
}

} // namespace

struct MeshRayCaster::Impl
{
    Impl(const Mesh& mesh, bool omitEmitters)
        : bvh(BuildBvh(mesh, std::thread::hardware_concurrency() > 1, omitEmitters, true))
    {
    }

    Bvh bvh;
};

MeshRayCaster::MeshRayCaster(const Mesh& mesh, bool omitEmitters)
    : impl_(std::make_unique<Impl>(mesh, omitEmitters))
{
}

MeshRayCaster::~MeshRayCaster() = default;

bool MeshRayCaster::Closest(V3 origin, V3 direction, float maxDistance, MeshRayHit& hit) const
{
    return Trace<true>(impl_->bvh, origin, direction, maxDistance, false, &hit) > 0.0f;
}

bool MeshRayCaster::Occluded(V3 origin, V3 direction, float maxDistance) const
{
    return Trace(impl_->bvh, origin, direction, maxDistance, true) > 0.0f;
}

AoStats BakeAmbientVisibility(Mesh& mesh, const AoSettings& settings)
{
    return BakeImpl(mesh, settings, true, nullptr);
}

AoStats BakeAmbientVisibilityTest(Mesh& mesh, const AoSettings& settings, bool distanceFalloff,
                                  size_t* uniqueKeysOut)
{
    return BakeImpl(mesh, settings, distanceFalloff, uniqueKeysOut);
}

} // namespace sw::geo
