# Engine track report

## What was built

A C++20 Win32 + D3D12 engine in `src/engine/`. It uses no third-party code: only DirectXMath, WIC and XInput.

- **Entry / modes** (`main.cpp`): finds the project root by walking up from the exe until `data/scene.cfg` exists, and loads the config with `sw::Config`.
  - Windowed loop: the title is `Director::Status()`, plus fps, GPU ms and "pad" when a controller is connected.
  - `--shot N --time T --out f.png [--width W --height H] [--warmup K] [--novsync]`: the window stays hidden. It calls `Director::Seek`, then runs K frames (default 4). Each frame calls `Update(0, {})`. The last backbuffer is read back and written to PNG through WIC (24-bit). Exit code is 0 on success and 1 on any failure.
  - Errors go to `stalwart.log` next to the exe and to stderr. Windowed mode also shows a message box.
- **Startup**: the 12 PNGs and the sky HDR are decoded on up to 8 worker threads. This overlaps with device/PSO creation and `BuildScene`. Startup takes about 0.93 s in total (about 0.84 s for the images).
- **Window and input** (`window.cpp`): implements the keyboard/mouse mapping in `InputState` exactly:
  - WASD to move, Q/E for down/up, Shift for fast.
  - Mouse deltas only while the right button is held (with mouse capture).
  - F, N, B, Space and H are edge-triggered for one frame. Key repeat is ignored.
  - `[` / `]` set `ageDelta` -1/+1. Esc quits.
  - All held keys are cleared when the window loses focus.
- **Xbox controller** (`input_pad.cpp/.h`, XInput; no XInput types outside these files):
  - Polls the first connected pad (slots 0..3). Disconnected slots are rescanned only every 2 s.
  - Sticks use a radial dead zone (`XINPUT_GAMEPAD_LEFT/RIGHT_THUMB_DEADZONE`). The remainder is rescaled to 0..1 with direction kept, then squared for fine aiming.
  - Mapping:
    - left stick → `moveX` (right +) / `moveY` (forward +)
    - right stick → `lookX` (right +) / `lookY` (up +)
    - RT − LT → `rise` (trigger threshold dead zone, 0..1 each)
    - left-stick click → `fast` (held)
    - Y → `toggleFreeRoam`, RB / LB → `nextShot` / `prevShot`, Start (Menu) → `togglePause`, X → `toggleHero`. These are edge-triggered for one frame.
    - D-pad left/right → `ageDelta` −1/+1, added to the keyboard value and clamped to −1..1.
  - Booleans are keyboard OR pad. Buttons already held when the pad connects do not fire.
  - `padConnected` reflects the pad state.
- **D3D12** (`renderer.cpp`):
  - Device: the first high-performance hardware adapter with FL ≥ 12_0 and SM 6.6. The log shows RTX 5070, FL 12_2, binding tier 3.
  - The debug layer is enabled only if `D3D12GetDebugInterface` succeeds. It fails silently on this PC.
  - Swapchain: flip-discard, 3 × `R8G8B8A8_UNORM`, with per-frame allocators and fences, resize and minimize handling.
  - Heaps: one shader-visible heap with the fixed `SLOT_*` layout. Unused slots hold null SRVs.
  - Root signature 1.1 with `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`: b0 root CBV, b1 four root constants, static samplers s0/s1/s2 exactly as specified (s2 uses a white border, so outside the map counts as lit).
  - Targets: HDR `R16G16B16A16_FLOAT`. Depth and the 4096² sun map are `R32_TYPELESS` (D32 DSV + R32 SRV).
  - Buffers: `StructuredBuffer<Vertex>` (stride 112), `R32_UINT` index buffer, materials and lights (always ≥ 1 element).
  - All static data goes through one upload buffer.
  - Timestamp queries per pass.
- **Passes**: shadow (VS only, cull none, DepthBias / SlopeScaledDepthBias from `[render]`) → scene (LESS, cull back, clockwise front faces) → sky (fullscreen triangle, LESS_EQUAL, no depth write) → post (HDR + depth in shader-resource state → backbuffer). `pass` is 0/1/2/3. The scene and shadow passes are each one `DrawIndexedInstanced`.
- **Images** (`image_io.cpp`):
  - PNGs are converted by WIC to 32bppRGBA (8-bit sources) or 64bppRGBA (16-bit sources). This is an integer conversion with no gamma change.
  - CPU box-filter mips. Albedo mips are filtered in linear light and stored as `_SRGB`.
  - Own Radiance reader for the sky: flat, old-style RLE and new-style RLE scanlines. Output is `R16G16B16A16_FLOAT` with a full mip chain.
