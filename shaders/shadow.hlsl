// shadow.hlsl - depth-only passes (vertex stage only, no pixel stage): the sun map (pass 0) and the six
// faces of the shadowed indoor lamp (pass 7, face in dc.a).
#include "common.hlsli"

float4 VSMain(uint vertexId : SV_VertexID) : SV_Position
{
    StructuredBuffer<Vertex> vb = ResourceDescriptorHeap[SLOT_VERTICES];
    Vertex v = vb[vertexId];
    if (dc.pass == 7u)
    {
        StructuredBuffer<LampShadowGPU> lamp = ResourceDescriptorHeap[SLOT_LAMP_SHADOW_DATA];
        return mul(float4(v.pos, 1.0), lamp[0].viewProj[min(dc.a, 5u)]);
    }
    return mul(float4(v.pos, 1.0), g.sunViewProj);
}
