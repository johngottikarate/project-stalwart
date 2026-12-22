// hung_cloth.cpp - see hung_cloth.h.
//
// How a piece gets its shape (references: docs/agent-reports/specular.md "Cloth shape"):
//   1. The cloth between two pegs is a few percent longer than the gap: ClothSlack.
//   2. That slack sags the top edge between the pegs and throws folds that fan down from each peg (ClothFold) and run
//      out into a slow swell at the hem (ClothSwell).
//   3. Cloth does not stretch. Each row is laid out so that its length along the folds stays the cloth's width, so the
//      pegs draw together and the sides draw in exactly as much as the folds take up.
//   4. The wind leans the whole piece: drag against weight, wet cloth less. The direction is the scene's one wind.
#include "geometry/hung_cloth.h"
#include "shared/cloth_shared.h"
#include "shared/roof_shared.h"
#include <algorithm>
#include <cmath>

namespace sw::geo {
namespace {
constexpr V3 kUpward{0, 1, 0};
constexpr float kHalf = 0.001f;   // each face stands this far off the cloth's middle

V3 Pos(const Vertex& v) { return {v.pos.x, v.pos.y, v.pos.z}; }

// The cut of a piece: which cells of the grid are cloth, and where a cell's corners lie on the cloth before it hangs.
struct Cut
{
    std::vector<float> us, vs;       // grid lines: metres across, metres along the cloth from the first hem
    std::vector<uint8_t> open;       // cells that are not cloth (between the legs, beside a sleeve)
    int lineRow = 0;                 // the row that lies on the line
    float lineV = 0;
};

std::vector<float> Steps(float a, float b, int n, float bias = 1.0f)
{
    std::vector<float> r;
    for (int i = 0; i <= n; ++i) r.push_back(a + (b - a) * std::pow(static_cast<float>(i) / static_cast<float>(n), bias));
    return r;
}

// Two slats that meet at the jaws under the line and spread above it, as a sprung wooden peg does when it holds.
void Peg(MeshBuilder& b, V3 at, V3 across, V3 front, V3 up, float seed, bool simple)
{
    b.material = MAT_CLOTH;
    b.seed = ClothSeed(CLOTH_PEG, seed);
    constexpr float hw = 0.005f, thick = 0.0065f, below = 0.020f, above = 0.046f;
    if (simple)   // across the yard the two slats are one wedge
    {
        const V3 w = across * hw, f = front * 0.006f, h = front * (0.0085f + thick), foot = at - up * below, head = at + up * above;
        for (float s : {-1.0f, 1.0f})
        {
            b.Quad(foot + f * s - w, foot + f * s + w, head + h * s + w, head + h * s - w, front * s);
            b.Quad(foot - f + w * s, foot + f + w * s, head + h + w * s, head - h + w * s, across * s);
        }
        b.Quad(head - h - w, head - h + w, head + h + w, head + h - w, up);
        return;
    }
    for (float s : {-1.0f, 1.0f})
    {
        const V3 out = front * s;
        const V3 foot = at - up * below + out * 0.0022f, head = at + up * above + out * 0.0085f;
        const V3 w = across * hw, t = out * thick;
        b.Quad(foot + t * 0.6f - w, foot + t * 0.6f + w, head + t + w, head + t - w, out);          // outer
        b.Quad(foot - w, foot + w, head + w, head - w, -out);                                       // inner
        for (float e : {-1.0f, 1.0f})
            b.Quad(foot + w * e, foot + t * 0.6f + w * e, head + t + w * e, head + w * e, across * e);
        b.Quad(head - w, head + w, head + t + w, head + t - w, up);
    }
}
} // namespace

std::vector<V3> CordPoints(V3 a, V3 b, float sag, int segments)
{
    std::vector<V3> pts;
    for (int i = 0; i <= segments; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(segments);
        pts.push_back(Lerp(a, b, t) - kUpward * (4.0f * sag * t * (1.0f - t)));
    }
    return pts;
}

LaundryCloth HangPiece(MeshBuilder& b, const std::function<V3(float)>& lineAt, float total, float s0, const HungSpec& h)
{
    auto roll = [&](uint32_t salt) { return ClHash(h.seed, 60u + salt); };
    const float w = h.w;
    Cut cut;
    int across = std::max(2, static_cast<int>(std::lround(w / h.cell)));
    if (h.cell > 0.1f && ClothPegs(w) > 1)
    {   // few columns: one on each peg and one where the cloth sags lowest between two, or the scallops are lost
        const int step = 2 * (static_cast<int>(ClothPegs(w)) - 1);
        across = std::max(1, static_cast<int>(std::lround(static_cast<float>(across) / static_cast<float>(step)))) * step;
    }
    float len = std::min(h.len, h.maxLen), back = 0.0f;   // back: what hangs behind the line on a piece thrown over it
    std::function<V3(float, float)> flat = [](float u, float v) { return V3{u, v, 0}; };   // where the cut lies when flat
    std::function<float(float, float)> depth = [](float, float) { return 0.0f; };   // sleeves and legs are tubes, off its plane
    const auto rowsFor = [&](float l) { return std::max(h.cell > 0.1f ? 2 : 3, static_cast<int>(std::lround(l / (h.cell * h.rowAspect)))); };

    const bool plain = h.cell > 0.1f;   // across the yard: fewer outline points
    if (h.kind == Washing::Shirt)
    {   // Pegged by the hem, so it hangs upside down: the yoke and collar are lowest, and the sleeves drop from the
        // armholes, limp and narrow, past the shoulders.
        const float body = std::min(len, h.maxLen - 0.10f), arm = 0.18f, armTop = body - arm;
        const float end = std::min(h.maxLen, body + (roll(0) < 0.55f ? 0.34f : 0.10f));   // long or short sleeves
        const float wide = LerpF(0.115f, 0.135f, roll(1));
        const int half = plain ? 2 : 3, hole = plain ? 2 : 4;   // columns of a sleeve, rows along the armhole
        for (int i = half; i > 0; --i) cut.us.push_back(-wide * static_cast<float>(i) / static_cast<float>(half));
        for (float u : Steps(0, w, across)) cut.us.push_back(u);
        for (int i = 1; i <= half; ++i) cut.us.push_back(w + wide * static_cast<float>(i) / static_cast<float>(half));
        const int rb = rowsFor(armTop), rs = std::max(plain ? 2 : 3, rowsFor(end - body));
        cut.vs = Steps(0, armTop, rb, 1.2f);
        for (int i = 1; i <= hole; ++i) cut.vs.push_back(armTop + arm * static_cast<float>(i) / static_cast<float>(hole));
        for (int i = 1; i <= rs; ++i) cut.vs.push_back(LerpF(body, end, static_cast<float>(i) / static_cast<float>(rs)));
        const int cols = static_cast<int>(cut.us.size()) - 1, rows = static_cast<int>(cut.vs.size()) - 1;
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < cols; ++i)
            {
                const bool sleeve = i < half || i >= cols - half;
                const float mid = std::fabs((cut.us[static_cast<size_t>(i)] + cut.us[static_cast<size_t>(i + 1)]) * 0.5f / w - 0.5f);
                cut.open.push_back(sleeve ? j < rb : (j > rb + hole || (j == rb + hole && mid > 0.20f)));   // one row of collar
            }
        const float bendL = 0.035f * (roll(2) - 0.35f), bendR = 0.035f * (roll(3) - 0.35f), cuffL = roll(7) - 0.5f, cuffR = roll(8) - 0.5f;
        // Outer and inner edge of a sleeve, metres outside the body's edge.
        auto edges = [=](float v, float& outer, float& inner) {
            const float hole01 = Clamp((v - armTop) / arm, 0.0f, 1.0f), below = std::max(0.0f, v - body) / std::max(end - body, 0.05f);
            outer = (0.022f + (0.60f * wide - 0.022f) * std::sin(0.5f * kPi * hole01)) * (1.0f - 0.22f * below);
            inner = -0.40f * wide * ClSmooth(0.0f, 0.45f, below) + 0.12f * wide * below;
        };
        flat = [=](float u, float v) {
            const float out = u < 0 ? -u : (u > w ? u - w : 0.0f);
            if (out > 0 && v < armTop) return V3{u < 0 ? 0.0f : w, v, 0};   // no cloth beside the body: lie on its edge
            const float mid = std::fabs(u / w - 0.5f) * 2.0f;
            if (out == 0 && v <= body)   // the shoulder seams slope to the neck, the lowest point of the body
                return V3{u, v + 0.045f * ClSmooth(0.0f, 1.0f, (v - armTop) / arm) * ClSmooth(0.0f, 1.0f, 1.15f - mid), 0};
            if (out == 0 && mid < 0.62f)   // the collar hangs open from the neck
                return V3{0.5f * w + (u - 0.5f * w) * 0.88f, body + 0.045f * ClSmooth(0.0f, 1.0f, 1.15f - mid) +
                          std::min(0.055f, v - body) * (1.0f - 0.55f * std::pow(std::min(1.0f, mid / 0.5f), 3.0f)), 0};   // round corners
            // The sleeve hangs from the shoulder point: its outer edge leaves the body at the armpit and slopes out to
            // the shoulder, below that it falls straight, half of it under the body.
            const bool left = u <= 0;
            const float a = out / wide, below = std::max(0.0f, v - body) / std::max(end - body, 0.05f);
            float outer = 0, inner = 0;
            edges(v, outer, inner);
            const float bend = (left ? bendL : bendR) * std::sin(2.4f * below);
            const float o = LerpF(inner, outer, a) + bend;
            const float drop = (v >= end - 1e-4f ? 0.035f * (a - 0.5f) * (left ? cuffL : cuffR) : 0.0f) + 0.012f * std::sin(kPi * a) * below;
            return V3{left ? -o : w + o, v + drop, 0};
        };
        depth = [=](float u, float v) {
            const float out = u < 0 ? -u : (u > w ? u - w : 0.0f), a = out / wide, below = Clamp((v - armTop) / (end - armTop), 0.0f, 1.0f);
            if (out == 0) return v > body ? 0.012f + 0.016f * ClSmooth(0.1f, 1.0f, 1.0f - std::fabs(u / w - 0.5f) * 3.6f) : 0.0f;   // the collar stands off, most at the nape
            float outer = 0, inner = 0;
            edges(v, outer, inner);
            return 0.20f * (outer - inner) * std::sin(kPi * a) + (u < 0 ? bendL : bendR) * 1.6f * a * below - 0.03f * below * below * (u < 0 ? cuffL : cuffR);
        };
        len = end;
    }
    else if (h.kind == Washing::Trousers)
    {   // Pegged by the waistband. Seat, thigh and leg are one curve; each leg turns and bends a little on its own.
        const float crotch = std::min(0.29f, 0.36f * len), full = len;
        const int leg = std::max(plain ? 2 : 3, across / 2);
        cut.us = Steps(0, 0.485f * w, leg);
        for (float u : Steps(0.515f * w, w, leg)) cut.us.push_back(u);
        const int top = std::max(plain ? 2 : 4, rowsFor(crotch)), rest = std::max(plain ? 3 : 5, rowsFor(len - crotch));
        cut.vs = Steps(0, crotch, top);
        for (int i = 1; i <= rest; ++i) cut.vs.push_back(LerpF(crotch, len, std::pow(static_cast<float>(i) / static_cast<float>(rest), 1.15f)));
        const int cols = static_cast<int>(cut.us.size()) - 1;
        for (int j = 0; j < top + rest; ++j)
            for (int i = 0; i < cols; ++i) cut.open.push_back(i == leg && j >= top);
        const float splay[2] = {0.050f * roll(1), 0.050f * roll(2)}, turn[2] = {1.5f * (roll(3) - 0.5f), 1.5f * (roll(4) - 0.5f)};
        const float bend[2] = {0.035f * (roll(7) - 0.5f), 0.035f * (roll(8) - 0.5f)}, drop[2] = {0.03f * roll(9), 0.03f * roll(10)};
        const float tilt[2] = {0.045f * (roll(11) - 0.5f), 0.045f * (roll(12) - 0.5f)};
        // f: 0 at the inner seam, 1 at the outer; t: 0 at the crotch, 1 at the cuff
        auto part = [=](float u, float v, int& side, float& f, float& t) {
            side = u < 0.5f * w ? 0 : 1;
            f = Clamp((std::fabs(u - 0.5f * w) - 0.015f * w) / (0.485f * w), 0.0f, 1.0f);
            t = Clamp((v - crotch) / (full - crotch), 0.0f, 1.0f);
        };
        flat = [=](float u, float v) {
            int side = 0;
            float f = 0, t = 0;
            part(u, v, side, f, t);
            const float outer = 0.5f * w * (1.0f + 0.035f * ClSmooth(0.0f, 0.75f * crotch, v) - 0.10f * ClSmooth(0.55f * crotch, 0.70f * full, v));
            const float inner = 0.015f * w + 0.055f * w * t * (1.6f - 0.6f * t);
            const float x = LerpF(inner, outer, f) + splay[side] * t * t + bend[side] * std::sin(2.6f * t);
            const float y = v + drop[side] * t + tilt[side] * (f - 0.5f) * t * t * t + 0.010f * std::sin(kPi * f) * t * t;
            return V3{0.5f * w + (side ? x : -x), y, 0};
        };
        depth = [=](float u, float v) {
            int side = 0;
            float f = 0, t = 0;
            part(u, v, side, f, t);
            const float round = 0.030f * std::sin(kPi * f) * ClSmooth(0.3f * crotch, 1.3f * crotch, v);   // the leg is a tube
            const float crease = 0.007f * std::sin(9.0f * f + 5.0f * t + 6.0f * roll(13 + static_cast<uint32_t>(side))) * ClSmooth(0.0f, 0.3f, t);
            return round + crease + (f - 0.5f) * 0.35f * w * std::sin(turn[side] * t) * t + bend[side] * 1.2f * std::sin(2.0f * t);
        };
    }
    else if (h.kind == Washing::Sock)
    {   // By the cuff. The foot hangs from a round heel and ends in a round toe.
        const int rows = plain ? 7 : 12;
        cut.us = Steps(0, w, plain ? 2 : 3);
        cut.vs = Steps(0, len, rows);
        const float dir = roll(1) < 0.5f ? -1.0f : 1.0f, turn = 0.75f + 0.45f * roll(2), full = len;
        auto angle = [=](float v) { return turn * ClSmooth(0.34f * full, 0.68f * full, v); };
        flat = [=](float u, float v) {
            V3 c{0.5f * w, 0, 0};   // walk down the middle of the sock
            for (int i = 0; i < 24; ++i)
            {
                const float a = angle(v * (static_cast<float>(i) + 0.5f) / 24.0f), step = v / 24.0f;
                c += V3{dir * std::sin(a) * step, std::cos(a) * step, 0};
            }
            const float toe = Clamp((v / full - 0.80f) / 0.20f, 0.0f, 1.0f), side = (u / w - 0.5f) * 2.0f, a = angle(v);
            float r = std::min(0.5f * w, 0.21f * full) * std::sqrt(1.0f - 0.86f * toe * toe);   // narrower than the bend is round
            const float heel = std::exp(-std::pow((v / full - 0.50f) / 0.11f, 2.0f));
            r *= side * dir < 0 ? 1.0f + 0.20f * heel : 1.0f - 0.08f * heel;   // the heel swells on the outside of the bend
            return V3{c.x + side * r * std::cos(a), c.y - dir * side * r * std::sin(a), 0};
        };
        depth = [=](float u, float v) { return 0.010f * std::sin(kPi * u / w) + 0.012f * (roll(3) - 0.5f) * v / full; };
    }
    else
    {   // sheets, towels, pillowcases: rectangles, some of them thrown over the line
        const float share = h.kind == Washing::Sheet ? 0.35f : (h.kind == Washing::Towel ? 0.30f : 0.0f);
        const float deep = roll(3) < share ? 0.55f + 0.38f * roll(4) : 0.0f;
        cut.us = Steps(0, w, across);
        if (deep > 0 && h.roomBack > 0.08f)
        {
            back = deep * len;
            const float over = 0.012f;   // the strip that lies on the line itself
            const int rb = std::max(3, rowsFor(back) - 1);
            for (int i = 0; i <= rb; ++i) cut.vs.push_back(back * static_cast<float>(i) / static_cast<float>(rb));
            cut.lineRow = rb + 1;
            cut.lineV = back + over;
            cut.vs.push_back(back + over);
            for (float v : Steps(back + 2 * over, back + 2 * over + len, rowsFor(len), 1.2f)) cut.vs.push_back(v);
        }
        else cut.vs = Steps(0, len, rowsFor(len), 1.2f);
    }

