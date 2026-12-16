// Engine-test sky shader (throwaway): fullscreen triangle at depth 1 (z = w).
#include "dev_common.hlsli"

struct VSOut { float4 pos : SV_Position; float2 ndc : NDC; };

VSOut VSMain(uint vid : SV_VertexID)
{
    float2 uv = float2((vid << 1) & 2, vid & 2);
    VSOut o;
    o.ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    o.pos = float4(o.ndc, 1, 1);
    return o;
}

float4 PSMain(VSOut i) : SV_Target
{
    float4 p = mul(float4(i.ndc, 1, 1), F.invViewProj);
    float3 dir = normalize(p.xyz / p.w - F.cameraPos);
    float3 c = SkyRadiance(dir, 0);
    float fogAmt = saturate(1 - abs(dir.y) * 6);
    return float4(lerp(c, F.fogColor, fogAmt * 0.8), 1);
}
