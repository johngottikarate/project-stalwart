// Engine-test post shader (throwaway): exposure, filmic curve, vignette, grain, sRGB encode.
#include "dev_common.hlsli"

struct VSOut { float4 pos : SV_Position; float2 uv : UV; };

VSOut VSMain(uint vid : SV_VertexID)
{
    float2 uv = float2((vid << 1) & 2, vid & 2);
    VSOut o;
    o.uv = uv;
    o.pos = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);
    return o;
}

float3 Filmic(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float3 ToSrgb(float3 c)
{
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1 / 2.4) - 0.055);
}

float4 PSMain(VSOut i) : SV_Target
{
    Texture2D<float4> hdr = ResourceDescriptorHeap[SLOT_SCENE_HDR];
    float3 c = hdr.Load(int3(i.pos.xy, 0)).rgb * F.exposure;
    c = Filmic(c);
    float2 d = i.uv - 0.5;
    c *= 1 - F.vignette * dot(d, d) * 1.5;
    uint h = (uint)i.pos.x * 1973u + (uint)i.pos.y * 9277u + (uint)F.frameIndex * 26699u;
    h = (h ^ 61u) ^ (h >> 16); h *= 9u; h ^= h >> 4; h *= 0x27d4eb2du; h ^= h >> 15;
    c += ((h & 0xFFFF) / 65535.0 - 0.5) * F.grainStrength * 0.5;
    return float4(ToSrgb(saturate(c)), 1);
}
