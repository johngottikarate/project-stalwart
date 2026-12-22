// shadow.hlsl - depth-only passes (vertex stage only, no pixel stage): the sun map (pass 0) and the six
// faces of the shadowed indoor lamp (pass 7, face in dc.a), and the depth prepass of the scene (pass 1).
// Vertices come from the compact position list (src/engine/depth_mesh.h) through its own indices.
#include "common.hlsli"

float4 VSMain(uint vertexId : SV_VertexID) : SV_Position
{
    StructuredBuffer<float3> positions = ResourceDescriptorHeap[SLOT_POSITIONS];
    const float3 pos = positions[vertexId];
    if (dc.pass == 1u)
    {
        // The shaded draw tests EQUAL against this depth: scene.hlsl computes the same expression, precise in both.
        precise float4 clip = mul(float4(pos, 1.0), g.viewProj);
        return clip;
    }
    if (dc.pass == 7u)
    {
        StructuredBuffer<LampShadowGPU> lamp = ResourceDescriptorHeap[SLOT_LAMP_SHADOW_DATA];
        return mul(float4(pos, 1.0), lamp[0].viewProj[min(dc.a, 5u)]);
    }
    return mul(float4(pos, 1.0), g.sunViewProj);
}
