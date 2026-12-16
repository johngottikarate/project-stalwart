// signals.cpp - deterministic signals: hashing, smooth noise, light flicker and the bulb ramp.
#include "director/signals.h"
#include <algorithm>
#include <cmath>

namespace sw::sig {

static uint32_t Mix32(uint32_t x)
{
    // Integer finaliser with good avalanche (xorshift-multiply).
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float Hash01(int64_t cell, uint32_t seed)
{
    const uint64_t u = static_cast<uint64_t>(cell);
    const uint32_t lo = static_cast<uint32_t>(u);
    const uint32_t hi = static_cast<uint32_t>(u >> 32);
    const uint32_t h = Mix32(lo ^ Mix32(hi + seed * 0x9E3779B9u + 0x632BE5ABu));
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

float Smootherstep(float x)
{
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
}

static int64_t Cell(double t, double size) { return static_cast<int64_t>(std::floor(t / size)); }

float Noise(double t, uint32_t seed)
{
    // 1D gradient noise: random slopes at integer lattice points, blended with smootherstep.
    // Non-zero velocity through lattice points, so camera drift never visibly "stops".
    const double fl = std::floor(t);
    const int64_t i = static_cast<int64_t>(fl);
    const float u = static_cast<float>(t - fl);
    const float g0 = Hash01(i, seed) * 2.0f - 1.0f;
    const float g1 = Hash01(i + 1, seed) * 2.0f - 1.0f;
    const float a = g0 * u;
    const float b = g1 * (u - 1.0f);
    const float n = a + (b - a) * Smootherstep(u);
    return std::clamp(n * 2.0f, -1.0f, 1.0f);
}

float Drift(double t, uint32_t seed)
{
    return 0.72f * Noise(t, seed) + 0.28f * Noise(t * 2.31 + 17.13, seed + 101u);
}

float TubeFlicker(double t, bool agitated)
{
    if (!agitated)
    {
        // Mostly steady. At most one short blink (sometimes a double blink) per 7 s.
        const double cell = 7.0;
        const int64_t c = Cell(t, cell);
        if (Hash01(c, 11) < 0.35f)
        {
            const double start = static_cast<double>(c) * cell + 0.5 + Hash01(c, 12) * 5.5;
            const double len = 0.05 + Hash01(c, 13) * 0.07;
            const double d = t - start;
            if (d >= 0.0 && d < len) return 0.3f + 0.2f * Hash01(c, 14);
            if (Hash01(c, 15) < 0.4f)
            {
                const double d2 = d - len - 0.08;
                if (d2 >= 0.0 && d2 < 0.05) return 0.45f;
            }
        }
        return 1.0f;
    }

    // Agitated: a tired tube, slightly dim and uneven, with stutter bursts and dead spells.
    const float base = 0.92f + 0.05f * Noise(t * 0.8, 21);

    {   // Dead spells: up to one per 3.7 s, 0.35-1.05 s long, ending in re-strike chatter.
        const double cell = 3.7;
        const int64_t c = Cell(t, cell);
        if (Hash01(c, 22) < 0.45f)
        {
            const double start = static_cast<double>(c) * cell + Hash01(c, 23) * 2.2;
            const double len = 0.35 + Hash01(c, 24) * 0.7;
            const double d = t - start;
            if (d >= 0.0 && d < len)
            {
                if (len - d < 0.2)
                {
                    const int64_t slot = Cell(t, 0.03);
                    return Hash01(slot, 25) < 0.5f ? 0.9f : 0.06f;
                }
                return 0.03f + 0.01f * (Noise(t * 13.0, 26) + 1.0f); // faint cathode glow
            }
        }
    }
    {   // Stutter bursts: up to one per 1.1 s, 0.12-0.52 s of 25 Hz chatter.
        const double cell = 1.1;
        const int64_t c = Cell(t, cell);
        if (Hash01(c, 31) < 0.7f)
        {
            const double start = static_cast<double>(c) * cell + Hash01(c, 32) * 0.55;
            const double len = 0.12 + Hash01(c, 33) * 0.4;
            const double d = t - start;
            if (d >= 0.0 && d < len)
            {
                const int64_t slot = Cell(t, 0.04);
                if (Hash01(slot, 34) < 0.5f) return 0.05f + 0.3f * Hash01(slot, 35);
            }
        }
    }
    return base;
}

float SodiumHum(double t, bool agitated)
{
    if (agitated)   // a failing lamp: deep slow breathing
        return std::clamp(0.87f + 0.12f * Noise(t * 0.45, 51) + 0.02f * Noise(t * 3.1, 52), 0.7f, 1.0f);
    const float v = 0.965f + 0.026f * Noise(t * 0.35, 53) + 0.009f * Noise(t * 1.7, 54);
    return std::clamp(v, 0.93f, 1.0f);
}

float TvFlicker(double t)
{
    // Cells of 0.29 s whose boundaries are jittered by up to +-0.08 s: about 3.4 picture changes
    // per second at irregular intervals. Each cell holds a random brightness plus fast jitter.
    const double cell = 0.29;
    auto boundary = [cell](int64_t k) { return static_cast<double>(k) * cell + (Hash01(k, 41) - 0.5) * 0.16; };
    int64_t k = Cell(t, cell);
    if (t < boundary(k)) --k;
    else if (t >= boundary(k + 1)) ++k;
    const float level = 0.2f + 0.8f * Hash01(k, 42);
    const float jitter = 0.05f * Noise(t * 11.0, 43);
    return std::clamp(level + jitter, 0.2f, 1.0f);
}

float BulbOn(double s)
{
    if (s < 0.0) return 0.0f;
    if (s < 0.04) return 0.55f;     // first contact
    if (s < 0.10) return 0.04f;     // contact lost
    if (s < 0.16) return 0.80f;     // second contact
    if (s < 0.24) return 0.10f;     // lost again
    if (s < 0.60)                   // filament settles and warms to full
        return 0.35f + 0.65f * Smootherstep(static_cast<float>((s - 0.24) / 0.36));
    return 1.0f;
}

float BulbOff(double s, float from)
{
    if (s < 0.0) return from;
    const float v = from * static_cast<float>(std::exp(-s / 0.06));
    return v < 0.004f ? 0.0f : v;
}

} // namespace sw::sig
