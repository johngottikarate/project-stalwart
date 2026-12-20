// layoutcheck.cpp - validates the semantic layout records of sw::BuildScene (SceneGeometry::layoutBoxes and
// layoutPaths) against the realism limits in data/realism_limits.cfg, using the scene's actual triangles.
//
//   layoutcheck [--cfg data/scene.cfg] [--limits data/realism_limits.cfg] [--json out.json] [--verbose]
//   layoutcheck --selftest            synthetic scene with known faults: every detector must fire exactly as expected
//   --with-selftest                   run the self-test first (compact) and count its mismatches as failures (CI form)
//   --probes tools/review/probes.cfg   add QA probe records ([probe.NAME] paths: kind, width, clear_height, points = x,y,z,...;
//                                     [probe_box.NAME]: kind, center, half, yaw) to test the current geometry before the
//                                     build tracks publish their own records; probe names start with "probe:"
//   --export scene.json               also write markers, outdoor/indoor lights and the layout records as JSON
//                                     (tools/review/captures.py reads it to place cameras)
//
// Checks (each is one row of the summary table; exit code = number of failing rows, 0 = pass):
//   box.sanity       finite centres, positive extents, known kinds
//   box.dimensions   width / depth / height / area / top / bottom ranges by kind and name ([dim.*] sections)
//   box.containment  furniture, appliances, fixtures and clearances lie inside the union of the room boxes
//   box.overlap      furniture and appliance boxes do not interpenetrate (allowed pairs in [overlap] allow)
//   box.clearance    clearance boxes (walking space, door swings, chair pull-out) contain no triangle at all
//   box.support      objects rest on an upward-facing surface, or hang on a wall / from a ceiling
//   path.sanity      at least two finite points, positive width and clear height, no zero-length segments
//   path.width       width and clear height against [path.<kind>]
//   path.envelope    the swept box (width x clear height above the sampled ground) contains no triangle
//   path.steps       ground discontinuities along the centreline: risers above step_max fail
//   path.slope       longitudinal and cross slope of the sampled ground surface
//   path.turning     vehicle paths: corner radius vs the vehicle's turning radius, and swept width at that radius
//   site.distances   normative distances between box kinds, windows and entrances ([distance])
//   site.lighting    walking routes vs the nearest outdoor light (heuristic, warnings only)
//   scene.config     scene.cfg parameters against [scene.*] ranges
//
// Box yaw follows the geometry track's Xform::RotY: local +X maps to world (cos a, 0, -sin a), local +Z to
// (sin a, 0, cos a). Output is deterministic: no timings unless --timing, BuildScene's own stdout is muted.
#include "config.h"
#include "shared/light_desc.h"
#include "interfaces.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <functional>
#include <io.h>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using sw::Config;
using sw::SceneGeometry;

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kPi = 3.14159265358979f;

// ------------------------------------------------------------------ small vector maths
struct V
{
    float x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V a) { return std::sqrt(Dot(a, a)); }
V Norm(V a)
{
    float l = Len(a);
    return l > 1e-12f ? a * (1.0f / l) : V{0, 0, 0};
}
V Min(V a, V b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
V Max(V a, V b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
float Comp(V a, int i) { return i == 0 ? a.x : (i == 1 ? a.y : a.z); }
V F3(const sw::float3& f) { return {f.x, f.y, f.z}; }
bool Finite(V a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
float HLen(V a) { return std::sqrt(a.x * a.x + a.z * a.z); }

std::string Lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string Trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}
std::vector<std::string> SplitList(const std::string& s)
{
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= s.size())
    {
        size_t q = s.find(',', p);
        if (q == std::string::npos) q = s.size();
        std::string item = Lower(Trim(s.substr(p, q - p)));
        if (!item.empty()) out.push_back(item);
        p = q + 1;
    }
    return out;
}
bool MatchAny(const std::string& lowerName, const std::vector<std::string>& patterns)
{
    for (const std::string& p : patterns)
        if (lowerName.find(p) != std::string::npos) return true;
    return false;
}
std::string Fmt(const char* fmt, ...)
{
    char buf[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    return buf;
}

const char* MaterialName(uint32_t m)
{
    static const char* names[] = {"panel",  "concrete", "sealant", "glass",    "frame",   "rust_metal", "roof",
                                  "asphalt", "bark",    "lamp",    "dirt",     "statue",  "paving",     "cloth",
                                  "plaster", "wallpaper", "tile",  "flooring", "wood",    "enamel",     "metal",
                                  "fabric", "plastic",  "glassware", "bulb",   "painted_metal", "snow", "pvc_frame", "plywood", "tread"};
    return m < sizeof(names) / sizeof(names[0]) ? names[m] : "unknown";
}

// ------------------------------------------------------------------ oriented boxes
struct Obb
{
    V c;
    V ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    V h;
    V Corner(int i) const
    {
        return c + ax[0] * ((i & 1) ? h.x : -h.x) + ax[1] * ((i & 2) ? h.y : -h.y) + ax[2] * ((i & 4) ? h.z : -h.z);
    }
    V Local(V p) const
    {
        V d = p - c;
        return {Dot(d, ax[0]), Dot(d, ax[1]), Dot(d, ax[2])};
    }
    bool Contains(V p, float tol) const
    {
        V l = Local(p);
        return std::fabs(l.x) <= h.x + tol && std::fabs(l.y) <= h.y + tol && std::fabs(l.z) <= h.z + tol;
    }
    void WorldAabb(V& lo, V& hi) const
    {
        V e{0, 0, 0};
        for (int j = 0; j < 3; ++j)
        {
            float hj = Comp(h, j);
            e.x += std::fabs(ax[j].x) * hj;
            e.y += std::fabs(ax[j].y) * hj;
            e.z += std::fabs(ax[j].z) * hj;
        }
        lo = c - e;
        hi = c + e;
    }
};

Obb FromLayout(const SceneGeometry::LayoutBox& b)
{
    Obb o;
    o.c = F3(b.center);
    o.h = F3(b.halfExtent);
    const float a = b.yawDegrees * (kPi / 180.0f);
    const float c = std::cos(a), s = std::sin(a);
    o.ax[0] = {c, 0, -s};
    o.ax[1] = {0, 1, 0};
    o.ax[2] = {s, 0, c};
    return o;
}

// Minimum penetration depth of two OBBs over the 15 SAT axes (negative = separated by that distance or more).
float ObbPenetration(const Obb& A, const Obb& B)
{
    std::vector<V> axes;
    for (int i = 0; i < 3; ++i) axes.push_back(A.ax[i]);
    for (int i = 0; i < 3; ++i) axes.push_back(B.ax[i]);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            V c = Cross(A.ax[i], B.ax[j]);
            if (Dot(c, c) > 1e-8f) axes.push_back(Norm(c));
        }
    float best = kInf;
    const V t = B.c - A.c;
    for (V L : axes)
    {
        float ra = 0, rb = 0;
        for (int k = 0; k < 3; ++k)
        {
            ra += Comp(A.h, k) * std::fabs(Dot(A.ax[k], L));
            rb += Comp(B.h, k) * std::fabs(Dot(B.ax[k], L));
        }
        best = std::min(best, ra + rb - std::fabs(Dot(t, L)));
    }
    return best;
}

// Footprint rectangle of a box on the ground plane (4 corners, counter-clockwise or clockwise).
std::array<V, 4> Footprint(const Obb& o)
{
    return {o.c + o.ax[0] * -o.h.x + o.ax[2] * -o.h.z, o.c + o.ax[0] * o.h.x + o.ax[2] * -o.h.z,
            o.c + o.ax[0] * o.h.x + o.ax[2] * o.h.z, o.c + o.ax[0] * -o.h.x + o.ax[2] * o.h.z};
}
float PointRectDistH(V p, const Obb& o)
{
    V d = p - o.c;
    float lx = d.x * o.ax[0].x + d.z * o.ax[0].z;
    float lz = d.x * o.ax[2].x + d.z * o.ax[2].z;
    float ex = std::max(0.0f, std::fabs(lx) - o.h.x), ez = std::max(0.0f, std::fabs(lz) - o.h.z);
    return std::sqrt(ex * ex + ez * ez);
}
float RectRectDistH(const Obb& a, const Obb& b)
{
    // Disjoint convex polygons: the minimum distance is reached at a vertex of one of them. Overlap gives 0.
    float d = kInf;
    for (V p : Footprint(a)) d = std::min(d, PointRectDistH(p, b));
    for (V p : Footprint(b)) d = std::min(d, PointRectDistH(p, a));
    if (PointRectDistH(a.c, b) == 0.0f || PointRectDistH(b.c, a) == 0.0f) return 0.0f;
    return d;
}

// ------------------------------------------------------------------ triangle BVH (median split, deterministic)
bool TriBoxOverlap(V h, V v0, V v1, V v2)
{
    const V e[3] = {v1 - v0, v2 - v1, v0 - v2};
    auto separated = [&](V a) {
        if (Dot(a, a) < 1e-14f) return false;
        float p0 = Dot(v0, a), p1 = Dot(v1, a), p2 = Dot(v2, a);
        float r = h.x * std::fabs(a.x) + h.y * std::fabs(a.y) + h.z * std::fabs(a.z);
        return std::min({p0, p1, p2}) > r || std::max({p0, p1, p2}) < -r;
    };
    if (separated({1, 0, 0}) || separated({0, 1, 0}) || separated({0, 0, 1})) return false;
    if (separated(Cross(e[0], e[1]))) return false;
    const V basis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const V& b : basis)
        for (const V& ed : e)
            if (separated(Cross(b, ed))) return false;
    return true;
}

class TriBvh
{
public:
    std::vector<V> a, b, c, n;            // vertices and unit geometric normal (oriented like the vertex normals)
    std::vector<uint32_t> material, flags;

    void Add(V p0, V p1, V p2, V vertexNormal, uint32_t mat, uint32_t fl)
    {
        V g = Cross(p1 - p0, p2 - p0);
        if (Dot(g, g) < 1e-16f) return;  // degenerate
        g = Norm(g);
        if (Dot(g, vertexNormal) < 0) g = g * -1.0f;
        a.push_back(p0);
        b.push_back(p1);
        c.push_back(p2);
        n.push_back(g);
        material.push_back(mat);
        flags.push_back(fl);
    }
    size_t Size() const { return a.size(); }