    LaundryCloth c;
    c.cols = static_cast<int>(cut.us.size()) - 1;
    c.rows = static_cast<int>(cut.vs.size()) - 1;
    if (cut.open.empty()) cut.open.assign(static_cast<size_t>(c.cols * c.rows), 0);
    c.lineRow = cut.lineRow;
    c.width = w;
    c.length = cut.vs.back();
    c.seed = h.seed;
    c.side = h.side;
    const int nc = c.cols + 1, nr = c.rows + 1;
    const size_t n = static_cast<size_t>(nc * nr);

    const bool sewn = h.kind == Washing::Shirt || h.kind == Washing::Trousers;
    const float slack = ClothSlack(h.seed) * (h.kind == Washing::Sock ? 0.3f : 1.0f);
    const uint pegs = ClothPegs(w);
    const bool over = back > 0.0f;
    const float gap = pegs > 1 ? (w - 0.03f) / static_cast<float>(pegs - 1) : w;
    // A parabola of span g and sag d is 8/3 (d/g)^2 longer than its span: the sag that takes up the slack.
    const float topSag = over ? 0.0f : std::min(gap * std::sqrt(0.375f * slack) * 0.75f, 0.07f);
    auto sagAt = [&](float u) {   // 0 at each peg; the free corners outside the pegs hang a little
        if (pegs == 1) return std::fabs(u / w - 0.5f) * 0.02f;
        const float t = (u - 0.015f) / gap;
        if (t < 0 || t > static_cast<float>(pegs - 1)) return 0.006f;
        const float f = t - std::floor(t);
        return topSag * 4.0f * f * (1.0f - f);
    };

