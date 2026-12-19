// common.hlsli - bindings, constants and small helpers shared by every Stalwart shader.
// Binding model: SM 6.6 ResourceDescriptorHeap[SLOT_*], root CBV b0, root constants b1,
// three static samplers. Everything here is original to Stalwart.
#ifndef STALWART_COMMON_HLSLI
#define STALWART_COMMON_HLSLI

#include "shader_shared.h"
#include "light_desc.h"   // one light description for the runtime light, emitter, fog and bake

ConstantBuffer<FrameConstants> g : register(b0);
ConstantBuffer<DrawConstants>  dc : register(b1);

SamplerState           sWrap   : register(s0); // linear wrap, anisotropic
SamplerState           sClamp  : register(s1); // linear clamp
SamplerComparisonState sShadow : register(s2); // LESS_EQUAL compare, clamp

#include "texsets.hlsli"  // the scanned texture sets (texset_shared.h): TexSetAlbedo, TexSetNormalMap, ...

static const float PI     = 3.14159265;
static const float TWO_PI = 6.28318531;

float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float Sq(float x) { return x * x; }

// Fullscreen triangle: ids 0,1,2 cover the screen with one triangle.
float4 FullscreenPos(uint id, float z)
{
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2.0, -2.0) + float2(-1.0, 1.0), z, 1.0);
}

// World-space view ray through a pixel centre, rebuilt from the inverse view-projection.
float3 ViewRayFromPixel(float2 pixel)
{
    float2 ndc = (pixel / g.screenSize) * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 farH = mul(float4(ndc, 1.0, 1.0), g.invViewProj);
    float3 farP = farH.xyz / farH.w;
    return normalize(farP - g.cameraPos);
}

#endif
