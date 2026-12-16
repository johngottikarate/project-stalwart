// Engine-test depth-only shader (throwaway): vertex stage only.
#include "dev_common.hlsli"

float4 VSMain(uint vid : SV_VertexID) : SV_Position
{
    StructuredBuffer<Vertex> vb = ResourceDescriptorHeap[SLOT_VERTICES];
    return mul(float4(vb[vid].pos, 1), F.sunViewProj);
}
