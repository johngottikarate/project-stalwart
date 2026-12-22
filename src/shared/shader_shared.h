// shader_shared.h - the one contract shared by C++ and HLSL.
// Included by C++ (via DirectXMath types) and by HLSL (native types).
// Every struct here is 16-byte aligned and laid out identically on both sides.
// Change it only through the coordinator: all four tracks depend on it.
#ifndef STALWART_SHADER_SHARED_H
#define STALWART_SHADER_SHARED_H
#include "texset_shared.h"   // texture sets: slots 32..159 (TexSetSlot), maps, set ids, ScanUv, HeightBlend

#ifdef __cplusplus
#include <DirectXMath.h>
#include <cstddef>
#include <cstdint>
namespace sw {
using float2 = DirectX::XMFLOAT2;
using float3 = DirectX::XMFLOAT3;
using float4 = DirectX::XMFLOAT4;
using float4x4 = DirectX::XMFLOAT4X4; // stored row-major; HLSL side uses row_major
using uint = uint32_t;
using uint4 = DirectX::XMUINT4;
#define SW_ROW_MAJOR
#else
#define SW_ROW_MAJOR row_major
#endif

// ---------------------------------------------------------------------------
// Descriptor heap slots (shader model 6.6 ResourceDescriptorHeap indexing).
// The engine creates one shader-visible CBV/SRV/UAV heap with these fixed slots.
// ---------------------------------------------------------------------------
#define SLOT_VERTICES      0   // StructuredBuffer<Vertex>
#define SLOT_MATERIALS     1   // StructuredBuffer<MaterialGPU>
#define SLOT_LIGHTS        2   // StructuredBuffer<PointLight>
#define SLOT_SHADOWMAP     3   // Texture2D<float>   (sun depth, D32 read as R32_FLOAT)
#define SLOT_SCENE_HDR     4   // Texture2D<float4>  (main pass output, read by post)
#define SLOT_SKY           5   // Texture2D<float4>  (equirect HDR sky, full mip chain)
#define SLOT_SCENE_DEPTH   6   // Texture2D<float>   (main depth, read by post)
#define SLOT_LAMP_SHADOW   7   // Texture2DArray<float> (6 faces: depth around the light with shadowSlot = 1)
// Slots 8..17: reserved, unused (the first four texture sets until 2026-12-18; they keep the null SRV).
#define SLOT_POSITIONS     18  // StructuredBuffer<float3>: each distinct vertex position once, for the depth-only draws (depth_mesh.h)
#define SLOT_AA_GLOW       19  // Texture2D<float3>  light the multisample resolve took from the picture, for bloom alone (aa_shared.h)
// Texture sets: slots SLOT_TEXSET_BASE (32) .. SLOT_TEXSET_END (160), set s map k at TexSetSlot(s, k). Set ids, maps
// and the per-object scan variation are in texset_shared.h.
#define SLOT_BLOOM_QUARTER 20  // Texture2D<float4>  bright part of the HDR frame at 1/4 size (bloom.hlsl pass 4)
#define SLOT_BLOOM_SIXTEENTH 21 // Texture2D<float4> the same at 1/16 size (bloom.hlsl pass 5)
#define SLOT_LAMP_SHADOW_DATA 22 // StructuredBuffer<LampShadowGPU>, one element
#define SLOT_BAKE          23  // StructuredBuffer<float4>: precomputed lighting (SceneGeometry::bake). Layout belongs to
                               // shaders/bake.hlsli and src/geometry/light_bake.*; element 0 is its header.
// Mirrored puddles (pixel-projected reflections, docs/design/puddles-ppr.md). Reserved 2026-12-18; the engine creates
// the views only when [ppr] is enabled and the format checks pass. Until then they keep the null SRV every slot gets.
#define SLOT_PPR_INDEX_UAV 24  // RWTexture2D<uint>  winner map, R32_UINT, ceil(w/2) x ceil(h/2) (ppr_shared.h keys)
#define SLOT_PPR_INDEX_SRV 25  // Texture2D<uint>    the same map, read by the resolve after the projection's UAV barrier
#define SLOT_SCENE_HDR_UAV 26  // RWTexture2D<float4> SceneHDR as a typed UAV (RGBA16_FLOAT) for the in-place resolve
#define SLOT_SNOW_GROUND   27  // Texture2D<float4> RGBA8_UNORM ground snow map (src/geometry/street_snow.*, read by shaders/snow.hlsli):
                               // r = depth / 3 (x the open-ground fall), g = wear, b = melt, a = wind (0.5 calm, < scoured,
                               // > drifted). Texel (i, j) covers x0 + i / cellsPerM, z0 + j / cellsPerM (FrameConstants.snowMap*).
// 28, 29: reflection probes (reserved).
#define SLOT_SCENE_HDR_MS   30 // Texture2DMS<float4> the scene passes' multisampled target ([render] msaa > 1; aa_resolve.hlsl)
#define SLOT_SCENE_DEPTH_MS 31 // Texture2DMS<float>  its depth
#define SLOT_COUNT         SLOT_TEXSET_END   // 160: the fixed slots, then TEXSET_MAX sets x TEXSET_MAPS maps

// Static samplers (declared in the root signature):
//   s0 linear wrap, anisotropic x16      s1 linear clamp
//   s2 comparison (LESS_EQUAL), clamp    (used for the sun shadow map)
// Root parameters:
//   0: root CBV  b0  FrameConstants
//   1: root constants b1  DrawConstants (4 x 32-bit)

// ---------------------------------------------------------------------------
// Material ids (Vertex.material). The material table is loaded from
// data/scene.cfg [material.*] sections in this order.
// ---------------------------------------------------------------------------
#define MAT_PANEL        0   // precast facade panel
#define MAT_CONCRETE     1   // cast concrete: plinth, parapet, stair tower, curbs, slabs
#define MAT_SEALANT      2   // panel-joint sealant strip (dark, slightly glossy when wet)
#define MAT_GLASS        3   // window pane: reflection + interior mapping
#define MAT_FRAME        4   // painted wooden window frame
#define MAT_RUST_METAL   5   // railings, pipes, playground, lamp poles
#define MAT_ROOF         6   // bitumen roof
#define MAT_ASPHALT      7   // courtyard ground
#define MAT_BARK         8   // bare trees
#define MAT_LAMP         9   // emissive lamp head / bulb
#define MAT_DIRT        10   // packed earth / dead grass verge
#define MAT_STATUE      11   // weathered bronze monument (patina in shaders/statue.hlsli)
#define MAT_PAVING      12   // square paving slabs and walkway slabs
#define MAT_CLOTH       13   // laundry, rugs, tarps: colour picked per object from Vertex.seed (shaders/life.hlsli)
// Real 3D interiors (interior track, shaded in shaders/interior_mat.hlsli). Colour per object through
// VF_ALBEDO_OVERRIDE; uv is in metres along the surface so procedural patterns keep real scale.
#define MAT_PLASTER     14   // painted plaster, whitewashed ceilings, oil-painted dado
#define MAT_WALLPAPER   15   // paper wallpaper, printed pattern chosen from Vertex.seed
#define MAT_TILE        16   // glazed ceramic wall tile with grout (tile size in the shader, uv metres)
#define MAT_FLOORING    17   // linoleum, painted boards or parquet (pattern from Vertex.seed)
#define MAT_WOOD        18   // solid wood, veneer, chipboard furniture, door leaves
#define MAT_ENAMEL      19   // enamelled / painted steel: stove, refrigerator, radiator, bathtub
#define MAT_METAL       20   // bare metal: aluminium, stainless, chrome, cast iron
#define MAT_FABRIC      21   // upholstery, curtains, tablecloths, rugs indoors
#define MAT_PLASTIC     22   // bakelite, PVC, oilcloth, rubber
#define MAT_GLASSWARE   23   // jars, bottles, glasses, lamp shades: transparent (kind 4), drawn after opaque
#define MAT_BULB        24   // emissive incandescent bulb or lit shade (warm, follows its light's channel)
// Street track (shaded in shaders/street_mat.hlsli).
#define MAT_PAINTED_METAL 25 // painted steel: bins, railings, signs, gates (colour via VF_ALBEDO_OVERRIDE)
#define MAT_SNOW        26   // ploughed banks, trodden and compacted snow, slush
#define MAT_PVC_FRAME   27   // white PVC replacement window profile, casings, plastic flower boxes
#define MAT_PLYWOOD     28   // plywood boards over broken panes, grey-weathered outdoors
// Roofs and walked floors (shaders/roof_floor.hlsli; fields in src/shared/roof_shared.h).
#define MAT_TREAD       29   // walked precast concrete: entrance steps, landings, loggia floors (set 18)
#define MAT_COUNT       30

// MaterialGPU.kind
#define KIND_OPAQUE      0u
#define KIND_GLASS       1u  // window pane: reflection + interior mapping, opaque output
#define KIND_EMISSIVE    2u
#define KIND_SEALANT     3u
#define KIND_TRANSPARENT 4u  // premultiplied alpha, SceneGeometry::transparentIndices, no shadow, no depth write

// Vertex.flags bits
#define VF_FACADE        1u  // panel-local weathering applies (panelPos/panelSize/windowRect valid)
#define VF_GLASS_LIT     2u  // this window's flat is lit (interior lamp on)
#define VF_CURTAIN       4u  // pane has a curtain layer
#define VF_STAIRWELL     8u  // stairwell glazing (cold fluorescent, may flicker)
#define VF_LOGGIA       16u  // surface sits inside a recessed loggia
#define VF_HERO         32u  // the Director's "one lit window" (lit when FrameConstants.heroWindowOn > 0)
#define VF_NO_SNOW      64u  // never receives snow (undersides, glass, interiors)
#define VF_GLASS_ENCLOSURE 128u // outer balcony pane; apartment lamp state belongs to the inner window
#define VF_REAL_INTERIOR 256u // window pane in front of modelled 3D rooms: drawn transparent (reflection only)
// Finishes (Vertex.panelSize.y, negative so no real panel can carry one)
#define FINISH_COATED_STEEL -1.0f // MAT_PAINTED_METAL: factory-coated sheet steel (dishes, air conditioners, intercoms);
                                  // panelPos = (rust exposure 0..1, age 0..1), rust from the rusty_painted_metal scan
#define FINISH_PLASTIC      -2.0f // MAT_PAINTED_METAL: moulded or extruded plastic (cable sheaths, hoses, LNB caps)
// A balcony door on MAT_FRAME (block_gen.cpp DoorJoinery; ShadeFrame): heights above its opening's bottom edge (m).
#define BALCONY_DOOR_MIN_H     1.8f   // an opening this tall is a door, not a window
#define BALCONY_DOOR_THRESHOLD 0.05f  // top of the threshold board
#define BALCONY_DOOR_FOOT      0.16f  // top of the bottom rail, foot of the cladding boards
#define BALCONY_DOOR_RAIL      0.627f // foot of the middle rail, top of the boards
#define BALCONY_DOOR_BOARDS    6      // upright cladding boards
#define BALCONY_DOOR_BOARDS_IN 0.113f // the boards' outer edges, in from the opening's sides
#define BALCONY_DOOR_HANDLE_IN 0.079f // handle's centre line, in from the opening's right edge
#define FINISH_POTTING_SOIL -1.0f // MAT_DIRT: dry potting soil on the dirt scan (set 19); windowRect.rgb = mean albedo
#define VF_ALBEDO_OVERRIDE 512u // windowRect.rgb = linear albedo replacing the material tint; windowRect.a = roughness (0 = material's)
#define VF_INDOOR       1024u // surface inside a modelled interior: no sky ambient, no sun, no snow or wetness
#define VF_INNER_PANE   4096u // inner pane of a paired-sash window, seen through the outer one: reduced glass path
#define VF_GROUND       8192u // the ground itself (lawn, verge, drive, sidewalk, path slab): its snow comes from SLOT_SNOW_GROUND
                              // (no sun glint or lamp mirrors; the outer pane already carries both panes' transmission)
#define VF_VEHICLE      2048u // part of a vehicle (car glass, lamp lenses): MAT_GLASS with this flag is not a building
                              // window, so window rules (pane +Y bitangent, window-to-bay distances, hero, lit, curtain)
                              // skip it. Never combined with window flags (geomtest "vehicle_glass").

// PointLight.routing packs independent switch and flicker selectors (see light_desc.h).
// Circuits 4..7 index FrameConstants.lightSwitch.xyzw. The bake groups lights by circuit and flicker.
#define LIGHT_CHANNEL_HERO   4   // hero window and the hero kitchen pendant (lightSwitch.x mirrors heroWindowOn)
#define LIGHT_CHANNEL_LIVING 5   // the hero flat's living-room chandelier
#define LIGHT_CHANNEL_STREET 6   // street and courtyard lamps on the district circuit
#define LIGHT_CHANNEL_STAIRWELL 7
#define LIGHT_CHANNEL_COUNT  8

// FrameConstants.debugView: isolate one part of the image (--debug-view NAME, docs/agent-reports/post.md).
#define DEBUG_OFF         0
#define DEBUG_NO_BLOOM    1   // post: no bloom or glare
#define DEBUG_BLOOM_ONLY  2   // post: the bloom contribution alone
#define DEBUG_NO_FOG      3   // scene and sky: fog transmittance 1, no in-scatter, no lamp halos
#define DEBUG_FOG_ONLY    4   // scene and sky: in-scatter and lamp halos only
#define DEBUG_LUMINANCE   5   // post: false-colour scene luminance in stops around middle grey
#define DEBUG_DIRECT      6   // scene: sun and point lights only (no ambient, bake or emission)
#define DEBUG_INDIRECT    7   // scene: ambient, bounce and bake only
#define DEBUG_SPECULAR    8   // scene: specular terms only
#define DEBUG_EMISSIVE    9   // scene: emitters only
#define DEBUG_ALBEDO     10   // scene: base colour, unlit
#define DEBUG_PPR_CONFIDENCE 11 // puddle reflections: coverage, holes and edge fades (reserved; shows the normal image
                                // until the engine track draws it). Not a scene-isolation view (DebugScene, lighting.hlsli).
#define DEBUG_COUNT      12

// ---------------------------------------------------------------------------
// Vertex (112 bytes). Pulled in the vertex shader from SLOT_VERTICES via SV_VertexID.
// ---------------------------------------------------------------------------
struct Vertex
{
    float3 pos;        float ao;        // world position (m); baked ambient visibility 0..1
    float3 normal;     uint  material;  // MAT_*
    float3 tangent;    float seed;      // tangent = texture/panel +x direction; seed = per-element random 0..1 (window, panel, tree)
    float3 bitangent;  uint  flags;     // bitangent = texture/panel +y direction (world-up on walls); VF_*
    float2 uv;         float2 panelPos; // uv in metres along the surface (shader divides by material tile size); position inside the panel (m) from its bottom-left
    float2 panelSize;  float2 extra;    // panel width/height (m); extra.x = height above ground (m), extra.y = recess depth (m, 0 on the facade plane)
    // MAT_PAINTED_METAL with no panel (panelSize = 0): panelPos.y = rain shelter, 0 open sky .. 1 fully covered (a
    // canopy, a recess, a balcony above): sheltered paint gets no run-down streaks, only even fading and wear.
    // panelPos.x = the along-coordinate (wpos.x + wpos.z) of a pull handle on the piece, 0 for none: hand grime there.
    // panelPos.y above 1 = fully sheltered plus an edge mark: 2 on the rim of a sheet, 1 a few centimetres in, so the
    // rasteriser hands the shader the distance to the rim, where knocks take the paint off.
    // panelSize.y < 0 on MAT_PAINTED_METAL and MAT_DIRT picks a finish: FINISH_* below.
    float4 windowRect;                  // window opening inside the panel (m): x0, y0, x1, y1; all zero if none
};

struct MaterialGPU
{
    float3 tint;          int   texSet;        // albedo multiplier; TEXSET_* or -1 (flat colour = tint)
    float  tileMeters;    float roughScale;    float normalStrength; float metalness;   // metalness < 0: use arm.b
    float3 emissive;      uint  kind;          // emissive radiance (linear); kind: 0 opaque, 1 glass, 2 emissive, 3 sealant
};

// One description of a light, used by the runtime direct light, the visible emitter, the fog halo and the bake
// (src/shared/light_desc.h evaluates it identically in C++ and HLSL). Fields left zero keep the legacy behaviour:
// radius 0 = point source with the old 0.2 m clamp and material emission; axis 0 = bare, the same in all directions.
struct PointLight
{
    float3 pos;    float range;      // metres
    float3 color;  float intensity;  // linear colour; intensity: irradiance at 1 m toward the brightest direction = color * intensity
    uint   routing;                  // circuit, flicker selector, bake-anchor bit and capture-only mute bit
    float  indoor;                   // 1: inside a modelled interior. Outdoor lights (0) never light VF_INDOOR surfaces.
    float  shadowSlot;               // 0: unshadowed; n > 0: per-light shadow map n - 1 (reserved, engine)
    float  radius;                   // emitter radius (m): bulb, tube or lens. > 0: sphere falloff and emitter radiance from this light
    float3 axis;   float coneCos;    // shade or reflector: full intensity within acos(coneCos) of axis (unit); axis 0: bare
    float  outside;                  // fraction of the intensity that leaves outside the cone (opal glass, reflector spill)
    float  coneSoft;                 // width of the cone's edge in cosine (0: a 0.05 default)
    float  emitterTransmit;          // share of the emitter's radiance seen through its shade or lens (0: 1)
    float  shadeY;                   // world height (m) from which the shade applies; below it the light is bare.
                                     // An occluding slab's underside + 1 cm. 0: the shade applies everywhere (light_desc.h)
};

// The one shadowed point light (PointLight.shadowSlot = 1). Static light and geometry: the engine renders
// the six faces once after upload. Faces: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z (major axis of p - pos).
struct LampShadowGPU
{
    SW_ROW_MAJOR float4x4 viewProj[6];
    float3 pos;    float active;     // active = 0: no shadowed light, LampShadow() returns 1
    float  nearZ;  float farZ;  float texel; float pad;  // texel = 1 / face size
};

// Mirrored puddles: the one active water plane of this frame (docs/design/puddles-ppr.md). The engine fills it; all
// zero (pprGrid.w = 0) means the projection and resolve do nothing and every pixel stays as without the feature.
struct PprFrame
{
    float4 planeDisc;      // xyz = disc centre in world metres, y = the exact water level; w = visible radius (m)
                           // (SceneGeometry::PuddlePlane center and radius, unchanged)
    uint4  resolveBounds;  // receiver rectangle in full-resolution pixels: x0, y0, x1, y1 (x1, y1 exclusive)
    uint4  pprGrid;        // winner map width, height (PprGridDim), integer scale (PPR_SCALE), enabled (0 / 1)
};

struct FrameConstants
{
    SW_ROW_MAJOR float4x4 viewProj;
    SW_ROW_MAJOR float4x4 invViewProj;
    SW_ROW_MAJOR float4x4 sunViewProj;
    float3 cameraPos;     float time;          // seconds of Director scene time
    float3 sunDir;        float sunShadowSoftness; // sunDir points FROM the surface TOWARD the sun; softness = PCF radius in shadow texels
    float3 sunColor;      float skyIntensity;  // sun radiance; multiplier on the sky texture
    float3 fogColor;      float fogDensity;    // per metre
    float3 groundColor;   float fogHeightFalloff;
    float2 screenSize;    float exposure;      float age;          // age 0..1 drives reveal-threshold weathering
    float4 flicker;                            // four flicker channels 0..1 driven by the Director
    float  heroWindowOn;  uint lightCount;     float snowAmount; float grainStrength;
    float  frameIndex;    float vignette;      float wetness;    float skyRotation;  // radians around world up
    float4 lightSwitch;                        // levels 0..1 of channels 4..7 (x = hero, mirrors heroWindowOn)
    uint   debugView;     int debugLight;      float bloomBlend; float snowMapCellsPerM;   // DEBUG_*; debugLight >= 0 keeps only that light; bloomBlend: [post] bloom_blend (post_bloom.h); snowMapCellsPerM: 0 = no ground snow map
    // Every light with indoor >= 0.5 lies in [indoorLightBegin, indoorLightEnd) (CountLights, frame_setup.cpp;
    // begin == end: none). Loops that can only use indoor lights walk this span and keep their own indoor test, so
    // the result does not depend on the light order: only iterations over outdoor lights are saved (perf.md).
    uint   indoorLightBegin; uint indoorLightEnd; float snowMapX0; float snowMapZ0;   // snowMap*: world x, z of texel (0, 0)'s corner (SLOT_SNOW_GROUND)
    PprFrame ppr;                              // mirrored puddles; keep it last (offset checked below, C++ and HLSL)
};

// FrameConstants layout, checked on both sides: C++ with offsetof below, HLSL with sizeof (DXC, HLSL 2021). ppr is the
// last member and 16-byte aligned, so size - sizeof(PprFrame) is its offset in either language. The engine's constant
// slot is 512 bytes (renderer.h kConstantStride); 80 bytes remain after this.
#define FRAME_CONSTANTS_SIZE 432
#define FRAME_CONSTANTS_PPR_OFFSET 384
#ifndef __cplusplus
_Static_assert(sizeof(PprFrame) == 48, "PprFrame must be 48 bytes");
_Static_assert(sizeof(FrameConstants) == FRAME_CONSTANTS_SIZE, "FrameConstants size differs from the C++ side");
_Static_assert(sizeof(FrameConstants) - sizeof(PprFrame) == FRAME_CONSTANTS_PPR_OFFSET, "FrameConstants.ppr offset");
#endif

struct DrawConstants
{
    uint pass;   // 0 shadow, 1 main, 2 sky, 3 post, 4 bloom HDR->1/4, 5 bloom 1/4->1/16, 6 transparent, 7 lamp shadow face,
                 // 8-9 mirrored puddles, 10 resolve opaque (msaa), 11 resolve and composite transparent (msaa)
    uint a;      // pass 7: face index 0..5
    uint b;
    uint c;
};

// A continuous cast band (the plinth, a porch's cheek walls) has no panel of its own: ShadePanelScan crossfades seeded
// crops along it instead of framing one panel. One predicate for the shader and geomtest, so they cannot drift apart.
// A VF_FACADE band vertex carries the marker panelSize = (FACADE_BAND_MARK, FACADE_BAND_MARK); geomtest's
// facade_panel accepts no other facade vertex without a panel.
#define FACADE_BAND_MARK 0.01f
#ifdef __cplusplus
inline bool IsFacadeBand(float2 size) { return size.x < 0.1f; }
#else
bool IsFacadeBand(float2 size) { return size.x < 0.1; }
#endif

#ifdef __cplusplus
static_assert(sizeof(Vertex) == 112, "Vertex must be 112 bytes");
static_assert(sizeof(MaterialGPU) == 48, "MaterialGPU must be 48 bytes");
static_assert(sizeof(PointLight) == 80, "PointLight must be 80 bytes");
static_assert(offsetof(PointLight, shadeY) == 76, "PointLight.shadeY is the last float (the former pad)");
static_assert(sizeof(LampShadowGPU) == 6 * 64 + 32, "LampShadowGPU layout");
static_assert(sizeof(FrameConstants) % 16 == 0, "FrameConstants must be 16-byte aligned");
static_assert(sizeof(PprFrame) == 48, "PprFrame must be 48 bytes");
static_assert(sizeof(FrameConstants) == FRAME_CONSTANTS_SIZE, "FrameConstants size (also checked in HLSL)");
static_assert(offsetof(FrameConstants, ppr) == FRAME_CONSTANTS_PPR_OFFSET, "FrameConstants.ppr offset");
static_assert(offsetof(FrameConstants, ppr) + offsetof(PprFrame, resolveBounds) == 400, "ppr.resolveBounds offset");
static_assert(offsetof(FrameConstants, ppr) + offsetof(PprFrame, pprGrid) == 416, "ppr.pprGrid offset");
static_assert(SLOT_SCENE_HDR_UAV < SLOT_COUNT, "descriptor heap too small for the reserved slots");
static_assert(SLOT_SCENE_DEPTH_MS < SLOT_TEXSET_BASE, "the fixed slots sit below the texture sets");
} // namespace sw
#endif

#endif
