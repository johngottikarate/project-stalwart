// noise.hlsli - integer hashes, value noise and fbm used for weathering, snow, puddles and glass.
#ifndef STALWART_NOISE_HLSLI
#define STALWART_NOISE_HLSLI

// 32-bit integer mix (xorshift-multiply avalanche).
uint HashU(uint x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float Hash1(uint x) { return float(HashU(x) >> 8) * (1.0 / 16777216.0); }
float Hash2i(int2 p) { return Hash1(uint(p.x) * 0x9E3779B1u ^ HashU(uint(p.y) + 0x632BE5ABu)); }
float Hash3i(int3 p) { return Hash1(uint(p.x) * 0x9E3779B1u ^ HashU(uint(p.y) * 0x85EBCA77u ^ HashU(uint(p.z) + 0x27D4EB2Fu))); }
float HashF(float s) { return Hash1(asuint(s) * 747796405u + 2891336453u); }

// Screen-space interleaved gradient style noise in 0..1 (stable per pixel).
float PixelNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

float2 Smooth5(float2 t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

// 2D value noise, 0..1.
float VNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = p - i;
    int2 c = int2(i);
    float a = Hash2i(c);
    float b = Hash2i(c + int2(1, 0));
    float e = Hash2i(c + int2(0, 1));
    float h = Hash2i(c + int2(1, 1));
    float2 u = Smooth5(f);
    return lerp(lerp(a, b, u.x), lerp(e, h, u.x), u.y);
}

// 1D value noise, 0..1.
float VNoise1(float x)
{
    float i = floor(x);
    float f = x - i;
    float u = f * f * (3.0 - 2.0 * f);
    return lerp(Hash1(uint(int(i)) * 0x9E3779B1u), Hash1(uint(int(i) + 1) * 0x9E3779B1u), u);
}

// Fractal sum of value noise, normalised to roughly 0..1.
float Fbm(float2 p, int octaves)
{
    float sum = 0.0, amp = 0.5, norm = 0.0;
    [loop] for (int i = 0; i < octaves; ++i)
    {
        sum += amp * VNoise(p);
        norm += amp;
        p = float2(p.x * 1.6 - p.y * 1.2, p.x * 1.2 + p.y * 1.6) + 17.3; // rotate+scale by 2
        amp *= 0.5;
    }
    return sum / norm;
}

// Cheap cellular-ish blotch: distance to nearest jittered point (0 at a point, ~1 between).
float Cells(float2 p)
{
    float2 i = floor(p);
    float2 f = p - i;
    float dmin = 8.0;
    [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x)
    {
        int2 c = int2(i) + int2(x, y);
        float2 o = float2(Hash2i(c), Hash2i(c + int2(91, 37)));
        float2 dv = float2(x, y) + o - f;
        dmin = min(dmin, dot(dv, dv));
    }
    return sqrt(dmin);
}

#endif
