// shadow.hlsl - sun shadow depth pass (vertex stage only; depth-only, no pixel stage).
#include "common.hlsli"

float4 VSMain(uint vertexId : SV_VertexID) : SV_Position
{
    StructuredBuffer<Vertex> vb = ResourceDescriptorHeap[SLOT_VERTICES];
    Vertex v = vb[vertexId];
    return mul(float4(v.pos, 1.0), g.sunViewProj);
}
