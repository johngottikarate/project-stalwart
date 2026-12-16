// life.hlsli - MAT_CLOTH: laundry, rugs, tarps (owned by the facade-life agent).
// PLACEHOLDER from the coordinator: a muted colour per object from the vertex seed.
#ifndef SW_LIFE_HLSLI
#define SW_LIFE_HLSLI

void ShadeCloth(PixelIn pin, inout float3 albedo, inout float rough)
{
    float h = HashF(pin.seed * 17.0 + 0.3);
    albedo *= lerp(float3(0.45, 0.42, 0.38), float3(0.55, 0.30, 0.28), h);
}

#endif
