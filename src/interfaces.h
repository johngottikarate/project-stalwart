// interfaces.h - CPU-side contracts between the engine, geometry and director tracks.
// Owned by the coordinator. Tracks implement these; they do not change them.
#pragma once
#include "shared/shader_shared.h"
#include "config.h"
#include <string>
#include <vector>

namespace sw {

// ---------------- Geometry track (src/geometry/*) ----------------
struct Mesh
{
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;   // triangle list, clockwise front faces (D3D default)
};

struct SceneGeometry
{
    Mesh mesh;                        // everything static, one buffer (mesh.indices: opaque triangles only)
    // Triangles of KIND_TRANSPARENT materials and VF_REAL_INTERIOR panes, indexing mesh.vertices.
    // Drawn after the sky with premultiplied alpha and depth test only; they cast no sun shadow and
    // do not occlude the ambient-visibility bake.
    std::vector<uint32_t> transparentIndices;
    std::vector<PointLight> lights;   // street lamps, stairwell tubes, entrance bulbs
    // Precomputed lighting uploaded to SLOT_BAKE as is. Layout: shaders/bake.hlsli and src/geometry/light_bake.*
    // (element 0 is the header). Empty: the shaders use their runtime approximations.
    std::vector<float4> bake;
    float3 boundsMin, boundsMax;      // for fitting the sun shadow frustum
    // Named points the Director can aim at (e.g. "hero_window", "entrance_2", "playground").
    struct Marker { std::string name; float3 pos; float3 normal; };
    std::vector<Marker> markers;

    // Flat standing water that a planar reflection can mirror (docs/design/puddles-ppr.md). CPU only: the engine picks
    // the one active plane ([ppr] plane) and sends it as FrameConstants.ppr.planeDisc. The track that builds a water
    // disc pushes its record together with the mesh, from the same numbers. Empty: no puddle can reflect.
    //   id      stable across runs with the same data/scene.cfg (e.g. "entrance_2_approach"); unique in the scene
    //   center  disc centre; center.y is the exact water level the mesh was built at (world metres)
    //   radius  the visible water disc's radius (metres), not the settled dip's
    struct PuddlePlane { std::string id; float3 center; float radius = 0; };
    std::vector<PuddlePlane> puddles;

    // The ground's snow from its causes (src/geometry/street_snow.*), uploaded to SLOT_SNOW_GROUND as RGBA8_UNORM with
    // these mips (mip 0 first, width x height texels, row-major, x fastest). Texel (i, j) covers world
    // x0 + [i, i + 1) / cellsPerM, z0 + [j, j + 1) / cellsPerM. Empty mips: no map (the shader keeps its old ground path).
    struct SnowGround { float x0 = 0, z0 = 0, cellsPerM = 0; uint32_t width = 0, height = 0; std::vector<std::vector<uint32_t>> mips; };
    SnowGround snowGround;

    // Semantic layout for validation tools (world metres). The engine ignores it.
    // Box kinds: "room", "furniture", "appliance", "fixture", "clearance" (must stay empty: walking space,
    // door and drawer swings, chair pull-out), "parking_bay", "bin_area", "snow_store", "play_area".
    struct LayoutBox { std::string name, kind; float3 center, halfExtent; float yawDegrees = 0; };
    // Path kinds: "walk" (resident on foot), "accessible" (pram / wheelchair), "car", "refuse_truck",
    // "fire_access". points run along the centreline on the ground; width and clearHeight give the swept envelope.
    struct LayoutPath { std::string name, kind; std::vector<float3> points; float width = 0, clearHeight = 0; };
    std::vector<LayoutBox> layoutBoxes;
    std::vector<LayoutPath> layoutPaths;
};

// Builds the courtyard scene from the [block.*], [scenery] and [weather] sections.
// Bakes per-vertex ambient visibility (Vertex.ao) before returning.
SceneGeometry BuildScene(const Config& cfg);
SceneGeometry BuildScene(const Config& cfg, uint32_t droppedCircuit);

// ---------------- Director track (src/director/*) ----------------
struct InputState
{
    bool forward = false, back = false, left = false, right = false, up = false, down = false;
    bool fast = false;              // shift
    float mouseDX = 0, mouseDY = 0; // pixels since last frame while the right button is held
    bool toggleFreeRoam = false;    // F (edge-triggered)
    bool nextShot = false, prevShot = false; // N / B (edge)
    bool togglePause = false;       // Space (edge)
    float ageDelta = 0;             // [ and ] held: -1 / +1 per second
    bool toggleHero = false;        // H (edge)

    // Xbox controller (XInput, first connected pad), added on top of keyboard/mouse.
    // Analog values are dead-zoned and rescaled by the engine to -1..1 (0 when idle).
    // Mapping (engine fills these; director consumes them):
    //   left stick  -> moveX (strafe right +), moveY (forward +)
    //   right stick -> lookX (turn right +), lookY (look up +)
    //   RT - LT     -> rise (up +)
    //   left stick click -> fast   Y -> toggleFreeRoam   RB/LB -> nextShot/prevShot
    //   Start (Menu) -> togglePause   X -> toggleHero   D-pad left/right -> ageDelta -1/+1
    float moveX = 0, moveY = 0;
    float lookX = 0, lookY = 0;
    float rise = 0;
    bool  padConnected = false;
};

struct CameraState
{
    float3 pos;
    float3 target;
    float  fovYDegrees = 50.0f;
};

class Director
{
public:
    // Reads [director] and every [shot.*] section, and resolves marker names against the scene.
    void Load(const Config& cfg, const SceneGeometry& scene);
    // realDt = wall-clock seconds since last frame. Scene time advances separately (pause, rate).
    void Update(double realDt, const InputState& in);
    // Jump straight to shot index at local time t (screenshot mode).
    void Seek(int shotIndex, double shotTime);

    CameraState Camera() const;
    float  SceneTime() const;       // FrameConstants.time
    float  Age() const;             // 0..1
    float4 Flicker() const;         // four channels 0..1
    float  HeroWindowOn() const;    // 0..1
    float  FogDensityScale() const; // per-shot multiplier on the configured fog
    std::string Status() const;     // one line for the window title
    int ShotCount() const;

    struct Impl;
    Impl* impl = nullptr;
    Director();
    ~Director();
    Director(const Director&) = delete;
    Director& operator=(const Director&) = delete;
};

} // namespace sw