    void Build()
    {
        const uint32_t count = static_cast<uint32_t>(a.size());
        order_.resize(count);
        cen_.resize(count);
        lo_.resize(count);
        hi_.resize(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            order_[i] = i;
            lo_[i] = Min(Min(a[i], b[i]), c[i]);
            hi_[i] = Max(Max(a[i], b[i]), c[i]);
            cen_[i] = (lo_[i] + hi_[i]) * 0.5f;
        }
        nodes_.clear();
        nodes_.push_back({});
        struct Job { uint32_t node, first, count; };
        std::vector<Job> stack{{0, 0, count}};
        while (!stack.empty())
        {
            Job j = stack.back();
            stack.pop_back();
            Node& nd = nodes_[j.node];
            V blo{kInf, kInf, kInf}, bhi{-kInf, -kInf, -kInf}, clo = blo, chi = bhi;
            for (uint32_t k = j.first; k < j.first + j.count; ++k)
            {
                uint32_t t = order_[k];
                blo = Min(blo, lo_[t]);
                bhi = Max(bhi, hi_[t]);
                clo = Min(clo, cen_[t]);
                chi = Max(chi, cen_[t]);
            }
            nd.lo = blo;
            nd.hi = bhi;
            if (j.count <= 4)
            {
                nd.first = j.first;
                nd.count = j.count;
                continue;
            }
            V ext = chi - clo;
            int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
            uint32_t mid = j.first + j.count / 2;
            std::nth_element(order_.begin() + j.first, order_.begin() + mid, order_.begin() + j.first + j.count,
                             [&](uint32_t p, uint32_t q) {
                                 float cp = Comp(cen_[p], axis), cq = Comp(cen_[q], axis);
                                 return cp < cq || (cp == cq && p < q);
                             });
            uint32_t left = static_cast<uint32_t>(nodes_.size());
            nodes_[j.node].left = left;
            nodes_[j.node].count = 0;
            nodes_.push_back({});
            nodes_.push_back({});
            stack.push_back({left + 1, mid, j.first + j.count - mid});
            stack.push_back({left, j.first, mid - j.first});
        }
    }

    // Closest hit along o + t d (d unit), t in (0, tmax]; filter(tri) selects candidate triangles.
    bool Ray(V o, V d, float tmax, const std::function<bool(uint32_t)>& filter, float& tHit, uint32_t& triHit) const
    {
        if (nodes_.empty()) return false;
        V inv{1.0f / (std::fabs(d.x) > 1e-12f ? d.x : 1e-12f), 1.0f / (std::fabs(d.y) > 1e-12f ? d.y : 1e-12f),
              1.0f / (std::fabs(d.z) > 1e-12f ? d.z : 1e-12f)};
        float best = tmax;
        bool hit = false;
        std::vector<uint32_t> stack{0};
        while (!stack.empty())
        {
            const Node& nd = nodes_[stack.back()];
            stack.pop_back();
            float t0 = 0, t1 = best;
            bool miss = false;
            for (int k = 0; k < 3 && !miss; ++k)
            {
                float ta = (Comp(nd.lo, k) - Comp(o, k)) * Comp(inv, k);
                float tb = (Comp(nd.hi, k) - Comp(o, k)) * Comp(inv, k);
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta);
                t1 = std::min(t1, tb);
                miss = t0 > t1;
            }
            if (miss) continue;
            if (nd.count)
            {
                for (uint32_t k = nd.first; k < nd.first + nd.count; ++k)
                {
                    uint32_t t = order_[k];
                    if (filter && !filter(t)) continue;
                    // Moller-Trumbore, two-sided
                    V e1 = b[t] - a[t], e2 = c[t] - a[t];
                    V p = Cross(d, e2);
                    float det = Dot(e1, p);
                    if (std::fabs(det) < 1e-12f) continue;
                    float id = 1.0f / det;
                    V s = o - a[t];
                    float u = Dot(s, p) * id;
                    if (u < 0 || u > 1) continue;
                    V q = Cross(s, e1);
                    float v = Dot(d, q) * id;
                    if (v < 0 || u + v > 1) continue;
                    float tt = Dot(e2, q) * id;
                    if (tt > 1e-6f && tt <= best)
                    {
                        best = tt;
                        triHit = t;
                        hit = true;
                    }
                }
            }
            else
            {
                stack.push_back(nd.left);
                stack.push_back(nd.left + 1);
            }
        }
        if (hit) tHit = best;
        return hit;
    }

    // Triangles overlapping the box (counted up to maxCount); the first few are stored in sample.
    size_t Overlap(const Obb& box, size_t maxCount, std::vector<uint32_t>* sample) const
    {
        if (nodes_.empty()) return 0;
        V lo, hi;
        box.WorldAabb(lo, hi);
        size_t found = 0;
        std::vector<uint32_t> stack{0};
        while (!stack.empty() && found < maxCount)
        {
            const Node& nd = nodes_[stack.back()];
            stack.pop_back();
            if (nd.lo.x > hi.x || nd.hi.x < lo.x || nd.lo.y > hi.y || nd.hi.y < lo.y || nd.lo.z > hi.z ||
                nd.hi.z < lo.z)
                continue;
            if (!nd.count)
            {
                stack.push_back(nd.left);
                stack.push_back(nd.left + 1);
                continue;
            }
            for (uint32_t k = nd.first; k < nd.first + nd.count && found < maxCount; ++k)
            {
                uint32_t t = order_[k];
                if (lo_[t].x > hi.x || hi_[t].x < lo.x || lo_[t].y > hi.y || hi_[t].y < lo.y || lo_[t].z > hi.z ||
                    hi_[t].z < lo.z)
                    continue;
                if (TriBoxOverlap(box.h, box.Local(a[t]), box.Local(b[t]), box.Local(c[t])))
                {
                    ++found;
                    if (sample && sample->size() < 64) sample->push_back(t);
                }
            }
        }
        return found;
    }

private:
    struct Node
    {
        V lo, hi;
        uint32_t left = 0, first = 0, count = 0;
    };
    std::vector<Node> nodes_;
    std::vector<uint32_t> order_;
    std::vector<V> cen_, lo_, hi_;
};

// ------------------------------------------------------------------ report
struct CheckRow
{
    std::string name;
    int items = 0, fails = 0, warns = 0;
    std::string note;
};

class Report
{
public:
    bool verbose = false;
    explicit Report(const std::vector<std::string>& order)
    {
        for (const std::string& n : order) rows_.push_back({n});
    }
    CheckRow& Row(const std::string& name)
    {
        for (CheckRow& r : rows_)
            if (r.name == name) return r;
        rows_.push_back({name});
        return rows_.back();
    }
    void Item(const std::string& check, int n = 1) { Row(check).items += n; }
    void Fail(const std::string& check, const std::string& msg) { ++Row(check).fails; Line("FAIL", check, msg); }
    void Warn(const std::string& check, const std::string& msg) { ++Row(check).warns; Line("warn", check, msg); }
    void Info(const std::string& check, const std::string& msg) { Line("info", check, msg); }
    void Note(const std::string& check, const std::string& note) { Row(check).note = note; }

    int FailingRows() const
    {
        int n = 0;
        for (const CheckRow& r : rows_) n += r.fails > 0 ? 1 : 0;
        return n;
    }
    const std::vector<CheckRow>& Rows() const { return rows_; }

    void PrintDetails() const
    {
        for (const auto& [check, lines] : lines_)
        {
            size_t shown = 0;
            for (const std::string& l : lines)
            {
                if (!verbose && shown >= 40)
                {
                    std::printf("  ... %zu more [%s] lines (use --verbose)\n", lines.size() - shown, check.c_str());
                    break;
                }
                std::printf("%s\n", l.c_str());
                ++shown;
            }
        }
    }
    void PrintSummary() const
    {
        std::printf("\n%-16s %6s %6s %6s  %-6s %s\n", "check", "items", "fail", "warn", "status", "note");
        std::printf("%-16s %6s %6s %6s  %-6s %s\n", "----------------", "-----", "----", "----", "------", "----");
        for (const CheckRow& r : rows_)
        {
            const char* status = r.fails ? "FAIL" : (r.items == 0 ? "skip" : (r.warns ? "warn" : "ok"));
            std::printf("%-16s %6d %6d %6d  %-6s %s\n", r.name.c_str(), r.items, r.fails, r.warns, status,
                        r.note.c_str());
        }
    }
    bool WriteJson(const std::string& path, size_t boxes, size_t paths) const
    {
        FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
        std::fprintf(f, "{\n  \"layoutBoxes\": %zu,\n  \"layoutPaths\": %zu,\n  \"failingChecks\": %d,\n  \"checks\": [\n",
                     boxes, paths, FailingRows());
        for (size_t i = 0; i < rows_.size(); ++i)
        {
            const CheckRow& r = rows_[i];
            std::string note;
            for (char ch : r.note) note += (ch == '"' || ch == '\\') ? '\'' : ch;
            std::fprintf(f, "    {\"name\": \"%s\", \"items\": %d, \"fails\": %d, \"warns\": %d, \"note\": \"%s\"}%s\n",
                         r.name.c_str(), r.items, r.fails, r.warns, note.c_str(), i + 1 < rows_.size() ? "," : "");
        }
        std::fprintf(f, "  ]\n}\n");
        fclose(f);
        return true;
    }

private:
    void Line(const char* level, const std::string& check, const std::string& msg)
    {
        lines_[check].push_back(Fmt("%s [%s] %s", level, check.c_str(), msg.c_str()));
    }
    std::vector<CheckRow> rows_;
    std::map<std::string, std::vector<std::string>> lines_;
};

// ------------------------------------------------------------------ limits
struct Range
{
    float lo = -kInf, hi = kInf;
    bool set = false;
    bool Contains(float v) const { return v >= lo && v <= hi; }
    std::string Text() const
    {
        if (!set) return "-";
        if (hi == kInf) return Fmt(">= %.3g", lo);
        if (lo == -kInf) return Fmt("<= %.3g", hi);
        return Fmt("%.3g..%.3g", lo, hi);
    }
};
Range ReadRange(const Config& c, const std::string& s, const std::string& k)
{
    Range r;
    std::vector<float> l = c.List(s, k);
    if (l.empty()) return r;
    r.set = true;
    r.lo = l[0];
    if (l.size() >= 2) r.hi = l[1];
    return r;
}