- **FrameConstants** (`frame_setup.cpp`):
  - Camera: `XMMatrixLookAtLH` + `XMMatrixPerspectiveFovLH(0.1, 1500)`.
  - Sun: direction from azimuth/elevation. The ortho projection is fitted to the `SceneGeometry` bounds and texel-snapped.
  - Every other field comes from `[render] [sky] [sun] [fog] [weather]` and the Director.
  - Materials are parsed from the `[material.*]` sections in file order.
- **Dev stubs** (`dev_stubs.cpp`): the whole file is inside `#ifdef SW_DEV_STUBS`. It holds a stub panel-block scene and an orbit-camera Director. Defining `SW_DEV_REAL_DIRECTOR` keeps the stub scene but links the real Director.

Files: `src/engine/{main,window,input_pad,renderer,image_io,frame_setup,log,dev_stubs}.cpp`, the matching `.h` files, `common.h`, and `dev_shaders/*.hlsl(i)`. The dev shaders are throwaway test shaders, compiled by hand into the build directory and not part of the CMake build.

`scene.cfg` change: I added `[render] shadow_depth_bias = 1500` and `shadow_slope_bias = 1.25`. Both are read with those defaults if missing.

## Verification

- Build: `build-engine` with `-DSW_DEV_STUBS=ON`. It compiles with zero warnings at /W4, and so does `build-engine/realdir` (stub scene + the director track's real Director).
- `stalwart.exe --shot 0 --time 1 --out build-engine\test.png` exits with code 0. The PNG shows the shading track's real shaders on the stub scene: textured precast facade, lit and curtained windows with interiors, sky HDR, fog, a lamp glow, grain and vignette.
- Shadow test: a scratch `build-engine/devtest/data/scene.cfg` with the sun behind the block. The block's shadow fell cleanly across the courtyard.
- Real Director shots 0, 2 and 4 render correctly. Shot 2 is the hero window, framed on the marker.
- Error paths work: a bad `--shot` or an unknown argument gives exit code 1 and a message on stderr.
- Windowed run: resize, minimize/restore and close all work, with exit code 0. It ran at 180 fps, which is vsync on this monitor.
- **Frame time** (stub scene, real shaders, 1600×900, average of 300 frames): GPU 0.93 ms in total (shadow 0.04, scene 0.29, sky 0.02, post 0.59). CPU is about 0.9 ms per frame including the fence wait. This needs re-measuring with the real geometry.

## Known issues / notes

- I have not tested the XInput path with a physical controller. It compiles and degrades to "no pad".
- The sun frustum fits all of `SceneGeometry` bounds. If geometry adds a very large ground plane or far scenery, shadow resolution drops. That is about 5 cm per texel for the 140×160 m courtyard plus the far block.
- Thin poles (10–15 cm) cast only faint shadows when `softness_texels = 6`.
- cmd and PowerShell do not wait for a GUI-subsystem exe. To get the exit code, use `Start-Process -Wait -PassThru` or Git Bash.
- The debug layer is enabled whenever it is installed, including in release builds.
- With `SW_DEV_STUBS=ON` and the director sources present, the stub `Director` wins at link time. Use `SW_DEV_REAL_DIRECTOR` to get the real one.

## Contract requests

- None blocking.
- Suggestion: `Config::Load` opens the path through a narrow `std::ifstream`. A project path with non-ASCII characters would fail. The engine passes UTF-8.

## F11 fullscreen

F11 uses the monitor's full desktop rectangle and removes the window frame. The second press restores the saved Win32 window placement, including its maximized state. The renderer uses the usual resize path and releases its old size-dependent resources before recreating them.

The Windows integration build and all 12 registered tests passed. Three native transitions filled the exact 3840×2160 monitor and restored the previous window bounds. Holding F11 did not toggle on key repeat. A separate transition restored the maximized window. These checks used the current display setup.

## Ingenuity

- **Reuse:** F11 goes through the same `Renderer` resize path as an ordinary window resize, so size-dependent resources have a single lifetime and release point. The engine's capture mode (`--shot`/`--time`/`--view`/`--camera`/`--out`) and per-pass GPU timers (`kTimedRenderPasses`) are what `tools/rendertest.py`, `tools/review/captures.py` and `tools/review/perf.py` use. Every track's determinism hashes and timings rest on them.
- **Shortcut:** F11 uses a borderless window instead of exclusive fullscreen, on purpose: Win32 restores the exact placement (maximized state included) and alt-tab is instant. It breaks when a weaker GPU (Series S) needs a lower display resolution. Borderless always renders at desktop size, 3840×2160 here, so it will need render scaling.
- **How did they:** nothing yet in F11 itself. It is careful, ordinary Win32 work, checked by three transitions on a 3840×2160 monitor. Follow-up: dynamic render scaling, so 4K fullscreen keeps a console frame budget. The engine's real trick is startup: the 12 PNGs and the sky HDR decode on up to 8 threads while the device, the pipeline states and `BuildScene` are created, about 0.93 s in total.
