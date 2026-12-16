// sky.hlsl - fullscreen sky at depth 1: the dusk-graded HDRI, a faint warm glow behind the
// overcast where the low sun is, and the same height fog + lamp glow as the scene so the
// buildings melt into the sky toward the horizon.
#include "sky_fog.hlsli"

static const float SKY_MIP       = 0.75;  // slight blur of the 2k HDRI
static const float SUN_GLOW      = 0.35;  // sun disc diffused through the overcast
static const float SUN_GLOW_POW  = 10.0;

struct SkyVSOut
{
    float4 pos : SV_Position;
};

SkyVSOut VSMain(uint id : SV_VertexID)
{
    SkyVSOut o;
    o.pos = FullscreenPos(id, 1.0); // z = w: depth exactly 1 (far plane)
    return o;
}

float4 PSMain(SkyVSOut i) : SV_Target
{
    float3 dir = ViewRayFromPixel(i.pos.xy);
    float3 sky = SkyRadiance(dir, SKY_MIP);
    float sunAmt = pow(saturate(dot(dir, g.sunDir)), SUN_GLOW_POW) * smoothstep(-0.05, 0.05, dir.y);
    sky += g.sunColor * (SUN_GLOW * sunAmt * g.skyIntensity);
    float3 c = ApplyFog(sky, g.cameraPos + dir * SKY_FAR);
    return float4(max(c, 0.0), 1.0);
}