struct PathLimits
{
    bool known = false;
    float widthMin = 0, clearHeightMin = 0, slopeMax = kInf, crossSlopeMax = kInf, stepMax = kInf, stepWarn = kInf;
    float groundLift = 0.1f, minRadius = 0, vehicleWidth = 0, wheelbase = 0, margin = 0, cuspAngle = 150;
};
PathLimits ReadPathLimits(const Config& L, const std::string& kind)
{
    PathLimits p;
    const std::string s = "path." + kind;
    if (L.Keys(s).empty()) return p;
    p.known = true;
    p.widthMin = L.Num(s, "width_min", 0);
    p.clearHeightMin = L.Num(s, "clear_height_min", 0);
    p.slopeMax = L.Num(s, "slope_max", kInf);
    p.crossSlopeMax = L.Num(s, "cross_slope_max", kInf);
    p.stepMax = L.Num(s, "step_max", kInf);
    p.stepWarn = L.Num(s, "step_warn", p.stepMax);
    p.groundLift = L.Num(s, "ground_lift", 0.1f);
    p.minRadius = L.Num(s, "min_radius", 0);
    p.vehicleWidth = L.Num(s, "vehicle_width", 0);
    p.wheelbase = L.Num(s, "wheelbase", 0);
    p.margin = L.Num(s, "margin", 0);
    p.cuspAngle = L.Num(s, "cusp_angle", 150);
    return p;
}

// ------------------------------------------------------------------ checker
class Checker
{
public:
    Checker(const SceneGeometry& scene, const Config& limits, Report& rep) : s_(scene), L_(limits), r_(rep) {}

    void BuildBvh()
    {
        const auto& vs = s_.mesh.vertices;
        auto addList = [&](const std::vector<uint32_t>& idx) {
            for (size_t t = 0; t + 2 < idx.size(); t += 3)
            {
                const sw::Vertex& v0 = vs[idx[t]];
                bvh_.Add(F3(v0.pos), F3(vs[idx[t + 1]].pos), F3(vs[idx[t + 2]].pos), F3(v0.normal), v0.material,
                         v0.flags);
            }
        };
        addList(s_.mesh.indices);
        addList(s_.transparentIndices);
        bvh_.Build();
    }
    size_t Triangles() const { return bvh_.Size(); }

    void Run()
    {
        tolContact_ = L_.Num("tolerance", "contact", 0.01f);
        tolContain_ = L_.Num("tolerance", "containment", 0.02f);
        supportGap_ = L_.Num("tolerance", "support_gap", 0.03f);
        clearShrinkH_ = L_.Num("tolerance", "clearance_shrink_h", 0.02f);
        clearShrinkV_ = L_.Num("tolerance", "clearance_shrink_v", 0.01f);
        clearFloorLift_ = L_.Num("tolerance", "clearance_floor_lift", 0.03f);
        pathShrinkH_ = L_.Num("tolerance", "path_shrink_h", 0.05f);

        for (const auto& b : s_.layoutBoxes) obbs_.push_back(FromLayout(b));
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
            if (s_.layoutBoxes[i].kind == "room") rooms_.push_back(i);
        hostRoom_.assign(s_.layoutBoxes.size(), -1);
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            if (s_.layoutBoxes[i].kind == "room") continue;
            float bestDepth = -kInf;
            for (size_t r : rooms_)
                if (obbs_[r].Contains(obbs_[i].c, tolContain_))
                {
                    // Prefer the smallest containing room (nested alcoves).
                    float vol = obbs_[r].h.x * obbs_[r].h.y * obbs_[r].h.z;
                    if (-vol > bestDepth) { bestDepth = -vol; hostRoom_[i] = static_cast<int>(r); }
                }
            // Objects set in a wall opening (a window board in the reveal) have their centre just outside every
            // room: fall back to a room whose box, grown by 0.5 m, contains the centre.
            for (size_t r : rooms_)
                if (hostRoom_[i] < 0 && obbs_[r].Contains(obbs_[i].c, 0.5f)) hostRoom_[i] = static_cast<int>(r);
        }

        BoxSanity();
        BoxDimensions();
        BoxContainment();
        BoxOverlap();
        BoxClearance();
        BoxSupport();
        Paths();
        SiteDistances();
        SiteLighting();
    }

    // scene.cfg parameters against [scene.*] ranges in the limits file.
    static void SceneConfig(const Config& scene, const Config& L, Report& r)
    {
        for (const std::string& sec : L.SectionsWithPrefix("scene."))
        {
            const std::string section = L.Str(sec, "section"), key = L.Str(sec, "key");
            const int index = L.Int(sec, "index", 0);
            const Range range = ReadRange(L, sec, "range");
            if (!scene.Has(section, key))
            {
                r.Warn("scene.config", Fmt("%s: [%s] %s is not set in scene.cfg", sec.c_str(), section.c_str(), key.c_str()));
                continue;
            }
            std::vector<float> l = scene.List(section, key);
            if (index < 0 || static_cast<size_t>(index) >= l.size())
            {
                r.Warn("scene.config", Fmt("%s: [%s] %s has no element %d", sec.c_str(), section.c_str(), key.c_str(), index));
                continue;
            }
            r.Item("scene.config");
            const float v = l[static_cast<size_t>(index)];
            const std::string msg = Fmt("%s: [%s] %s = %.3f (limit %s) %s", sec.c_str(), section.c_str(), key.c_str(), v,
                                        range.Text().c_str(), L.Str(sec, "why").c_str());
            if (!range.Contains(v)) (L.Int(sec, "warn_only", 0) ? r.Warn("scene.config", msg) : r.Fail("scene.config", msg));
            else r.Info("scene.config", msg);
        }
    }

