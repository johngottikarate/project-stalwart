// Engine-test scene shader (throwaway). Pulls vertices from SLOT_VERTICES via SV_VertexID.
#include "dev_common.hlsli"
#include "light_desc.h"

struct VSOut
{
    float4 pos : SV_Position;
    float3 wpos : WPOS;
    float3 n : NORMAL;
    float3 t : TANGENT;
    float3 b : BITANGENT;
    float2 uv : UV;
    float2 ppos : PPOS;
    float ao : AO;
    nointerpolation uint mat : MAT;
    nointerpolation uint flags : FLAGS;
    nointerpolation float4 wrect : WRECT;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    StructuredBuffer<Vertex> vb = ResourceDescriptorHeap[SLOT_VERTICES];
    Vertex v = vb[vid];
    VSOut o;
    o.pos = mul(float4(v.pos, 1), F.viewProj);
    o.wpos = v.pos;
    o.n = v.normal;
    o.t = v.tangent;
    o.b = v.bitangent;
    o.uv = v.uv;
    o.ppos = v.panelPos;
    o.ao = v.ao;
    o.mat = v.material;
    o.flags = v.flags;
    o.wrect = v.windowRect;
    return o;
}

float SunShadow(float3 wpos, float3 n)
{
    Texture2D<float> sm = ResourceDescriptorHeap[SLOT_SHADOWMAP];
    float4 sp = mul(float4(wpos + n * 0.03, 1), F.sunViewProj);
    float2 uv = sp.xy * float2(0.5, -0.5) + 0.5;
    float w, h;
    sm.GetDimensions(w, h);
    float r = max(F.sunShadowSoftness, 1.0) / w;
    float s = 0;
    [unroll] for (int y = -2; y <= 2; ++y)
        [unroll] for (int x = -2; x <= 2; ++x)
            s += sm.SampleCmpLevelZero(sShadow, uv + float2(x, y) * r * 0.5, sp.z);
    return s / 25.0;
}

float4 PSMain(VSOut i) : SV_Target
{
    StructuredBuffer<MaterialGPU> mats = ResourceDescriptorHeap[SLOT_MATERIALS];
    MaterialGPU m = mats[i.mat];
    float3 N = normalize(i.n);
    float3 albedo = m.tint;
    float rough = m.roughScale, ao = 1;
    if (m.texSet >= 0)
    {
        Texture2D<float4> ta = ResourceDescriptorHeap[TexSetSlot((uint)m.texSet, TEXMAP_ALBEDO)];
        Texture2D<float4> tn = ResourceDescriptorHeap[TexSetSlot((uint)m.texSet, TEXMAP_NORMAL)];
        Texture2D<float4> tr = ResourceDescriptorHeap[TexSetSlot((uint)m.texSet, TEXMAP_ARM)];
        float2 uv = float2(i.uv.x, -i.uv.y) / m.tileMeters;
        albedo *= ta.Sample(sWrap, uv).rgb;
        float2 sxy = tn.Sample(sWrap, uv).rg * 2 - 1;            // BC5 stereographic, as TexSetNormalMap decodes it
        float3 nt = float3(2 * sxy, 1 - dot(sxy, sxy)) / (1 + dot(sxy, sxy));
        nt.xy *= m.normalStrength;
        N = normalize(nt.x * normalize(i.t) + nt.y * normalize(i.b) + nt.z * N);
        float3 arm = tr.Sample(sWrap, uv).rgb;
        ao = arm.r;
        rough *= arm.g;
    }
    float3 V = normalize(F.cameraPos - i.wpos);
    float3 color;
    if (m.kind == 1)
    {
        float3 R = reflect(-V, N);
        float fres = 0.04 + 0.96 * pow(1 - saturate(dot(N, V)), 5);
        color = SkyRadiance(R, 2) * fres + albedo * 0.2;
        if (i.flags & VF_GLASS_LIT) color += float3(1.0, 0.7, 0.35) * 0.9;
    }
    else
    {
        float ndl = saturate(dot(N, F.sunDir));
        float sh = ndl > 0 ? SunShadow(i.wpos, normalize(i.n)) : 0;
        float3 ambient = SkyRadiance(N, 7) * 1.0 + F.groundColor * 0.5;
        color = albedo * (F.sunColor * ndl * sh * 3.0 + ambient * ao * i.ao);
        StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
        for (uint li = 0; li < F.lightCount; ++li)
        {
            PointLight L = lights[li];
            float3 d = L.pos - i.wpos;
            float dist = length(d);
            float att = saturate(1 - dist / L.range);
            int flicker = LightFlickerChannel(L);
            float fl = LightModulate(F.lightSwitch[LightCircuit(L) - LIGHT_CHANNEL_HERO], flicker < 0 ? 1 : F.flicker[flicker]);
            color += albedo * L.color * L.intensity * att * att * saturate(dot(N, d / dist)) * fl;
        }
    }
    if (m.kind == 2) color += m.emissive;
    color = ApplyFog(color, i.wpos);
    return float4(color, 1);
}
