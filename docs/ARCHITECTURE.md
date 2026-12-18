# Stalwart: architecture and track ownership

Stalwart is an original real-time DirectX 12 scene: a nine-storey precast concrete panel block in a
microdistrict courtyard on a late-winter evening. The design draws on a static study of NVIDIA's
2000–2007 demos (`../study/REPORT.md`). No code, text, names or assets come from those demos. Surface
textures and the sky are CC0 photo scans from Poly Haven (`assets/third_party/polyhaven/CREDITS.md`).

## Study ideas, rebuilt here

| Study mechanism (REPORT.md) | Stalwart feature | Track |
|---|---|---|
| Time Machine reveal-time aging | Per-pixel weathering thresholds (seam damp, rust runs under sills and railings, spalling, ground damp) evaluated against one `age` clock | shading + geometry (panel-local attributes) |
| Ogre per-vertex occlusion cache | Ambient visibility baked per vertex at load (`Vertex.ao`) by ray casting the generated block | geometry |
| Last Chance Gas soft shadow windows | Low sun with wide, soft filtered shadows; softness exposed as data | engine (shadow pass) + shading (filtering) |
| Director with its own clock | Shot list in data, a scene clock separate from wall time, pause, free-roam as a separate input mode, timed events (hero window, flicker) | director |
| Data-driven scene format (top mechanism 1) | `data/scene.cfg` drives the block, materials, lights, weather and shots; fixed descriptor slots bind resources | all |

## Contract (coordinator-owned, do not edit without the coordinator)

- `src/shared/shader_shared.h`: vertex layout, material ids, flags, descriptor slots, constant buffers. It is shared by C++ and HLSL.
- `src/interfaces.h`: `Mesh`, `SceneGeometry`, `BuildScene()`, `InputState`, `CameraState` and `Director`.
- `src/config.h/.cpp`: the INI reader for `data/scene.cfg`.
- `CMakeLists.txt`: the build. Folders are globbed, and each `shaders/*.hlsl` is compiled with DXC to `build*/shaders/<name>.<vs|ps>.cso`, or, for compute entries, to `<name>.<Entry>CS.cso`.

## Tracks and file ownership

| Track | Owns | Delivers |
|---|---|---|
| engine | `src/engine/**`, `[render] [sky] [sun] [fog] [textures] [material.*]` keys | Window, D3D12 device, swapchain, descriptor heap, texture and HDR loading with mips, shadow, main, sky and post passes, input, `--shot` screenshot mode |
| geometry | `src/geometry/**`, `tools/geomtest.cpp`, `[block.*] [scenery] [weather]` keys | `BuildScene()`: panel block generator, far block, courtyard, trees, lamps, playground, markers, baked AO |
| shading | `shaders/**` | `scene.hlsl`, `shadow.hlsl`, `sky.hlsl`, `post.hlsl` (+ `.hlsli` includes) |
| director | `src/director/**`, `tools/directortest.cpp`, `[director] [shot.*]` keys | `Director`: shot timeline, camera interpolation, marker targets, free-roam, events |

Each track writes its report to `docs/agent-reports/<track>.md`.

## Conventions

- Right-handed math is avoided. The engine uses DirectXMath left-handed functions (`XMMatrixLookAtLH`, `XMMatrixPerspectiveFovLH`) with +Y up, and depth is reversed-Z off (standard 0 near → 1 far).
- Front faces wind clockwise when seen from outside, which is the D3D default. Back-face culling is on for opaque geometry.
- Matrices are stored row-major and multiplied as `mul(float4(p,1), viewProj)` in HLSL.
- Shader stages: `VSMain` / `PSMain`, compiled as SM 6.6, so the HLSL can use `ResourceDescriptorHeap[SLOT_*]`. A depth-only shader must not contain the text `PSMain` anywhere. Compute shaders declare `void <Entry>CS(` entry points (no `VSMain`), and each one builds to `<name>.<Entry>CS.cso` at cs_6_6 (`reflect_plane.hlsl`: `ProjectCS`, `ResolveCS`).
- Shader files are found at runtime in `<exe dir>/shaders/`. Data and assets are found by walking up from the exe until `data/scene.cfg` exists.

## Controls

| Action | Keyboard / mouse | Xbox controller (XInput) |
|---|---|---|
| Toggle free-roam | F | Y |
| Toggle borderless fullscreen | F11 | none |
| Move | WASD | left stick |
| Look | hold right mouse button + move | right stick |
| Down / up | Q / E | LT / RT |
| Fast | Shift | left stick click |
| Next / previous shot | N / B | RB / LB |
| Pause scene time | Space | Menu (Start) |
| Age the building less / more | [ / ] | D-pad left / right |
| Toggle the hero window | H | X |
| Quit | Esc | none |

XInput is used only inside `src/engine/`. A console port would replace it with GameInput there, and the
director would see the same `InputState`.

## Console-readiness goals

- Keep platform code (Win32, DXGI swapchain, XInput, WIC) inside `src/engine/`.
- Keep the frame budget comfortable for Xbox Series S, the lower-end console.
- Console builds need ID@Xbox enrolment, the GDK with Xbox Extensions (GDKX) and a retail console activated as a dev kit (XRAD). The public GDK targets PC only.

## Build

From `stalwart/`, in a shell with `vcvars64.bat` from VS Build Tools 2026:

```
cmake -S . -B build -G Ninja
cmake --build build
build\stalwart.exe                          # windowed, Director running
build\stalwart.exe --shot 2 --time 9 --out shot2.png   # render one frame to PNG and exit
```