private:
    // ---- helpers
    std::string BoxLabel(size_t i) const
    {
        const auto& b = s_.layoutBoxes[i];
        V c = obbs_[i].c;
        return Fmt("%s '%s' at (%.2f, %.2f, %.2f)", b.kind.c_str(), b.name.c_str(), c.x, c.y, c.z);
    }
    float FloorY(size_t i) const
    {
        return hostRoom_[i] >= 0 ? obbs_[static_cast<size_t>(hostRoom_[i])].c.y - obbs_[static_cast<size_t>(hostRoom_[i])].h.y
                                 : std::numeric_limits<float>::quiet_NaN();
    }
    static bool IsObject(const std::string& k) { return k == "furniture" || k == "appliance" || k == "fixture"; }
    std::string MaterialSummary(const std::vector<uint32_t>& tris) const
    {
        std::map<std::string, int> m;
        for (uint32_t t : tris) ++m[MaterialName(bvh_.material[t])];
        std::string out;
        for (const auto& [k, v] : m) out += (out.empty() ? "" : ", ") + k + " x" + std::to_string(v);
        return out;
    }
    // Ground height under (x, z), searching down from yRef + 1.2 m; upward-facing surfaces only.
    // Ground height under (x, z): the first walkable (n.y > 0.35) surface below yRef + 1.2. A steep first hit is
    // a broken edge of a walkable top (a chipped nosing, a rounded arris, a kerb's chamfer) when that top lies within
    // kEdge above it and a few cm behind it (opposite the face's horizontal normal); a foot stands on that top. A
    // steep face with no top close above it is a wall, and the ray goes on past it as before.
    bool Ground(float x, float yRef, float z, float& h) const
    {
        constexpr float kEdge = 0.05f, kBehind = 0.04f;
        float t = 0;
        uint32_t tri = 0;
        auto up = [&](uint32_t k) { return bvh_.n[k].y > 0.35f; };
        auto any = [](uint32_t) { return true; };
        const float y0 = yRef + 1.2f;
        if (bvh_.Ray({x, y0, z}, {0, -1, 0}, 3.5f, any, t, tri) && !up(tri))
        {
            const float hs = y0 - t;
            V nh{bvh_.n[tri].x, 0, bvh_.n[tri].z};
            const float l = Len(nh);
            float t2 = 0;
            uint32_t tri2 = 0;
            if (l > 1e-4f)
            {
                nh = nh * (1.0f / l);
                const V o{x - nh.x * kBehind, hs + kEdge, z - nh.z * kBehind};
                if (bvh_.Ray(o, {0, -1, 0}, kEdge + 0.01f, up, t2, tri2))
                {
                    h = o.y - t2;
                    return true;
                }
            }
        }
        if (!bvh_.Ray({x, y0, z}, {0, -1, 0}, 3.5f, up, t, tri)) return false;
        h = y0 - t;
        return true;
    }

    // ---- boxes
    void BoxSanity()
    {
        static const char* kinds[] = {"room", "furniture", "appliance", "fixture", "clearance",
                                      "parking_bay", "bin_area", "snow_store", "play_area"};
        std::map<std::string, int> counts;
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            const auto& b = s_.layoutBoxes[i];
            r_.Item("box.sanity");
            ++counts[b.kind];
            V h = obbs_[i].h;
            if (!Finite(obbs_[i].c) || !Finite(h) || !std::isfinite(b.yawDegrees))
                r_.Fail("box.sanity", BoxLabel(i) + ": non-finite centre, extent or yaw");
            else if (h.x < 0 || h.y < 0 || h.z < 0 || (h.x <= 0) + (h.y <= 0) + (h.z <= 0) >= 2)
                r_.Fail("box.sanity", BoxLabel(i) + Fmt(": degenerate half extent (%.3f, %.3f, %.3f)", h.x, h.y, h.z));
            else if (h.x <= 0 || h.y <= 0 || h.z <= 0)
                r_.Warn("box.sanity", BoxLabel(i) + Fmt(": planar box (%.3f, %.3f, %.3f); fine for a pane or sheet", h.x, h.y, h.z));
            if (std::find_if(std::begin(kinds), std::end(kinds), [&](const char* k) { return b.kind == k; }) == std::end(kinds))
                r_.Warn("box.sanity", BoxLabel(i) + ": kind is not one of the contract kinds in interfaces.h");
            if (b.name.empty()) r_.Warn("box.sanity", BoxLabel(i) + ": empty name");
        }
        std::string inv;
        for (const auto& [k, v] : counts) inv += (inv.empty() ? "" : ", ") + k + " " + std::to_string(v);
        if (!inv.empty()) r_.Info("box.sanity", "inventory: " + inv);
    }

    void BoxDimensions()
    {
        const std::vector<std::string> secs = L_.SectionsWithPrefix("dim.");
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            const auto& b = s_.layoutBoxes[i];
            const std::string lname = Lower(b.name);
            const V h = obbs_[i].h;
            const float width = 2 * std::max(h.x, h.z), depth = 2 * std::min(h.x, h.z), height = 2 * h.y;
            const float area = 4 * h.x * h.z;
            const float floorY = b.kind == "room" ? obbs_[i].c.y - h.y : FloorY(i);
            const float top = obbs_[i].c.y + h.y - floorY, bottom = obbs_[i].c.y - h.y - floorY;
            for (const std::string& sec : secs)
            {
                const std::vector<std::string> kinds = SplitList(L_.Str(sec, "kind", "*"));
                if (std::find(kinds.begin(), kinds.end(), "*") == kinds.end() &&
                    std::find(kinds.begin(), kinds.end(), Lower(b.kind)) == kinds.end())
                    continue;
                const std::vector<std::string> match = SplitList(L_.Str(sec, "match"));
                if (!match.empty() && !MatchAny(lname, match)) continue;
                const std::vector<std::string> exclude = SplitList(L_.Str(sec, "exclude"));
                if (MatchAny(lname, exclude)) continue;
                r_.Item("box.dimensions");
                struct Q { const char* key; float v; bool needsFloor; };
                const Q qs[] = {{"width", width, false}, {"depth", depth, false}, {"height", height, false},
                                {"area", area, false},   {"top", top, true},      {"bottom", bottom, true}};
                for (const Q& q : qs)
                {
                    Range rg = ReadRange(L_, sec, q.key);
                    if (!rg.set) continue;
                    if (q.needsFloor && b.kind != "room" && hostRoom_[i] < 0)
                    {
                        r_.Warn("box.dimensions", BoxLabel(i) + Fmt(": %s needs a host room (%s)", q.key, sec.c_str()));
                        continue;
                    }
                    if (!rg.Contains(q.v))
                    {
                        std::string msg = BoxLabel(i) + Fmt(": %s %.3f %s outside %s (%s)", q.key, q.v, std::strcmp(q.key, "area") ? "m" : "m2", rg.Text().c_str(),
                                                            sec.c_str());
                        if (L_.Int(sec, "warn_only", 0)) r_.Warn("box.dimensions", msg);
                        else r_.Fail("box.dimensions", msg);
                    }
                }
            }
        }
        if (secs.empty()) r_.Note("box.dimensions", "no [dim.*] sections in the limits file");
    }

    void BoxContainment()
    {
        if (rooms_.empty())
        {
            r_.Note("box.containment", "no room boxes yet");
            return;
        }
        // [containment] exempt: objects set into a wall opening (door frames and leaves, window boards) that
        // legitimately straddle the room's wall face. host: boxes whose volume, extruded up by host_rise, also
        // counts as room (the window reveal above a sill board, where pots and jars stand).
        const std::vector<std::string> exempt = SplitList(L_.Str("containment", "exempt"));
        const std::vector<std::string> host = SplitList(L_.Str("containment", "host"));
        const float hostRise = L_.Num("containment", "host_rise", 0.0f);
        std::vector<Obb> hosts;
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
            if (IsObject(s_.layoutBoxes[i].kind) && MatchAny(Lower(s_.layoutBoxes[i].name), host))
            {
                Obb o = obbs_[i];
                o.c = o.c + o.ax[1] * (0.5f * hostRise);
                o.h.y += 0.5f * hostRise;
                hosts.push_back(o);
            }
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            const std::string& k = s_.layoutBoxes[i].kind;
            if (!IsObject(k) && k != "clearance") continue;
            if (MatchAny(Lower(s_.layoutBoxes[i].name), exempt)) continue;
            r_.Item("box.containment");
            int outside = 0;
            V worst{};
            for (int c = 0; c < 8; ++c)
            {
                V p = obbs_[i].Corner(c);
                bool in = false;
                for (size_t rm : rooms_) in = in || obbs_[rm].Contains(p, tolContain_);
                for (const Obb& h : hosts) in = in || h.Contains(p, tolContain_);
                if (!in) { ++outside; worst = p; }
            }
            if (outside)
                r_.Fail("box.containment", BoxLabel(i) + Fmt(": %d of 8 corners outside every room, e.g. (%.2f, %.2f, %.2f)",
                                                             outside, worst.x, worst.y, worst.z));
        }
    }

    void BoxOverlap()
    {
        std::vector<std::pair<std::string, std::string>> allow;
        for (const std::string& p : SplitList(L_.Str("overlap", "allow")))
        {
            size_t plus = p.find('+');
            if (plus != std::string::npos) allow.push_back({Trim(p.substr(0, plus)), Trim(p.substr(plus + 1))});
        }
        auto allowed = [&](const std::string& a, const std::string& b) {
            for (const auto& [x, y] : allow)
                if ((a.find(x) != std::string::npos && b.find(y) != std::string::npos) ||
                    (a.find(y) != std::string::npos && b.find(x) != std::string::npos))
                    return true;
            return false;
        };
        std::vector<size_t> objs, clear;
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            const std::string& k = s_.layoutBoxes[i].kind;
            if (k == "furniture" || k == "appliance") objs.push_back(i);
            if (k == "clearance") clear.push_back(i);
        }
        for (size_t x = 0; x < objs.size(); ++x)
        {
            r_.Item("box.overlap");
            for (size_t y = x + 1; y < objs.size(); ++y)
            {
                size_t i = objs[x], j = objs[y];
                float pen = ObbPenetration(obbs_[i], obbs_[j]);
                if (pen <= tolContact_) continue;
                const std::string a = Lower(s_.layoutBoxes[i].name), b = Lower(s_.layoutBoxes[j].name);
                if (allowed(a, b)) continue;
                r_.Fail("box.overlap", Fmt("%s and %s interpenetrate by %.3f m", BoxLabel(i).c_str(), BoxLabel(j).c_str(), pen));
            }
        }
        // Clearances overlapping object boxes: reported as warnings (the triangle test below is authoritative).
        for (size_t c : clear)
            for (size_t i : objs)
            {
                float pen = ObbPenetration(obbs_[c], obbs_[i]);
                if (pen > 0.05f)
                    r_.Warn("box.overlap", Fmt("%s reaches %.3f m into %s", BoxLabel(c).c_str(), pen, BoxLabel(i).c_str()));
            }
        if (objs.empty()) r_.Note("box.overlap", "no furniture or appliance boxes yet");
    }

    void BoxClearance()
    {
        size_t n = 0;
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            if (s_.layoutBoxes[i].kind != "clearance") continue;
            ++n;
            r_.Item("box.clearance");
            Obb o = obbs_[i];
            o.h.x = std::max(0.001f, o.h.x - clearShrinkH_);
            o.h.z = std::max(0.001f, o.h.z - clearShrinkH_);
            // Lift the bottom off the floor (rugs, thresholds) and keep the top clear of the ceiling plane.
            float bottom = o.c.y - o.h.y + clearFloorLift_, top = o.c.y + o.h.y - clearShrinkV_;
            if (top <= bottom) top = bottom + 0.002f;
            o.c.y = 0.5f * (bottom + top);
            o.h.y = 0.5f * (top - bottom);
            std::vector<uint32_t> sample;
            size_t hits = bvh_.Overlap(o, 100000, &sample);
            if (hits)
            {
                V p = (bvh_.a[sample[0]] + bvh_.b[sample[0]] + bvh_.c[sample[0]]) * (1.0f / 3.0f);
                r_.Fail("box.clearance", BoxLabel(i) + Fmt(": %zu triangles inside (%s), first near (%.2f, %.2f, %.2f)", hits,
                                                           MaterialSummary(sample).c_str(), p.x, p.y, p.z));
            }
        }
        if (!n) r_.Note("box.clearance", "no clearance boxes yet");
    }

    void BoxSupport()
    {
        const std::vector<std::string> wall = SplitList(L_.Str("support", "wall"));
        const std::vector<std::string> ceiling = SplitList(L_.Str("support", "ceiling"));
        const std::vector<std::string> any = SplitList(L_.Str("support", "any"));
        const std::vector<std::string> exempt = SplitList(L_.Str("support", "exempt"));
        size_t n = 0;
        for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
        {
            const auto& b = s_.layoutBoxes[i];
            if (!IsObject(b.kind)) continue;
            const std::string lname = Lower(b.name);
            if (MatchAny(lname, exempt)) continue;
            ++n;
            r_.Item("box.support");
            const Obb& o = obbs_[i];
            const bool isAny = b.kind == "fixture" || MatchAny(lname, any);
            const bool isWall = MatchAny(lname, wall), isCeil = MatchAny(lname, ceiling);
            bool ok = false;
            std::string tried;
            if (isAny || (!isWall && !isCeil)) { ok = ok || SupportedBelow(o); tried += "floor/below "; }
            if (isAny || isWall) { ok = ok || SupportedWall(o); tried += "wall "; }
            if (isAny || isCeil) { ok = ok || SupportedAbove(o); tried += "ceiling "; }
            if (!ok) r_.Fail("box.support", BoxLabel(i) + ": no supporting surface within " + Fmt("%.0f mm", supportGap_ * 1000) +
                                                " (tried " + Trim(tried) + "; " + NearestBelow(o) + ")");
        }
        if (!n) r_.Note("box.support", "no furniture, appliance or fixture boxes yet");
    }
    // Diagnostic for a failed support check: distance from the box bottom's centre down to the first
    // upward-facing surface within 1 m.
    std::string NearestBelow(const Obb& o) const
    {
        auto up = [&](uint32_t k) { return bvh_.n[k].y > 0.7f; };
        V p = o.c + o.ax[1] * (-o.h.y + 0.01f);
        float t = 0;
        uint32_t tri = 0;
        if (!bvh_.Ray(p, {0, -1, 0}, 1.01f, up, t, tri)) return "nothing below within 1 m of the bottom centre";
        return Fmt("bottom centre is %.0f mm above %s", (t - 0.01f) * 1000, MaterialSummary({tri}).c_str());
    }
    bool SupportedBelow(const Obb& o) const
    {
        // Five rays from 10 mm above the box bottom (centre and corners inset 15 %) must find an upward-facing
        // surface within support_gap below the bottom; 3 of 5 suffice (legs, plinths, uneven floors).
        auto up = [&](uint32_t k) { return bvh_.n[k].y > 0.7f; };
        int hits = 0;
        const float sx[5] = {0, -0.85f, 0.85f, -0.85f, 0.85f}, sz[5] = {0, -0.85f, -0.85f, 0.85f, 0.85f};
        for (int k = 0; k < 5; ++k)
        {
            V p = o.c + o.ax[0] * (sx[k] * o.h.x) + o.ax[2] * (sz[k] * o.h.z) + o.ax[1] * (-o.h.y + 0.01f);
            float t = 0;
            uint32_t tri = 0;
            if (bvh_.Ray(p, {0, -1, 0}, 0.01f + supportGap_, up, t, tri)) ++hits;
        }
        return hits >= 3;
    }
    bool SupportedWall(const Obb& o) const
    {
        // Any vertical side whose outward rays (3 heights) meet a facing wall within support_gap.
        for (int axis : {0, 2})
            for (float sign : {-1.0f, 1.0f})
            {
                V dir = o.ax[axis] * sign;
                float he = axis == 0 ? o.h.x : o.h.z;
                auto facing = [&](uint32_t k) { return Dot(bvh_.n[k], dir) < -0.7f; };
                int hits = 0;
                for (float fy : {-0.6f, 0.0f, 0.6f})
                {
                    V p = o.c + dir * (he - 0.01f) + o.ax[1] * (fy * o.h.y);
                    float t = 0;
                    uint32_t tri = 0;
                    if (bvh_.Ray(p, dir, 0.01f + supportGap_, facing, t, tri)) ++hits;
                }
                if (hits >= 2) return true;
            }
        return false;
    }
    bool SupportedAbove(const Obb& o) const
    {
        auto down = [&](uint32_t k) { return bvh_.n[k].y < -0.7f; };
        float t = 0;
        uint32_t tri = 0;
        V p = o.c + o.ax[1] * (o.h.y - 0.01f);
        return bvh_.Ray(p, {0, 1, 0}, 0.01f + supportGap_, down, t, tri);
    }

    // ---- paths
    struct Sample { float s; V p; float g; bool ground; };

    std::vector<Sample> Profile(const SceneGeometry::LayoutPath& path, float step) const
    {
        std::vector<Sample> out;
        float s0 = 0;
        for (size_t i = 0; i + 1 < path.points.size(); ++i)
        {
            V a = F3(path.points[i]), b = F3(path.points[i + 1]);
            float len = HLen(b - a);
            int n = std::max(1, static_cast<int>(std::ceil(len / step)));
            for (int k = (i == 0 ? 0 : 1); k <= n; ++k)
            {
                float f = static_cast<float>(k) / static_cast<float>(n);
                V p = a + (b - a) * f;
                Sample sm{s0 + len * f, p, p.y, false};
                sm.ground = Ground(p.x, p.y, p.z, sm.g);
                if (!sm.ground) sm.g = p.y;
                out.push_back(sm);
            }
            s0 += len;
        }
        return out;
    }

    void Paths()
    {
        if (s_.layoutPaths.empty())
        {
            for (const char* c : {"path.sanity", "path.width", "path.envelope", "path.steps", "path.slope", "path.turning"})
                r_.Note(c, "no layout paths yet");
            return;
        }
        std::map<std::string, int> counts;
        for (const auto& path : s_.layoutPaths) ++counts[path.kind];
        std::string inv;
        for (const auto& [k, v] : counts) inv += (inv.empty() ? "" : ", ") + k + " " + std::to_string(v);
        r_.Info("path.sanity", "inventory: " + inv);

        for (const auto& path : s_.layoutPaths)
        {
            const std::string label = Fmt("%s path '%s'", path.kind.c_str(), path.name.c_str());
            r_.Item("path.sanity");
            const PathLimits lim = ReadPathLimits(L_, path.kind);
            bool sane = path.points.size() >= 2 && path.width > 0 && path.clearHeight > 0;
            for (const auto& p : path.points) sane = sane && Finite(F3(p));
            if (!sane)
            {
                r_.Fail("path.sanity", label + Fmt(": needs >= 2 finite points, width > 0 and clearHeight > 0 (%zu points, "
                                                   "width %.2f, clear %.2f)", path.points.size(), path.width, path.clearHeight));
                continue;
            }
            if (!lim.known)
            {
                r_.Fail("path.sanity", label + ": no [path." + path.kind + "] section in the limits file");
                continue;
            }
            float total = 0;
            for (size_t i = 0; i + 1 < path.points.size(); ++i)
            {
                float l = HLen(F3(path.points[i + 1]) - F3(path.points[i]));
                total += l;
                if (l < 0.01f) r_.Warn("path.sanity", label + Fmt(": segment %zu is shorter than 1 cm", i));
            }
            r_.Info("path.sanity", label + Fmt(": %zu points, %.1f m, width %.2f m, clear height %.2f m", path.points.size(),
                                               total, path.width, path.clearHeight));

            r_.Item("path.width");
            if (path.width < lim.widthMin)
                r_.Fail("path.width", label + Fmt(": width %.2f m < %.2f m", path.width, lim.widthMin));
            if (path.clearHeight < lim.clearHeightMin)
                r_.Fail("path.width", label + Fmt(": clear height %.2f m < %.2f m", path.clearHeight, lim.clearHeightMin));

            const std::vector<Sample> fine = Profile(path, 0.05f);
            PathSteps(label, lim, fine);
            PathSlope(label, path, lim, fine);
            PathEnvelope(label, path, lim, fine);
            if (path.kind == "car" || path.kind == "refuse_truck" || path.kind == "fire_access" || lim.minRadius > 0)
                PathTurning(label, path, lim);
        }
    }

    void PathSteps(const std::string& label, const PathLimits& lim, const std::vector<Sample>& fine)
    {
        r_.Item("path.steps");
        int noGround = 0;
        for (const Sample& sm : fine) noGround += sm.ground ? 0 : 1;
        if (noGround) r_.Warn("path.steps", label + Fmt(": %d of %zu centreline samples found no ground below", noGround, fine.size()));
        // A riser is a run of consecutive 5 cm samples each rising (or falling) more than 3 cm.
        size_t k = 1;
        std::vector<std::string> risers;
        while (k < fine.size())
        {
            float d = fine[k].g - fine[k - 1].g;
            if (std::fabs(d) <= 0.03f) { ++k; continue; }
            float sign = d > 0 ? 1.0f : -1.0f, rise = 0, s = fine[k].s;
            while (k < fine.size() && (fine[k].g - fine[k - 1].g) * sign > 0.03f)
            {
                rise += std::fabs(fine[k].g - fine[k - 1].g);
                ++k;
            }
            risers.push_back(Fmt("%.0f mm @%.1f m", rise * 1000 * sign, s));
            const V p = fine[k - 1].p;
            if (rise > lim.stepMax)
                r_.Fail("path.steps", label + Fmt(": step of %.3f m at s = %.2f m (%.2f, %.2f, %.2f) > %.3f m", rise, s, p.x,
                                                  fine[k - 1].g, p.z, lim.stepMax));
            else if (rise > lim.stepWarn)
                r_.Warn("path.steps", label + Fmt(": step of %.3f m at s = %.2f m > recommended %.3f m", rise, s, lim.stepWarn));
        }
        if (!risers.empty())
        {
            std::string all;
            for (size_t i = 0; i < risers.size() && i < 24; ++i) all += (i ? ", " : "") + risers[i];
            r_.Info("path.steps", label + Fmt(": %zu ground discontinuities: ", risers.size()) + all);
        }
    }

    void PathSlope(const std::string& label, const SceneGeometry::LayoutPath& path, const PathLimits& lim,
                   const std::vector<Sample>& fine)
    {
        r_.Item("path.slope");
        // Longitudinal: 1 m windows that contain no riser.
        float worst = 0, worstS = 0;
        for (size_t i = 0; i < fine.size(); ++i)
        {
            size_t j = i;
            bool step = false;
            while (j + 1 < fine.size() && fine[j + 1].s - fine[i].s <= 1.0f + 1e-4f)
            {
                step = step || std::fabs(fine[j + 1].g - fine[j].g) > 0.03f;
                ++j;
            }
            float ds = fine[j].s - fine[i].s;
            if (step || ds < 0.9f) continue;
            float sl = std::fabs(fine[j].g - fine[i].g) / ds;
            if (sl > worst) { worst = sl; worstS = fine[i].s; }
        }
        // Cross slope: every metre, ground at +-0.4 width either side of the centreline.
        float worstX = 0, worstXS = 0;
        int edges = 0;
        float nextS = 0;
        for (size_t i = 1; i < fine.size(); ++i)
        {
            if (fine[i].s < nextS) continue;
            nextS = fine[i].s + 1.0f;
            V dir = fine[i].p - fine[i - 1].p;
            dir.y = 0;
            dir = Norm(dir);
            V side{dir.z, 0, -dir.x};
            float off = 0.4f * path.width, gl = 0, gr = 0;
            V pl = fine[i].p + side * off, pr = fine[i].p - side * off;
            if (!Ground(pl.x, fine[i].g, pl.z, gl) || !Ground(pr.x, fine[i].g, pr.z, gr)) continue;
            if (std::fabs(gl - fine[i].g) > 0.04f + 0.1f * off || std::fabs(gr - fine[i].g) > 0.04f + 0.1f * off)
            {
                ++edges;  // a curb, step or object edge inside the path width
                continue;
            }
            float cs = std::fabs(gl - gr) / (2 * off);
            if (cs > worstX) { worstX = cs; worstXS = fine[i].s; }
        }
        r_.Info("path.slope", label + Fmt(": max longitudinal %.1f %% at s = %.1f m, max cross %.1f %% at s = %.1f m, "
                                          "%d cross sections with an edge inside the width", worst * 100, worstS,
                                          worstX * 100, worstXS, edges));
        if (worst > lim.slopeMax)
            r_.Fail("path.slope", label + Fmt(": longitudinal slope %.1f %% at s = %.1f m > %.1f %%", worst * 100, worstS,
                                              lim.slopeMax * 100));
        if (worstX > lim.crossSlopeMax)
            r_.Fail("path.slope", label + Fmt(": cross slope %.1f %% at s = %.1f m > %.1f %%", worstX * 100, worstXS,
                                              lim.crossSlopeMax * 100));
        if (edges) r_.Warn("path.slope", label + Fmt(": %d cross sections have a curb/step/object edge inside the path width", edges));
    }

    void PathEnvelope(const std::string& label, const SceneGeometry::LayoutPath& path, const PathLimits& lim,
                      const std::vector<Sample>& fine)
    {
        r_.Item("path.envelope");
        // 0.25 m pieces (up to 5 fine samples); box from ground + lift up to ground + clearHeight. A piece ends at a
        // ground step (> 3 cm between fine samples), and the step itself gets a level box at the higher ground: a box
        // whose bottom ran straight from one level to the next would cut the top of every step and riser in between.
        const float lift = lim.groundLift, h = path.clearHeight - lift, halfW = std::max(0.01f, 0.5f * path.width - pathShrinkH_);
        if (h <= 0.01f) return;
        size_t blocked = 0, runStart = 0;
        bool inRun = false;
        size_t runHits = 0;
        std::vector<uint32_t> runSample;
        auto flush = [&](float sEnd) {
            if (!inRun) return;
            V p = (bvh_.a[runSample[0]] + bvh_.b[runSample[0]] + bvh_.c[runSample[0]]) * (1.0f / 3.0f);
            r_.Fail("path.envelope", label + Fmt(": blocked from s = %.2f to %.2f m by %zu triangles (%s), first near (%.2f, "
                                                 "%.2f, %.2f)", fine[runStart].s, sEnd, runHits,
                                                 MaterialSummary(runSample).c_str(), p.x, p.y, p.z));
            inRun = false;
            runHits = 0;
            runSample.clear();
        };
        auto jump = [&](size_t k) { return std::fabs(fine[k + 1].g - fine[k].g) > 0.03f; };
        for (size_t i = 0, next = 0; i + 1 < fine.size(); i = next)
        {
            size_t j = i;
            while (j < i + 5 && j + 1 < fine.size() && !jump(j)) ++j;
            float ga = fine[i].g, gb = fine[j].g;
            if (j == i)
            {   // a step between samples i and i + 1: level at the higher side
                j = i + 1;
                ga = gb = std::max(fine[i].g, fine[j].g);
            }
            next = j;
            V a{fine[i].p.x, ga + lift, fine[i].p.z}, b{fine[j].p.x, gb + lift, fine[j].p.z};
            V u = b - a;
            float len = Len(u);
            if (len < 1e-4f) continue;
            u = u * (1.0f / len);
            V w = Norm(Cross(u, {0, 1, 0}));
            if (Dot(w, w) < 0.5f) continue;
            V v = Cross(w, u);
            Obb o;
            o.ax[0] = u;
            o.ax[1] = v;
            o.ax[2] = w;
            o.h = {0.5f * len, 0.5f * h, halfW};
            o.c = (a + b) * 0.5f + v * (0.5f * h);
            std::vector<uint32_t> sample;
            size_t hits = bvh_.Overlap(o, 100000, &sample);
            if (hits)
            {
                ++blocked;
                if (!inRun) { inRun = true; runStart = i; }
                runHits += hits;
                for (uint32_t t : sample)
                    if (runSample.size() < 64) runSample.push_back(t);
            }
            else flush(fine[i].s);
        }
        flush(fine.back().s);
        if (blocked == 0)
            r_.Info("path.envelope", label + Fmt(": %.2f m x %.2f m envelope clear (lift %.2f m)", path.width, path.clearHeight, lift));
    }

    void PathTurning(const std::string& label, const SceneGeometry::LayoutPath& path, const PathLimits& lim)
    {
        r_.Item("path.turning");
        float minR = kInf, minRAt = 0, s = 0;
        int cusps = 0;
        float needWorst = lim.vehicleWidth + 2 * lim.margin;
        for (size_t i = 1; i + 1 < path.points.size(); ++i)
        {
            V p0 = F3(path.points[i - 1]), p1 = F3(path.points[i]), p2 = F3(path.points[i + 1]);
            V d1 = p1 - p0, d2 = p2 - p1;
            d1.y = d2.y = 0;
            float l1 = Len(d1), l2 = Len(d2);
            s += l1;
            if (l1 < 1e-3f || l2 < 1e-3f) continue;
            float cosT = std::clamp(Dot(d1, d2) / (l1 * l2), -1.0f, 1.0f);
            float theta = std::acos(cosT) * 180.0f / kPi;
            if (theta < 0.5f) continue;
            if (theta > lim.cuspAngle) { ++cusps; continue; }  // reversal: a three-point turn
            // Largest arc tangent to both legs within half of each leg (exact for evenly sampled arcs).
            float R = 0.5f * std::min(l1, l2) / std::tan(0.5f * theta * kPi / 180.0f);
            if (R < minR) { minR = R; minRAt = s; }
            if (lim.wheelbase > 0)
            {
                float off = R > lim.wheelbase ? R - std::sqrt(R * R - lim.wheelbase * lim.wheelbase) : R;
                float need = lim.vehicleWidth + off + 2 * lim.margin;
                needWorst = std::max(needWorst, need);
                if (path.width + 1e-4f < need)
                    r_.Fail("path.turning", label + Fmt(": at s = %.1f m (R %.2f m) the swept width needs %.2f m (vehicle %.2f + "
                                                        "off-tracking %.2f + margins), path is %.2f m", s, R, need,
                                                        lim.vehicleWidth, off, path.width));
            }
        }
        if (minR < lim.minRadius)
            r_.Fail("path.turning", label + Fmt(": corner radius %.2f m at s = %.1f m < vehicle minimum %.2f m", minR, minRAt,
                                                lim.minRadius));
        r_.Info("path.turning", label + Fmt(": min corner radius %s, %d reversals, swept width needed up to %.2f m (path %.2f m)",
                                            minR == kInf ? "straight" : Fmt("%.2f m", minR).c_str(), cusps, needWorst, path.width));
    }

    // ---- site
    void SiteDistances()
    {
        // Window points: glazing of flats (not stairwells, not interiors, not cars), deduplicated on a 0.5 m grid.
        std::vector<V> windows;
        {
            std::map<std::array<int, 3>, bool> seen;
            for (size_t t = 0; t < bvh_.Size(); ++t)
            {
                if (bvh_.material[t] != MAT_GLASS || (bvh_.flags[t] & (VF_STAIRWELL | VF_INDOOR | VF_VEHICLE))) continue;
                V c = (bvh_.a[t] + bvh_.b[t] + bvh_.c[t]) * (1.0f / 3.0f);
                std::array<int, 3> key{static_cast<int>(std::floor(c.x * 2)), static_cast<int>(std::floor(c.y * 2)),
                                       static_cast<int>(std::floor(c.z * 2))};
                if (seen.emplace(key, true).second) windows.push_back(c);
            }
        }
        std::vector<V> entrances;
        for (const auto& m : s_.markers)
            if (m.name.rfind("entrance_", 0) == 0) entrances.push_back(F3(m.pos));

        int rules = 0;
        for (const std::string& key : L_.Keys("distance"))
        {
            const bool isMin = key.size() > 4 && key.compare(key.size() - 4, 4, "_min") == 0;
            const bool isMax = key.size() > 4 && key.compare(key.size() - 4, 4, "_max") == 0;
            const size_t to = key.find("_to_");
            if ((!isMin && !isMax) || to == std::string::npos) continue;
            ++rules;
            const std::string a = key.substr(0, to), b = key.substr(to + 4, key.size() - 4 - (to + 4));
            const float limit = L_.Num("distance", key, 0);
            for (size_t i = 0; i < s_.layoutBoxes.size(); ++i)
            {
                if (s_.layoutBoxes[i].kind != a) continue;
                float d = kInf;
                if (b == "window") for (V p : windows) d = std::min(d, PointRectDistH(p, obbs_[i]));
                else if (b == "entrance") for (V p : entrances) d = std::min(d, PointRectDistH(p, obbs_[i]));
                else
                    for (size_t j = 0; j < s_.layoutBoxes.size(); ++j)
                        if (j != i && s_.layoutBoxes[j].kind == b) d = std::min(d, RectRectDistH(obbs_[i], obbs_[j]));
                if (d == kInf) continue;  // nothing of kind b in the scene
                r_.Item("site.distances");
                const std::string msg = BoxLabel(i) + Fmt(": nearest %s %.1f m (%s %.1f m)", b.c_str(), d, isMin ? ">=" : "<=", limit);
                if ((isMin && d < limit) || (isMax && d > limit)) r_.Fail("site.distances", msg);
                else r_.Info("site.distances", msg);
            }
        }
        if (!rules) r_.Note("site.distances", "no [distance] rules");
        else if (r_.Row("site.distances").items == 0) r_.Note("site.distances", "no play/bin/parking/snow boxes yet");
    }

    void SiteLighting()
    {
        const float maxD = L_.Num("lighting", "walk_to_lamp_max", kInf);
        const Range height = ReadRange(L_, "lighting", "outdoor_lamp_height");
        std::vector<V> lamps;
        for (const auto& l : s_.lights)
            if (l.indoor < 0.5f) lamps.push_back(F3(l.pos));
        for (const auto& path : s_.layoutPaths)
        {
            if (path.kind != "walk" && path.kind != "accessible") continue;
            r_.Item("site.lighting");
            float worst = 0;
            V worstP{};
            for (size_t i = 0; i + 1 < path.points.size(); ++i)
            {
                V a = F3(path.points[i]), b = F3(path.points[i + 1]);
                int n = std::max(1, static_cast<int>(std::ceil(HLen(b - a))));
                for (int k = 0; k <= n; ++k)
                {
                    V p = a + (b - a) * (static_cast<float>(k) / static_cast<float>(n));
                    float d = kInf;
                    for (V l : lamps) d = std::min(d, HLen(l - p));
                    if (d > worst) { worst = d; worstP = p; }
                }
            }
            const std::string msg = Fmt("%s path '%s': farthest point from an outdoor light %.1f m at (%.1f, %.1f) (heuristic "
                                        "limit %.1f m)", path.kind.c_str(), path.name.c_str(), worst, worstP.x, worstP.z, maxD);
            if (worst > maxD) r_.Warn("site.lighting", msg);
            else r_.Info("site.lighting", msg);
        }
        if (height.set)
        {
            int n = 0;
            for (const auto& l : s_.lights)
                if (l.indoor < 0.5f && l.range >= 10.0f)
                {
                    ++n;
                    if (!height.Contains(l.pos.y))
                        r_.Warn("site.lighting", Fmt("street light at (%.1f, %.1f, %.1f) mounted at %.2f m, outside %s", l.pos.x,
                                                     l.pos.y, l.pos.z, l.pos.y, height.Text().c_str()));
                }
            r_.Info("site.lighting", Fmt("%d outdoor lights with range >= 10 m (street lamps), %zu outdoor lights in total", n, lamps.size()));
        }
        if (r_.Row("site.lighting").items == 0) r_.Note("site.lighting", "no walk/accessible paths yet");
    }

    const SceneGeometry& s_;
    const Config& L_;
    Report& r_;
    TriBvh bvh_;
    std::vector<Obb> obbs_;
    std::vector<size_t> rooms_;
    std::vector<int> hostRoom_;
    float tolContact_ = 0.01f, tolContain_ = 0.02f, supportGap_ = 0.03f, clearShrinkH_ = 0.02f, clearShrinkV_ = 0.01f;
    float clearFloorLift_ = 0.03f, pathShrinkH_ = 0.05f;
};

