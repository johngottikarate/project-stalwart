// geo_util.h - small vector maths, hashing and random numbers for the geometry track.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sw::geo {

constexpr float kPi = 3.14159265358979f;

struct V3
{
    float x = 0, y = 0, z = 0;
    constexpr V3() = default;
    constexpr V3(float a, float b, float c) : x(a), y(b), z(c) {}
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
};

inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator-(V3 a) { return {-a.x, -a.y, -a.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 operator*(float s, V3 a) { return {a.x * s, a.y * s, a.z * s}; }
inline V3& operator+=(V3& a, V3 b) { a.x += b.x; a.y += b.y; a.z += b.z; return a; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(V3 a) { return std::sqrt(Dot(a, a)); }
inline V3 Normalize(V3 a)
{
    float l = Length(a);
    return l > 1e-20f ? a * (1.0f / l) : V3{0, 1, 0};
}
inline V3 Lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline V3 Min(V3 a, V3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline V3 Max(V3 a, V3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
inline float Clamp(float v, float a, float b) { return std::min(std::max(v, a), b); }
inline float LerpF(float a, float b, float t) { return a + (b - a) * t; }

// Any unit vector perpendicular to n.
inline V3 AnyPerp(V3 n)
{
    V3 r = std::fabs(n.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0};
    return Normalize(Cross(r, n));
}

// Rotate v about unit axis k by angle a (Rodrigues).
inline V3 Rotate(V3 v, V3 k, float a)
{
    float c = std::cos(a), s = std::sin(a);
    return v * c + Cross(k, v) * s + k * (Dot(k, v) * (1.0f - c));
}

inline uint64_t Mix64(uint64_t z)
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
inline uint64_t HashU(uint64_t a, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0, uint64_t e = 0)
{
    return Mix64(Mix64(Mix64(Mix64(Mix64(a) ^ b) ^ c) ^ d) ^ e);
}
// Stable hash to [0,1).
inline float Hash01(uint64_t a, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0, uint64_t e = 0)
{
    return static_cast<float>(HashU(a, b, c, d, e) >> 40) * (1.0f / 16777216.0f);
}

class Rng
{
public:
    explicit Rng(uint64_t seed) : s_(Mix64(seed)) {}
    uint64_t NextU64() { s_ += 0x9E3779B97F4A7C15ull; return Mix64(s_); }
    float Uniform() { return static_cast<float>(NextU64() >> 40) * (1.0f / 16777216.0f); }
    float Range(float a, float b) { return a + (b - a) * Uniform(); }
    int IRange(int a, int b) { return a + static_cast<int>(NextU64() % static_cast<uint64_t>(b - a + 1)); } // inclusive
    bool Chance(float p) { return Uniform() < p; }
    V3 InSphere()
    {
        for (;;)
        {
            V3 v{Range(-1, 1), Range(-1, 1), Range(-1, 1)};
            if (Dot(v, v) <= 1.0f) return v;
        }
    }

private:
    uint64_t s_;
};

} // namespace sw::geo