    // Lean: drag of the wind over the weight of the cloth, 0.16 kg/m2 dry and three times that wringing wet.
    const float into = SCENE_WIND_TO_X * h.side.x + SCENE_WIND_TO_Z * h.side.z;
    const float mass = 0.16f + 0.32f * ClHash(h.seed, 7u);
    const float room = std::max(0.0f, (into > 0 ? h.roomFront : h.roomBack) - 0.03f);
    const float lean = std::min(0.6f * h.wind * h.wind * 1.2f * std::fabs(into) / (mass * 9.81f), std::min(0.45f, 0.6f * room / len)) *
                       (into > 0 ? 1.0f : -1.0f);
    const float cs = 1.0f / std::sqrt(1.0f + lean * lean), sn = lean * cs;
    const float foldRoom = Clamp(std::min(h.roomFront, h.roomBack) / 0.12f, 0.15f, 1.0f);

    // Depth of the folds, and rows laid out so that the cloth keeps its width.
    std::vector<V3> local(n);   // x: metres along the line from s0, y: metres below it, z: toward the front
    std::vector<float> below(n);
    const float grip = h.lineRadius + 0.003f;
    for (int j = 0; j < nr; ++j)
    {
        const float v = cut.vs[static_cast<size_t>(j)];
        const bool behind = over && j < cut.lineRow, onLine = over && j == cut.lineRow;
        const float down = !over ? v : (onLine ? 0.0f : std::max(0.0f, std::fabs(v - cut.lineV) - 0.012f));
        std::vector<float> z(static_cast<size_t>(nc)), y(z);
        std::vector<V3> q(static_cast<size_t>(nc));
        for (int i = 0; i < nc; ++i)
        {
            const size_t k = static_cast<size_t>(i);
            q[k] = flat(cut.us[k], over ? down : v);
            const float u = Clamp(q[k].x, 0.0f, w);
            float d = ClothFold(h.seed, w, u, down, CLOTH_FOLD_BROAD, 0.34f) + ClothSwell(h.seed, w, u, down);
            if (h.kind == Washing::Sock) d *= 0.4f;
            if (sewn) d *= 1.5f;   // two layers and seams: fuller folds than one sheet
            if (behind) d = -0.6f * d;   // the flap behind has folds of its own hand
            if (over) d *= ClSmooth(0.0f, 0.10f, down);   // thrown over the line, it lies along it
            if (over)   // never thrown quite square: one corner hangs lower, and the other flap makes up for it
                q[k].y += (u / w - 0.5f) * 0.09f * (roll(6) - 0.5f) * (behind ? -1.0f : 1.0f) * ClSmooth(0.0f, 0.10f, down);
            z[k] = (d + depth(cut.us[k], v)) * foldRoom;
            y[k] = q[k].y + sagAt(u) * (1.0f - 0.55f * ClSmooth(0.0f, 0.6f, down));
        }
        // Spread the row from its middle: each step keeps its length, so dx = sqrt(du^2 - dz^2 - dy^2).
        std::vector<float> x(static_cast<size_t>(nc), 0.0f);
        const bool pressed = onLine;
        for (int i = 1; i < nc; ++i)
        {
            const size_t k = static_cast<size_t>(i);
            const float du = q[k].x - q[k - 1].x, dz = z[k] - z[k - 1], dy = sagAt(cut.us[k]) - sagAt(cut.us[k - 1]);
            const float keep = std::sqrt(std::max(du * du - dz * dz - dy * dy, 0.25f * du * du));
            x[k] = x[k - 1] + (du < 0 ? -keep : keep);
        }
        const float mid = 0.5f * (x.front() + x.back()) - (0.5f * (q.front().x + q.back().x) - 0.5f * w);
        for (int i = 0; i < nc; ++i)
        {
            const size_t k = static_cast<size_t>(i), id = static_cast<size_t>(j * nc + i);
            const float stand = onLine ? 0.0f : (behind ? -1.0f : 1.0f) * (grip + (over ? 0.05f * down : 0.0f));
            local[id] = {0.5f * w + x[k] - mid, y[k] * cs - (onLine ? h.lineRadius + 0.0015f : 0.0f), stand + (pressed ? 0.0f : z[k]) + y[k] * sn};
            below[id] = down;
        }
    }
    // Along the line: the piece keeps its middle, and its columns follow the line's own sag at the top.
    auto world = [&](const V3& q) {
        const V3 on = lineAt(Clamp(s0 + q.x, 0.0f, total)), a = lineAt(Clamp(s0, 0.0f, total)), e = lineAt(Clamp(s0 + w, 0.0f, total));
        V3 along = e - a;
        along.y = 0;
        along = Normalize(along);
        const float past = s0 + q.x - Clamp(s0 + q.x, 0.0f, total);
        return on + along * past - kUpward * q.y + h.side * q.z;
    };
    for (const V3& q : local) c.rest.push_back(world(q));
    for (int i = 0; i < nc; ++i)
    {
        const V3& q = local[static_cast<size_t>(cut.lineRow * nc + i)];
        c.lineT.push_back(Clamp((s0 + q.x) / total, 0.0f, 1.0f));
        bool held = i == 0 || i == c.cols || over || pegs == 1;
        for (uint k = 0; k < pegs; ++k)
        {
            int best = 0;
            for (int col = 1; col < nc; ++col)
                if (std::fabs(cut.us[static_cast<size_t>(col)] - ClothPegU(w, k)) < std::fabs(cut.us[static_cast<size_t>(best)] - ClothPegU(w, k))) best = col;
            held = held || best == i;
        }
        c.pinned.push_back(held);
    }
    for (int i = 1; i < nc; ++i) c.lineT[static_cast<size_t>(i)] = std::max(c.lineT[static_cast<size_t>(i)], c.lineT[static_cast<size_t>(i - 1)]);