const std::vector<std::string> kRowOrder = {"box.sanity",    "box.dimensions", "box.containment", "box.overlap",
                                            "box.clearance", "box.support",    "path.sanity",     "path.width",
                                            "path.envelope", "path.steps",     "path.slope",      "path.turning",
                                            "site.distances", "site.lighting", "scene.config"};

// ------------------------------------------------------------------ self-test scene
void Quad(SceneGeometry& s, V a, V b, V c, V d, uint32_t mat)
{
    // a b c d clockwise seen from the front; normal = cross(b - a, c - a) direction.
    V n = Norm(Cross(b - a, c - a));
    uint32_t base = static_cast<uint32_t>(s.mesh.vertices.size());
    for (V p : {a, b, c, d})
    {
        sw::Vertex v{};
        v.pos = {p.x, p.y, p.z};
        v.normal = {n.x, n.y, n.z};
        v.material = mat;
        s.mesh.vertices.push_back(v);
    }
    for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) s.mesh.indices.push_back(base + i);
}
SceneGeometry SelfTestScene()
{
    SceneGeometry s;
    // Ground (normal up): order chosen so cross(b - a, c - a) points to +Y.
    Quad(s, {-30, 0, -30}, {-30, 0, 30}, {30, 0, 30}, {30, 0, -30}, MAT_ASPHALT);
    // Wall at x = 2 facing -X (room side).
    Quad(s, {2, 0, 5}, {2, 2.7f, 5}, {2, 2.7f, -5}, {2, 0, -5}, MAT_PLASTER);
    // A vertical pipe panel inside the room at x = 1.5 (z 0.8..1.2) that the fridge door swing runs into.
    Quad(s, {1.5f, 0, 1.2f}, {1.5f, 2, 1.2f}, {1.5f, 2, 0.8f}, {1.5f, 0, 0.8f}, MAT_METAL);
    // Block with a 0.3 m riser at x = 10 (top and front face), its arris chipped like the step at x = 20 below: the
    // chip must not hide the 30 cm kerb from path.steps.
    Quad(s, {10.025f, 0.3f, -1}, {10.025f, 0.3f, 1}, {12, 0.3f, 1}, {12, 0.3f, -1}, MAT_CONCRETE);
    Quad(s, {10, 0, -1}, {10, 0, 1}, {10, 0.22f, 1}, {10, 0.22f, -1}, MAT_CONCRETE);
    Quad(s, {10, 0.22f, -1}, {10, 0.22f, 1}, {10.025f, 0.3f, 1}, {10.025f, 0.3f, -1}, MAT_CONCRETE);
    // Two 0.15 m precast steps (risers at x = 18 and 20); the upper nosing is chipped: riser to 0.22 m, then a steep
    // face (n.y about 0.3) up to the landing at x = 20.025. The upper block is hollow and the lower one ends at x = 20,
    // so a ray that ignores the steep face falls to the ground and reads a 0.30 m step (the street porch, 2026-12-19).
    Quad(s, {18, 0.15f, -1}, {18, 0.15f, 1}, {20, 0.15f, 1}, {20, 0.15f, -1}, MAT_CONCRETE);
    Quad(s, {18, 0, -1}, {18, 0, 1}, {18, 0.15f, 1}, {18, 0.15f, -1}, MAT_CONCRETE);
    Quad(s, {20.025f, 0.3f, -1}, {20.025f, 0.3f, 1}, {22, 0.3f, 1}, {22, 0.3f, -1}, MAT_CONCRETE);
    Quad(s, {20, 0.15f, -1}, {20, 0.15f, 1}, {20, 0.22f, 1}, {20, 0.22f, -1}, MAT_CONCRETE);
    Quad(s, {20, 0.22f, -1}, {20, 0.22f, 1}, {20.025f, 0.3f, 1}, {20.025f, 0.3f, -1}, MAT_CONCRETE);
    // A beam 1.9 m over the low_beam walk (clear height 2.2 m), facing down.
    Quad(s, {-7.5f, 1.9f, -9}, {-6.5f, 1.9f, -9}, {-6.5f, 1.9f, -11}, {-7.5f, 1.9f, -11}, MAT_METAL);
    // 10 % ramp from x = -10 (y 0) to x = 0 (y 1) between z = 10 and 12.
    Quad(s, {-10, 0, 10}, {-10, 0, 12}, {0, 1, 12}, {0, 1, 10}, MAT_PAVING);
    auto box = [&](const char* name, const char* kind, V c, V h, float yaw = 0) {
        s.layoutBoxes.push_back({name, kind, {c.x, c.y, c.z}, {h.x, h.y, h.z}, yaw});
    };
    box("kitchen", "room", {0, 1.35f, 0}, {2, 1.35f, 2});
    box("table", "furniture", {-0.8f, 0.375f, -0.8f}, {0.4f, 0.375f, 0.3f});                // good
    box("chair", "furniture", {-1.1f, 0.45f, -0.35f}, {0.2f, 0.45f, 0.2f});                 // allowed overlap with table
    box("shelf_floating", "furniture", {-1, 1.5f, 1}, {0.2f, 0.2f, 0.2f});                 // FAIL support
    box("wall_cupboard", "furniture", {1.84f, 1.8f, -1.2f}, {0.15f, 0.35f, 0.3f});           // good (wall)
    box("cabinet", "furniture", {-0.5f, 0.4f, -0.8f}, {0.3f, 0.4f, 0.3f});                  // FAIL overlap with table
    box("stove", "appliance", {2.6f, 0.425f, 0}, {0.25f, 0.425f, 0.3f});                   // FAIL containment
    box("fridge_door_swing", "clearance", {1.6f, 1, 1}, {0.35f, 0.9f, 0.4f});              // FAIL clearance (pipe)
    box("walkway", "clearance", {-1, 1, 1.2f}, {0.5f, 0.9f, 0.5f}, 30);                    // good
    s.layoutPaths.push_back({"sharp_corner", "car", {{-20, 0, -20}, {0, 0, -20}, {0, 0, -17}}, 3.5f, 2.0f});  // FAIL turning
    s.layoutPaths.push_back({"porch_step", "walk", {{6, 0, 0}, {10.012f, 0.26f, 0}, {11.5f, 0.3f, 0}}, 1.2f, 2.2f}); // FAIL steps
    s.layoutPaths.push_back({"low_beam", "walk", {{-10, 0, -10}, {-4, 0, -10}}, 1.2f, 2.2f});                    // FAIL envelope
    s.layoutPaths.push_back({"chipped_step", "walk", {{16, 0, 0}, {19, 0.15f, 0}, {20.012f, 0.26f, 0}, {21.5f, 0.3f, 0}}, 1.0f, 2.1f}); // good
    s.layoutPaths.push_back({"steep_ramp", "accessible", {{-12, 0, 11}, {-0.5f, 0.95f, 11}}, 1.5f, 2.2f});    // FAIL slope
    s.layoutPaths.push_back({"open_walk", "walk", {{-25, 0, 20}, {-15, 0, 20}, {-5, 0, 25}}, 1.5f, 2.2f});    // good
    sw::PointLight lamp{};
    lamp.pos = {-15, 7, 22};
    lamp.range = 22;
    s.lights.push_back(lamp);
    return s;
}

