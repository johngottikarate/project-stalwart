// street_mat.hlsli - street track materials, called by scene.hlsl for MAT_PAINTED_METAL and MAT_SNOW.
// Signature fixed by the coordinator; the street track owns the body.
#ifndef STALWART_STREET_MAT_HLSLI
#define STALWART_STREET_MAT_HLSLI
#include "weathering.hlsli"

void ShadeStreetMaterial(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
}

#endif