    // Smooth normals over the cells that are cloth.
    std::vector<V3> nrm(n), tu(n), tv(n);
    auto cellOpen = [&](int i, int j) { return i < 0 || j < 0 || i >= c.cols || j >= c.rows || cut.open[static_cast<size_t>(j * c.cols + i)] != 0; };
    V3 alongLine = lineAt(Clamp(s0 + w, 0.0f, total)) - lineAt(s0);
    const float hand = Dot(Cross(alongLine, -kUpward), h.side) < 0 ? -1.0f : 1.0f;   // du x dv is the front, or minus it
    for (int j = 0; j < c.rows; ++j)
        for (int i = 0; i < c.cols; ++i)
        {
            if (cellOpen(i, j)) { ++c.openCells; continue; }
            const size_t a = static_cast<size_t>(j * nc + i), ids[4] = {a, a + 1, a + static_cast<size_t>(nc) + 1, a + static_cast<size_t>(nc)};
            const V3 du = c.rest[ids[1]] + c.rest[ids[2]] - c.rest[ids[0]] - c.rest[ids[3]];
            const V3 dv = c.rest[ids[3]] + c.rest[ids[2]] - c.rest[ids[0]] - c.rest[ids[1]];
            for (size_t id : ids) { nrm[id] += Cross(du, dv) * hand; tu[id] += du; tv[id] += dv; }
        }
    Mesh& m = b.mesh();
    c.firstVertex = static_cast<uint32_t>(m.vertices.size());
    c.firstIndex = static_cast<uint32_t>(m.indices.size());
    b.material = MAT_CLOTH;
    b.seed = h.seed;
    for (float sg : {1.0f, -1.0f})
    {
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (size_t id = 0; id < n; ++id)
        {
            const bool used = Dot(nrm[id], nrm[id]) > 0;
            const V3 nn = (used ? Normalize(nrm[id]) : h.side) * sg;
            V3 T = used ? tu[id] : alongLine, B = used ? tv[id] * -1.0f : kUpward;   // uv.y runs against v
            T = Normalize(T - nn * Dot(T, nn)) * sg;
            B = Normalize(B - nn * Dot(B, nn) - T * Dot(B, T));
            const size_t i = id % static_cast<size_t>(nc), j = id / static_cast<size_t>(nc);
            const uint32_t vi = b.EmitUV(c.rest[id] + nn * kHalf, nn, T, B, cut.us[i], -cut.vs[j]);
            m.vertices[vi].panelSize = {w, c.length};
            m.vertices[vi].extra.y = below[id];
        }
        for (int j = 0; j < c.rows; ++j)
            for (int i = 0; i < c.cols; ++i)
            {
                if (cellOpen(i, j)) continue;
                const uint32_t a = base + static_cast<uint32_t>(j * nc + i), bq = a + 1, cc = bq + static_cast<uint32_t>(nc), d = cc - 1;
                const V3 pa = Pos(m.vertices[a]), pb = Pos(m.vertices[bq]), pc = Pos(m.vertices[cc]), pd = Pos(m.vertices[d]);
                const V3 hint = Cross(pb + pc - pa - pd, pd + pc - pa - pb) * (hand * sg);
                // the shorter diagonal follows the fold instead of cutting across it
                if (Dot(pc - pa, pc - pa) <= Dot(pd - pb, pd - pb)) { b.Tri(a, bq, cc, pa, pb, pc, hint); b.Tri(a, cc, d, pa, pc, pd, hint); }
                else { b.Tri(a, bq, d, pa, pb, pd, hint); b.Tri(bq, cc, d, pb, pc, pd, hint); }
            }
    }
    c.vertexCount = static_cast<uint32_t>(m.vertices.size()) - c.firstVertex;
    c.indexCount = static_cast<uint32_t>(m.indices.size()) - c.firstIndex;