struct Expect { const char* row; int fails; };

std::string JsonStr(const std::string& s)
{
    std::string o = "\"";
    for (char ch : s)
    {
        if (ch == '"' || ch == '\\') o += '\\';
        if (static_cast<unsigned char>(ch) >= 0x20) o += ch;
    }
    return o + "\"";
}
std::string JsonV(const sw::float3& v) { return Fmt("[%.4f, %.4f, %.4f]", v.x, v.y, v.z); }

bool ExportScene(const SceneGeometry& s, const std::string& path)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
    std::fprintf(f, "{\n  \"markers\": [\n");
    for (size_t i = 0; i < s.markers.size(); ++i)
        std::fprintf(f, "    {\"name\": %s, \"pos\": %s, \"normal\": %s}%s\n", JsonStr(s.markers[i].name).c_str(),
                     JsonV(s.markers[i].pos).c_str(), JsonV(s.markers[i].normal).c_str(), i + 1 < s.markers.size() ? "," : "");
    std::fprintf(f, "  ],\n  \"lights\": [\n");
    for (size_t i = 0; i < s.lights.size(); ++i)
    {
        const sw::PointLight& l = s.lights[i];
        std::fprintf(f, "    {\"pos\": %s, \"range\": %.3f, \"intensity\": %.3f, \"indoor\": %.0f, \"shadowSlot\": %.0f, "
                        "\"flicker\": %.0f}%s\n", JsonV(l.pos).c_str(), l.range, l.intensity, l.indoor, l.shadowSlot,
                     static_cast<double>(sw::LightFlickerChannel(l)), i + 1 < s.lights.size() ? "," : "");
    }
    std::fprintf(f, "  ],\n  \"layoutBoxes\": [\n");
    for (size_t i = 0; i < s.layoutBoxes.size(); ++i)
    {
        const auto& b = s.layoutBoxes[i];
        std::fprintf(f, "    {\"name\": %s, \"kind\": %s, \"center\": %s, \"halfExtent\": %s, \"yaw\": %.3f}%s\n",
                     JsonStr(b.name).c_str(), JsonStr(b.kind).c_str(), JsonV(b.center).c_str(), JsonV(b.halfExtent).c_str(),
                     b.yawDegrees, i + 1 < s.layoutBoxes.size() ? "," : "");
    }
    std::fprintf(f, "  ],\n  \"layoutPaths\": [\n");
    for (size_t i = 0; i < s.layoutPaths.size(); ++i)
    {
        const auto& p = s.layoutPaths[i];
        std::string pts;
        for (size_t k = 0; k < p.points.size(); ++k) pts += (k ? ", " : "") + JsonV(p.points[k]);
        std::fprintf(f, "    {\"name\": %s, \"kind\": %s, \"width\": %.3f, \"clearHeight\": %.3f, \"points\": [%s]}%s\n",
                     JsonStr(p.name).c_str(), JsonStr(p.kind).c_str(), p.width, p.clearHeight, pts.c_str(),
                     i + 1 < s.layoutPaths.size() ? "," : "");
    }
    std::fprintf(f, "  ],\n  \"bounds\": [%s, %s]\n}\n", JsonV(s.boundsMin).c_str(), JsonV(s.boundsMax).c_str());
    fclose(f);
    return true;
}

