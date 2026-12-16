// dev_common.hlsli - throwaway engine-test shaders (NOT the shipping shaders; those live in shaders/).
#include "shader_shared.h"

ConstantBuffer<FrameConstants> F : register(b0);
ConstantBuffer<DrawConstants> D : register(b1);
SamplerState sWrap : register(s0);
SamplerState sClamp : register(s1);
SamplerComparisonState sShadow : register(s2);

static const float PI = 3.14159265;

float3 SkyRadiance(float3 dir, float lod)
{
    Texture2D<float4> sky = ResourceDescriptorHeap[SLOT_SKY];
    float u = atan2(dir.x, dir.z) / (2 * PI) + 0.5 + F.skyRotation / (2 * PI);
    float v = acos(clamp(dir.y, -1, 1)) / PI;
    float3 c = sky.SampleLevel(sWrap, float2(u, v), lod).rgb * F.skyIntensity;
    return dir.y < 0 ? lerp(c, F.groundColor, saturate(-dir.y * 8)) : c;
}

float3 ApplyFog(float3 color, float3 wpos)
{
    float3 d = wpos - F.cameraPos;
    float dist = length(d);
    float h = max(0.0, 0.5 * (F.cameraPos.y + wpos.y));
    float amount = 1 - exp(-F.fogDensity * dist * exp(-F.fogHeightFalloff * h));
    return lerp(color, F.fogColor, saturate(amount));
}