    // Pegs, upright on the line and never two alike.
    c.firstPegIndex = static_cast<uint32_t>(m.indices.size());
    if (!over || roll(5) < 0.5f)
        for (uint k = 0; k < pegs; ++k)
        {
            // where the hung row carries the peg's place on the cloth
            const float pu = ClothPegU(w, k);
            size_t col = 0;
            while (col + 2 < cut.us.size() && cut.us[col + 1] < pu) ++col;
            const size_t row = static_cast<size_t>(cut.lineRow * nc);
            const float px = LerpF(local[row + col].x, local[row + col + 1].x, Clamp((pu - cut.us[col]) / (cut.us[col + 1] - cut.us[col]), 0.0f, 1.0f));
            const V3 p = world({px, 0, 0});
            const V3 along = Normalize(alongLine), tip = Normalize(kUpward + along * (0.35f * (ClHash(h.seed, 80u + k) - 0.5f)) + h.side * (0.3f * (ClHash(h.seed, 90u + k) - 0.5f)));
            const V3 u = Normalize(along - tip * Dot(along, tip));
            Peg(b, p, u, Normalize(Cross(u, tip)), tip, ClHash(h.seed, 100u + k), h.cell > 0.1f);
            ++c.pegs;
        }
    c.pegIndexCount = static_cast<uint32_t>(m.indices.size()) - c.firstPegIndex;
    b.material = MAT_CLOTH;
    b.seed = h.seed;
    return c;
}

} // namespace sw::geo