fs::path FindRoot(const fs::path& start)
{
    for (fs::path p = start; !p.empty(); p = p.parent_path())
    {
        std::error_code ec;
        if (fs::exists(p / "data" / "scene.cfg", ec)) return p;
        if (p == p.root_path()) break;
    }
    return {};
}

} // namespace

// Runs the detectors on the synthetic scene and compares fail counts with the faults planted in it.
// Returns the number of mismatching rows. verbose prints every finding; otherwise only the comparison lines.
int RunSelfTest(const Config& limits, bool verbose)
{
    SceneGeometry s = SelfTestScene();
    Report rep(kRowOrder);
    rep.verbose = verbose;
    Checker ck(s, limits, rep);
    ck.BuildBvh();
    ck.Run();
    if (verbose)
    {
        rep.PrintDetails();
        rep.PrintSummary();
    }
    // path.envelope: only low_beam's beam; the steps of porch_step and chipped_step must not read as obstacles.
    const Expect expect[] = {{"box.sanity", 0},    {"box.dimensions", -1}, {"box.containment", 1}, {"box.overlap", 1},
                             {"box.clearance", 1}, {"box.support", 1},     {"path.sanity", 0},     {"path.envelope", 1},
                             {"path.steps", 1},    {"path.slope", 1},      {"path.turning", -2}};
    int bad = 0;
    for (const Expect& e : expect)
    {
        int got = rep.Row(e.row).fails;
        bool ok = e.fails >= 0 ? got == e.fails : (e.fails == -1 ? true : got >= 1);
        std::printf("selftest %-16s expected %s, got %d: %s\n", e.row,
                    e.fails >= 0 ? std::to_string(e.fails).c_str() : (e.fails == -1 ? "any" : ">= 1"), got, ok ? "ok" : "MISMATCH");
        bad += ok ? 0 : 1;
    }
    std::printf("layoutcheck selftest: %s\n", bad ? "FAILED" : "passed");
    return bad;
}

int main(int argc, char** argv)
{
    std::string cfgPath, limitsPath, jsonPath, exportPath, probePath;
    bool verbose = false, selftest = false, withSelftest = false, timing = false;
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "layoutcheck: missing value after %s\n", a.c_str()); std::exit(100); }
            return argv[++i];
        };
        if (a == "--cfg") cfgPath = next();
        else if (a == "--limits") limitsPath = next();
        else if (a == "--json") jsonPath = next();
        else if (a == "--export") exportPath = next();
        else if (a == "--probes") probePath = next();
        else if (a == "--verbose") verbose = true;
        else if (a == "--selftest") selftest = true;
        else if (a == "--with-selftest") withSelftest = true;
        else if (a == "--timing") timing = true;
        else
        {
            std::fprintf(stderr, "usage: layoutcheck [--cfg scene.cfg] [--limits realism_limits.cfg] [--json out.json] "
                                 "[--probes probes.cfg] [--export scene.json] [--verbose] [--timing] [--with-selftest] | --selftest\n");
            return 100;
        }
    }

    fs::path root = FindRoot(fs::path(argv[0]).parent_path().empty() ? fs::current_path() : fs::absolute(fs::path(argv[0])).parent_path());
    if (root.empty()) root = FindRoot(fs::current_path());
    if (limitsPath.empty())
    {
        if (root.empty()) { std::fprintf(stderr, "layoutcheck: cannot find data/realism_limits.cfg\n"); return 100; }
        limitsPath = (root / "data" / "realism_limits.cfg").string();
    }
    Config limits;
    std::string err;
    if (!limits.Load(limitsPath, &err)) { std::fprintf(stderr, "layoutcheck: %s\n", err.c_str()); return 100; }

    if (selftest) return RunSelfTest(limits, true);
    // --with-selftest (the CI form): the detectors must still catch the synthetic faults before the real scene's
    // pass means anything; their mismatches count as failing checks.
    const int selfBad = withSelftest ? RunSelfTest(limits, false) : 0;
    if (withSelftest) std::printf("\n");

    if (cfgPath.empty())
    {
        if (root.empty()) { std::fprintf(stderr, "layoutcheck: cannot find data/scene.cfg\n"); return 100; }
        cfgPath = (root / "data" / "scene.cfg").string();
    }
    Config cfg;
    if (!cfg.Load(cfgPath, &err)) { std::fprintf(stderr, "layoutcheck: %s\n", err.c_str()); return 100; }

    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    // BuildScene prints timings to stdout; mute it so this tool's output is byte-identical between runs.
    std::fflush(stdout);
    const int savedOut = _dup(_fileno(stdout));
    FILE* nul = nullptr;
    if (savedOut >= 0 && fopen_s(&nul, "NUL", "w") == 0 && nul) _dup2(_fileno(nul), _fileno(stdout));
    SceneGeometry scene = sw::BuildScene(cfg);
    std::fflush(stdout);
    if (savedOut >= 0) { _dup2(savedOut, _fileno(stdout)); _close(savedOut); }
    if (nul) fclose(nul);
    const auto t1 = Clock::now();

    std::printf("layoutcheck: %s\n  limits: %s\n", cfgPath.c_str(), limitsPath.c_str());
    std::printf("scene: %zu vertices, %zu opaque + %zu transparent triangles, %zu lights, %zu markers\n",
                scene.mesh.vertices.size(), scene.mesh.indices.size() / 3, scene.transparentIndices.size() / 3,
                scene.lights.size(), scene.markers.size());
    std::printf("layout records: %zu boxes, %zu paths\n", scene.layoutBoxes.size(), scene.layoutPaths.size());
    for (const auto& m : scene.markers)
        std::printf("marker %-18s (%.2f, %.2f, %.2f) normal (%.2f, %.2f, %.2f)\n", m.name.c_str(), m.pos.x, m.pos.y, m.pos.z,
                    m.normal.x, m.normal.y, m.normal.z);
    if (!exportPath.empty() && !ExportScene(scene, exportPath))
        std::fprintf(stderr, "layoutcheck: cannot write %s\n", exportPath.c_str());
    if (!probePath.empty())
    {
        Config probes;
        if (!probes.Load(probePath, &err)) { std::fprintf(stderr, "layoutcheck: %s\n", err.c_str()); return 100; }
        size_t np = 0, nb = 0;
        for (const std::string& sec : probes.SectionsWithPrefix("probe."))
        {
            SceneGeometry::LayoutPath path;
            path.name = "probe:" + sec.substr(6);
            path.kind = probes.Str(sec, "kind", "walk");
            path.width = probes.Num(sec, "width", 1.0f);
            path.clearHeight = probes.Num(sec, "clear_height", 2.1f);
            std::vector<float> pts = probes.List(sec, "points");
            for (size_t k = 0; k + 2 < pts.size(); k += 3) path.points.push_back({pts[k], pts[k + 1], pts[k + 2]});
            scene.layoutPaths.push_back(path);
            ++np;
        }
        for (const std::string& sec : probes.SectionsWithPrefix("probe_box."))
        {
            SceneGeometry::LayoutBox box;
            box.name = "probe:" + sec.substr(10);
            box.kind = probes.Str(sec, "kind", "clearance");
            box.center = probes.Vec3(sec, "center");
            box.halfExtent = probes.Vec3(sec, "half");
            box.yawDegrees = probes.Num(sec, "yaw", 0);
            scene.layoutBoxes.push_back(box);
            ++nb;
        }
        std::printf("probes: %zu paths and %zu boxes from %s (QA evidence, not build-track records)\n", np, nb, probePath.c_str());
    }

    Report rep(kRowOrder);
    rep.verbose = verbose;
    Checker::SceneConfig(cfg, limits, rep);
    if (scene.layoutBoxes.empty() && scene.layoutPaths.empty())
    {
        std::printf("\nNOTHING TO CHECK YET: BuildScene returned no layoutBoxes or layoutPaths. The interior and street tracks\n"
                    "fill them (interfaces.h, SceneGeometry::LayoutBox / LayoutPath); every layout row passes vacuously.\n\n");
        for (const std::string& r : kRowOrder)
            if (r.rfind("box.", 0) == 0 || r.rfind("path.", 0) == 0 || r.rfind("site.", 0) == 0)
                rep.Note(r, "no layout records yet");
    }
    else
    {
        Checker ck(scene, limits, rep);
        ck.BuildBvh();
        std::printf("BVH over %zu triangles (opaque + transparent)\n\n", ck.Triangles());
        ck.Run();
    }
    const auto t2 = Clock::now();
    rep.PrintDetails();
    rep.PrintSummary();
    if (timing)
        std::printf("\ntiming: BuildScene %.2f s, checks %.2f s\n", std::chrono::duration<double>(t1 - t0).count(),
                    std::chrono::duration<double>(t2 - t1).count());
    if (!jsonPath.empty() && !rep.WriteJson(jsonPath, scene.layoutBoxes.size(), scene.layoutPaths.size()))
        std::fprintf(stderr, "layoutcheck: cannot write %s\n", jsonPath.c_str());
    const int failing = rep.FailingRows() + selfBad;
    const bool empty = scene.layoutBoxes.empty() && scene.layoutPaths.empty();
    // The last line is what tools/run_tests.py shows: say plainly when the pass is vacuous.
    std::printf("\nlayoutcheck: %s (%d failing checks; %zu boxes, %zu paths%s%s)\n", failing ? "FAIL" : "pass", failing,
                scene.layoutBoxes.size(), scene.layoutPaths.size(), empty ? "; nothing to check yet" : "",
                withSelftest ? (selfBad ? "; selftest FAILED" : "; selftest passed") : "");
    return failing;
}
