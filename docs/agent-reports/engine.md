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
- **Xbox controller** (`input_pad.h` + `pad_map.h`, read through XInput; see "Controller behind one interface" below; no native input type outside the `pad_*` back ends):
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
  - The debug layer is off unless asked for: `--d3d-debug [on|gpu|off]` or `[render] d3d_debug = off | on | gpu` (`gpu` adds GPU-based validation). When on, its messages and DXGI's go to `stalwart.log`, ending with the count line `D3D12 debug: N errors, M warnings, ...` (`src/engine/d3d_debug.*`, section "D3D12 debug layer: opt-in, into the log" below).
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

Files: `src/engine/{main,window,renderer,image_io,frame_setup,log,dev_stubs}.cpp`, the matching `.h` files, `common.h`, the input and platform back ends (`input_pad.h`, `pad_map.h`, `pad_xinput.*`, `pad_gameinput.*`, `platform.h`, `platform_win32.cpp`, `platform_gdk.cpp`, `platform.cmake`, `MicrosoftGame.config.in`), and `dev_shaders/*.hlsl(i)`. The dev shaders are throwaway test shaders, compiled by hand into the build directory and not part of the CMake build.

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
- The debug layer is off by default since 2026-12-18 (`--d3d-debug` turns it on). Before that it was on whenever Windows Graphics Tools were installed, which they now are, so every run would have paid for it.
- With `SW_DEV_STUBS=ON` and the director sources present, the stub `Director` wins at link time. Use `SW_DEV_REAL_DIRECTOR` to get the real one.

## Contract requests

- None blocking.
- Suggestion: `Config::Load` opens the path through a narrow `std::ifstream`. A project path with non-ASCII characters would fail. The engine passes UTF-8.

## F11 fullscreen

F11 uses the monitor's full desktop rectangle and removes the window frame. The second press restores the saved Win32 window placement, including its maximized state. The renderer uses the usual resize path and releases its old size-dependent resources before recreating them.

The Windows integration build and all 12 registered tests passed. Three native transitions filled the exact 3840×2160 monitor and restored the previous window bounds. Holding F11 did not toggle on key repeat. A separate transition restored the maximized window. These checks used the current display setup.

## Controller behind one interface; GDK port paused (2026-12-17)

Request (coordinator): put the controller behind one interface, add `STALWART_PLATFORM = win32 | gdk_desktop | gdk_xbox` and a `MicrosoftGame.config` template with a placeholder identity, then build `gdk_desktop` on the public GDK 2610.0.9661.

**Owner decision, the same day:** "go with PC only for now, stop the PC GDK build", then "get this to a working Windows build; the code quality has to be very good". GDK work stopped. The win32 build is finished and verified below. The `gdk_*` files stay in place, isolated behind `STALWART_PLATFORM`, and are not extended.

### What changed

- **One mapping.** `src/engine/pad_map.h` is the single place for everything a player feels:
  - the radial dead zones: XInput's 7849 / 8689 / 30, kept in normalized units;
  - the squared response curve;
  - edge detection and "no edges for buttons held at connect";
  - the button bindings and the merge with keyboard/mouse (`PadMapper`).

  It is header-only and includes no Windows headers.
- **Back ends only read hardware.** `pad_xinput.h` (`PadStateFromXInput`) is a pure translation to `PadState`. `pad_xinput.cpp` is the `PadReader`: the old slot scan with its 2 s rescan, moved unchanged. `input_pad.h` keeps the `Gamepad` API (`Poll`, `Apply`, `Connected`), so the input code in `main.cpp` did not change. `input_pad.cpp` is gone; its logic now lives in those two places.
- **Process runtime hook.** `platform.h` declares `PlatformRuntime`, created in `wWinMain` around `Run()`.
  - On win32 (`platform_win32.cpp`) it does nothing; the log only gains the line `platform: win32 (XInput)`.
  - It exists so a GDK back end can bracket the process with `XGameRuntimeInitialize` / `XGameRuntimeUninitialize` without touching `main.cpp` again.
- **CMake.** `src/engine/platform.cmake` is included by one line in `CMakeLists.txt`. It removes from the engine glob the back ends this platform does not use.
  - For win32 it links `xinput`, exactly as before.
  - The GDK lookup (registry, include path, `MicrosoftGame.config`, identity cache entries) runs only inside the `gdk_desktop` branch. A fresh default configure creates no GDK cache entry, and nothing in `build.ninja` mentions the GDK.
- **Isolated, not extended (GDK).** These files are compiled only with `-DSTALWART_PLATFORM=gdk_desktop`:
  - `pad_gameinput.h/.cpp` and `platform_gdk.cpp`;
  - `MicrosoftGame.config.in`, with a placeholder identity and no TitleId/MSAAppId.

  `gdk_xbox` stops at configure time, with the reason given (GDKX needs ID@Xbox).

### Measurements (win32)

| Budget | Target | Measured |
| --- | --- | --- |
| `build-eng`, fresh configure + full rebuild | /W4, 0 warnings | 0 warnings, 47 objects |
| `run_tests.py build-eng` | all pass | 16/16 (15 + new `padtest`) |
| rendertest shot (shot 2, t 10.5, 1280×720, warm-up 2 and 5): new exe vs pre-split exe | byte-identical | identical: sha256 `975ccad7ece50f86…` in 8/8 captures (both exes, 2 rounds, warm-up 2 and 5) |
| new mapping vs legacy `input_pad.cpp` | analog ≤ 1e-6, identical buttons | max 3.58e-7, 0 boolean mismatches over 6,170,017 states |

**Baseline exe.** The pre-split exe was built in the scratchpad from `git archive HEAD src/engine` plus the current `src/` and `shaders/`. Both exes rendered from one copied shader folder (`build-eng/cmp/`), so the fog and specular agents' live shader edits could not cause a false difference. Every launch held `handoff/live/GPU_BUSY`.

**What `tools/padtest.cpp` covers.** It is registered with `ci = 1` and runs in 0.6 s. Every frame goes through the legacy code, copied verbatim as `LegacyPad`, and through the new code, and the two `InputState`s are compared. The frames cover:
- every stick value on each axis, with the other axis on the dead-zone edges;
- 2,000,000 random stick pairs;
- all 65,536 trigger pairs;
- all 65,536 button words;
- 500,000 random frames with keyboard merges and disconnects.

**Planted faults it catches.** With LB/RB swapped in the XInput table, padtest fails. With the left dead zone used on the right stick, it fails with a max diff of 0.0171.

**Legacy behaviour.** I found no bug in the legacy mapping, and behaviour did not change. The ≤ 3.6e-7 differences are float rounding: the dead zone is now divided in normalized units instead of raw SHORT units.

**Measured once before the owner stopped the GDK work (dropped budgets, not re-run):**
- `gdk_desktop` built at /W4 with 0 warnings and rendered the same sha256 as win32 in 4/4 captures.
- XInput and GameInput gave the same `InputState` over 1,000,000 states.
- That run also found a real bug: `--view` inside an XML comment in `MicrosoftGame.config` made `XGameRuntimeInitialize` fail with `E_GAMERUNTIME_GAMECONFIG_BAD_FORMAT`. XML forbids `--` in comments. The template is fixed and checked against the GDK's `GameConfigSchema.xsd`.
- The GameInput comparison was then removed from padtest, so the default build compiles no GameInput code.
- `build-gdk` was not reconfigured after the final `platform.cmake` tidy-up. That tidy-up moved the identity cache entries into the `gdk_desktop` branch and renamed the source lists.

### References

- XInput to GameInput porting (device-free reading, float units) shaped `PadState`'s units and the reader/mapper split: https://docs.xbox.com/build/core-features/common/input/porting/input-porting-xinput
- `XINPUT_GAMEPAD` button bits and ranges: https://docs.xbox.com/reference/input/xinputongameinput/structs/xinput_gamepad
- `IGameInput::GetCurrentReading` and the pattern of locking onto the first device that answers (used by the paused GDK reader): https://docs.xbox.com/reference/input/gameinput/interfaces/igameinput/methods/igameinput_getcurrentreading
- `XGameRuntimeInitializeWithOptions` remarks: initialization is ref-counted, and an uninitialize while runtime objects are still alive is terminal. This is why `PlatformRuntime` outlives `Run()`. https://docs.xbox.com/reference/system/xgameruntimeinit/functions/xgameruntimeinitializewithoptions
- MicrosoftGame.config overview (a PC game may run without one; the identity comes from Partner Center): https://docs.xbox.com/build/core-features/common/game-config/MicrosoftGameConfig-Overview

### Contract requests (coordinator)

- `docs/tracks.json`: add `tools/padtest.cpp` to engine's `paths`, and `"tools/tests.cfg": ["test.padtest"]` to engine's `sections`.

  After that, `check_pr --track engine --head WORKTREE` lists only `CMakeLists.txt` for the engine. That file has the agreed `include(src/engine/platform.cmake)` line, plus `${SW_PLATFORM_*}` in place of `xinput` on the `stalwart` target. The coordinator lands it.
- `src/interfaces.h`: the `InputState` comment still says "XInput, first connected pad". It is still true for the PC build. Change it only if the GDK work resumes.

## Mirrored puddles: the engine half (2026-12-18, claude-3, branch `engine/ppr-passes`)

This adds pixel-projected reflection in one water disc (`docs/design/puddles-ppr.md`, "Passes" 2–5), on top of street's `PuddlePlane` records (#38) and specular's HDR alpha tags and `StillWaterSky` (#39).

### What
- **Format gate (`CheckPprSupport`).** It needs `TypedUAVLoadAdditionalFormats`, typed UAV load and store on RGBA16_FLOAT, and atomic min/max on R32_UINT. If any is missing, the feature stays off and the log says why, once. The RTX 5070 supports all of them.
- **Resources.** SceneHDR gets `ALLOW_UNORDERED_ACCESS` only when PPR is enabled at renderer creation, so the default build creates exactly the resource it did before. The winner map is R32_UINT at `PprGridDim(w) × PprGridDim(h)`: 800×450 at 1600×900 (1.44 MB), 1920×1080 at 4K (8.29 MB). Its UAV is in slot 24 and its SRV in slot 25, the HDR UAV in slot 26, plus one CPU-only descriptor for `ClearUnorderedAccessViewUint`. A size whose map does not fit `PprGridSupported` turns PPR off for that size only. Resize (F11) resets the map with the other size-dependent resources after `WaitIdle` and recreates it.
- **Pipelines.** `reflect_plane.ProjectCS` and `ResolveCS` run on the existing root signature. The b0 constants and b1 root constants are bound again with the compute calls (pass ids 8 and 9).
- **Frame order and states (`RecordPpr`), between sky and transparent:**
  1. Unbind the render targets. HDR goes from RENDER_TARGET to shader resource, depth from DEPTH_WRITE to shader resource.
  2. Clear the map (in UNORDERED_ACCESS) to `PPR_KEY_EMPTY`, then a UAV barrier.
  3. Dispatch `ProjectCS`, one thread per map texel.
  4. The map goes from UAV to shader resource; this transition orders the resolve after every `InterlockedMin`. HDR goes from shader resource to UAV.
  5. Dispatch `ResolveCS` over `resolveBounds` only.
  6. HDR back to RENDER_TARGET, depth back to DEPTH_WRITE, the map back to UAV for the next frame's clear. Rebind the scene's targets, then the transparent pass.
- **Timers.** The two new timers sit between "sky" and "transparent": "ppr project" (clear plus project) and "ppr resolve". When PPR is off they are recorded empty and read 0.
- **`ProjectCS`.** It uses only `ppr_shared.h` rules:
  - the representative pixel is picked from depth alone (`PprSourceValid`, `PprFootprintMask`, `PprPickRepresentative`), then dropped if its tag says emitter;
  - the point is mirrored with `PprReflectY` and kept only if `PprSegmentHitsDisc`;
  - it is projected with `viewProj`; w ≤ 0 and destinations outside the receiver rectangle are rejected;
  - the key is `InterlockedMin(PprPackKey(PprDepthRank(w), block))`.
- **`ResolveCS`.** It works on receiver-tagged pixels only. Each one must also reconstruct onto the plane, inside the disc, within a depth-derived tolerance (1 cm + 2e-5·d² m).
  - **Hole repair:** an empty cell takes a key from its 3×3 neighbours. Within 20 ranks (about 7 % in distance) the nearest wins; across a larger gap the farther one wins, so a hole never thickens a pole. Confidence for a repaired cell is 0.8.
  - **Source pixel:** the resolve repeats the depth-only pick on the source block, then fades with `PprEdgeFade`.
  - **Composite:** `HDR.rgb = max(HDR.rgb + conf · weight · (reflected − StillWaterSky(V)), 0)`.
  - **Debug view:** `--debug-view ppr_confidence` paints receivers green (own cell), yellow (repaired) or red (no source; the sky stays).
- **CPU side (`src/engine/ppr_frame.h`, header-only).** Three functions:
  - `ParsePprArg` reads `--ppr <plane-id>|off`, a new flag that overrides `[ppr]` for one run and is logged once. It lets one build be timed off and on through `review/perf/variants/<name>/args.txt`.
  - `FindPuddlePlane` looks up the plane.
  - `BuildPprFrame` fills `FrameConstants.ppr`: `planeDisc` from the record, `resolveBounds` (the disc's square projected, with 1 px of margin), and `pprGrid`. It returns all zero, so PPR is skipped, in these cases: no plane, renderer not ready, the material-isolation debug views, the camera at or below the water, or all corners behind the camera. If only some corners are behind the camera, the rectangle is the whole frame.

### Byte-identical gate (PPR off)
`lookdiff.py` at 1600×900 compares the final build with `--ppr off` against main 8607491 (`review/perf/look_ppr_passes/look.json`, `run_ppr_passes2.log`). `street_porch`, `entrance_approach`, `hero_closeup`, `interior_living` and `qa_gothic_facade_halo` all show max 0 and 0.0000 % changed. The coordinator re-renders all 21 review views.

### Captures (PPR on, `--ppr entrance_2_approach`, 1600×900)
- **Changed views, on against main:** `entrance_approach` 0.44 % of pixels (max 22), `qa_gothic_facade_halo` 0.23 % (max 14). Every changed pixel is inside the puddle; the bounding boxes are (1199, 599)–(1436, 681) and (1195, 825)–(1340, 899).
- **Unchanged views:** `street_porch` (the puddle is behind that camera, so the frame skips), `hero_closeup` and `interior_living`. I added no `[view.ppr_*]`: view sections are not engine-owned.
- **The puddle seen toward the door** (`--camera 14.2,1.7,-13.2,9.6,0.4,-4.3,60`, `review/engine/ppr/smoke_{off,on,conf}.png`, 3× crops `crop_*.png`):
  - The water shows the rusty door upside down, the canopy-lit wall beside it, the teal canopy post and the dark edges of the doorway.
  - The street-lamp glint above the puddle is unchanged.
  - Nothing reflects outside the disc's rim.
  - Brightness in sRGB: the door reads 176/134/86 in the scene and 96/67/48 in the reflection; the lit wall 193/173/148 against 135/109/82. That is about 0.26 in linear light, which is water's Fresnel at about 12° above the surface.
  - `ppr_confidence`: almost all green, a few thin yellow (repaired) streaks, and one red speck.
- **A 15° zoom on the same puddle** (`zoom_*.png`): the disc is all red, because the facade it would mirror is above the frame. The water keeps the sky and the image is identical to off. This is the screen-space limit, and it degrades the way the design intends.
- **What I looked for and did not see:** reflection outside the disc, a sliver through foreground geometry, a doubled bulb (emitters are dropped). Popping in a moving camera is not checked: these are fixed-time stills.

### Timing (`perfab.py`, RTX 5070, 3 views × 5 interleaved runs × 30 warm-up frames, idle-gated; `review/perf/ab/ppr_passes_{1600x900,3840x2160}.json`, `run_ppr_passes2.log`)
GPU "passes total" in ms (medians), the paired on−off delta, and the two PPR timers when on:

| 1600×900 | main | off | on | on − off | off − main | project + resolve |
|---|---:|---:|---:|---:|---:|---:|
| `street_porch` | 1.910 | 2.053 | 2.056 | +0.019 | +0.143 | 0.000 + 0.000 (skipped) |
| `entrance_approach` | 2.103 | 2.102 | 2.085 | −0.008 | −0.005 | 0.016 + 0.004 |
| `qa_gothic_facade_halo` | 1.991 | 2.170 | 2.100 | −0.083 | +0.181 | 0.016 + 0.004 |
| all 15 pairs | | | | **−0.008** (mean −0.021) | +0.028 (mean +0.067) | |

| 3840×2160 | main | off | on | on − off | off − main | project + resolve |
|---|---:|---:|---:|---:|---:|---:|
| `street_porch` | 5.549 | 5.589 | 5.577 | −0.012 | +0.018 | 0.000 + 0.000 (skipped) |
| `entrance_approach` | 5.830 | 5.785 | 5.976 | **+0.312** | −0.190 | 0.062 + 0.006 |
| `qa_gothic_facade_halo` | 6.169 | 6.179 | 6.269 | +0.090 | −0.052 | 0.061 + 0.005 |
| all 15 pairs | | | | **+0.060** (mean +0.123) | −0.037 (mean −0.072) | |

- **Budget (≤ 0.20 ms incremental at 1600×900): met.**
  - The two passes' own timestamps sum to 0.020 ms.
  - The pooled paired median of the whole frame is −0.008 ms.
  - The worst single view at 900p is `street_porch` at +0.019 ms, a frame that runs nothing.
- **4K:** the passes cost 0.067 ms. The projection is 1920×1080 threads with 4 depth loads each; the resolve covers only the puddle's rectangle.
- **Miss:** `entrance_approach` at 4K has a paired total median of +0.312 ms, while its two timers sum to 0.068 ms. The difference is beyond what the passes themselves record. The off−main column moves by up to ±0.19 ms with no PPR work at all, so I read it as noise, but I have not proven that. It is the number to re-check with more runs.
- **Worst case of the full-frame fallback:** an earlier staging of this branch resolved the whole frame whenever any corner was behind the camera (`review/perf/ab/old_stage/`). That cost 0.078 ms for the resolve at 4K and 0.015 ms at 900p on `street_porch`. The final code skips frames where all four corners are behind the camera; the full frame remains only when some corners are behind.

### Tests
- `pprframetest` (new, engine, `[test.pprframetest]`) runs 17 checks:
  - `--ppr`: off, an id, an empty value;
  - the plane lookup, including that an empty id never matches;
  - every skip rule;
  - 2,000 seeded cameras around `entrance_2_approach`, at 1600×900, 3840×2160 and 1279×721, against an independent double-precision pinhole camera (no DirectXMath). Every visible disc point (rim every 2°, 3 inner rings) lies inside `resolveBounds`, and a disc wholly on screen gets at most 3× its own box. 1,949 of the cameras see the disc; 49 get a full-frame rectangle.
- **Mutation self-check** (each fault reverted):
  - the projected square at half the radius: 1 failure, "every visible disc point lies inside resolveBounds";
  - never skipping a disc behind the camera: 1 failure.
- `run_tests` 20/20. Build `build-ppr-passes` with 0 warnings.
- **Determinism with PPR on.** `tools/rendertest.py` cannot run from a worktree (no assets) and is not in the registry, so I checked by hand with the same method: warm-up 2 against 7 gives the same sha256 for the puddle camera (`227414bf…`) and for `entrance_approach` (`b888af10…`) (`review/engine/ppr/det_*.png`). The `InterlockedMin` winner does not depend on thread order.

### References
- Cichocki, *Optimized pixel-projected reflections for planar reflectors*, SIGGRAPH 2017 Advances (https://advances.realtimerendering.com/s2017/PixelProjectedReflectionsAC_v_1.92_withNotes.pdf): scatter through the plane with `InterlockedMin` so the nearest source wins regardless of thread order, then a resolve that fills holes from neighbours. I kept its two-pass shape and the coverage limits (on-screen sources only).
- Microsoft, *Typed unordered access view loads* (https://learn.microsoft.com/en-us/windows/win32/direct3d12/typed-unordered-access-view-loads): loading RGBA16_FLOAT through a typed UAV is optional beyond a small set of formats and must be checked with `D3D12_FEATURE_FORMAT_SUPPORT` (`UAV_TYPED_LOAD`). That is the gate in `CheckPprSupport`.
- Microsoft, `ID3D12GraphicsCommandList::ClearUnorderedAccessViewUint` (https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-clearunorderedaccessviewuint): it needs the UAV both in the shader-visible heap (GPU handle) and in a non-shader-visible heap (CPU handle). Hence `pprCpuHeap_`.
- Génin, *Screen space planar reflections in Ghost Recon Wildlands* (https://remi-genin.github.io/posts/screen-space-planar-reflections-in-ghost-recon-wildlands/): at a hole, prefer the farther neighbour so foreground objects do not grow. My fill rule takes that idea, with the nearest kept when depths agree.

### Not verified
- **Debug layer: checked since (2026-12-18, coordinator claude-2).** With Windows Graphics Tools installed, the mirrored-puddle build `ee70b49` ran `entrance_approach` (`--ppr entrance_2_approach`, 1600×900) and 21 F11 fullscreen toggles (42 resizes) under the debug layer with 0 D3D12 errors, warnings or corruption messages, captured through OutputDebugString (`review/perf/d3d12debug/`). The same view under the new `--d3d-debug` also logs 0 (`review/perf/variants/dbg/out/on.log`).
- **F11 leaks: checked since (2026-12-18, coordinator claude-2).** VRAM stayed flat over 61 toggles, no leak (`review/perf/f11/`).
- **Motion.** No moving camera: popping and shimmer across a walk are not reviewed.
- **Resolution coverage.** Odd sizes are covered by `pprframetest` but were not rendered.
- **The 4K miss above.**

**Task log:** 2026-12-18 13:35 CT · claude-3 · engine · mirrored puddles: format gate, HDR UAV, winner map, ProjectCS/ResolveCS, barriers, timers, `ppr_confidence`, `--ppr`, `pprframetest`; enabled on `entrance_2_approach` · off byte-identical 5/5 views; passes 0.020 ms at 900p and 0.067 ms at 4K; pooled on−off −0.008 ms at 900p; pprframetest 17/17 with 2 mutations caught; run_tests 20/20

## D3D12 debug layer: opt-in, into the log (2026-12-18, claude-2 engine subagent, branch `engine/d3d-debug-optin`)

**Why.** `CreateDevice` turned the layer on whenever `D3D12GetDebugInterface` succeeded. Once the owner installed Windows Graphics Tools, that meant every play session, timing and rendertest paid the layer's CPU cost, and its messages went only to OutputDebugString, where no script and no log reader saw them.

**What changed.**
- Off by default. The startup line says which: `D3D12 debug layer off (use --d3d-debug)` or `D3D12 debug layer enabled[, GPU-based validation on][, DXGI debug on]`. If it is asked for but not installed, the log says so and the run goes on without it.
- `--d3d-debug [on|gpu|off]` (the value is optional, so `--d3d-debug --view x` works) overrides `[render] d3d_debug = off | on | gpu`. It follows the `--ppr` pattern: `EngineSettings::d3dDebug`, `ApplyD3dDebugArg`, then `RendererDesc::d3dDebug`. `gpu` calls `ID3D12Debug1::SetEnableGPUBasedValidation`.
- `D3dDebugLog` (`src/engine/d3d_debug.h/.cpp`) owns the layer for one device. It registers `ID3D12InfoQueue1::RegisterMessageCallback`, so each message is logged on the thread that raised it, in the layer's own words: `D3D12 WARNING #821 [EXECUTION]: ...`. Without `ID3D12InfoQueue1` (older runtimes), it drains `ID3D12InfoQueue` after each Present instead. The messages stored before the callback existed, from device creation, are drained once at `Attach`. DXGI's layer (swap chain, Present, resize) is turned on too, through `DXGI_CREATE_FACTORY_DEBUG`, and its queue is drained after each Present, for DXGI's own producer only, so nothing is counted twice.
- Each message id is logged at most 8 times, then counted only, so an error raised every frame cannot fill the log. The last line of every run with the layer on is `D3D12 debug: N errors, M warnings, C corruption, I info (D3D12 and DXGI; R repeats counted, not logged)`. Nothing breaks into a debugger, and the layer's own OutputDebugString output is unchanged, so the coordinator's capture method still works.
- `Renderer::debugLog_` is declared before every D3D12 object, so it is destroyed last. Messages raised while the renderer's objects are released are still counted, and the count line comes after them. A failure through `CheckDeviceRemoved` drains first, so the layer's explanation lands in the log above the error line.

**Verification** (`build-dbg`, exe and shaders staged in `review/perf/variants/dbg/`, `entrance_approach --time 10.5 --warmup 5 --width 1600 --height 900 --ppr entrance_2_approach`, holding `GPU_BUSY`; logs and PNGs in `review/perf/variants/dbg/out/`):

| Run | Startup line | Count line | CPU frame submission |
|---|---|---|---|
| no flag | `D3D12 debug layer off (use --d3d-debug)` | none | 1.37 to 1.49 ms |
| `--d3d-debug` | `... enabled, DXGI debug on` | `0 errors, 0 warnings, 0 corruption, 0 info` | 0.92 to 1.11 ms |
| `--d3d-debug gpu` | `... GPU-based validation on, DXGI debug on` | `0 errors, 0 warnings, 0 corruption, 1 info` (the layer's startup note) | 22.5 ms |
| planted fault, `--d3d-debug`, 20 frames | `... enabled, DXGI debug on` | `0 errors, 20 warnings, ... 12 repeats counted, not logged` | |

- **Planted fault.** A scratch exe cleared the sun shadow map to 0.999 instead of its creation clear value 1.0. Under `--d3d-debug`, `D3D12 WARNING #821 [EXECUTION]: ID3D12CommandList::ClearDepthStencilView: The clear values do not match ...` arrived through the callback during the frames (after `startup complete`): 8 lines, the last marked `(further repeats of this id are counted only)`, then the count line with 20 warnings for 20 frames. The same exe without the flag logged nothing. The fault was reverted and the exe deleted.
- A first planted fault did not fire, and rightly: a backbuffer barrier with before state `COPY_SOURCE` instead of `PRESENT` is legal, because a texture in `COMMON` is promoted implicitly to `COPY_SOURCE`.
- Pictures: no flag, `--d3d-debug` and the planted exe give the same sha256 (`92b3f298…`). GPU-based validation patches the shaders and moves 2 pixels by 1 level.
- Under 6 frames the CPU numbers are noise: the layer's cost shows up in GPU-based validation (about 16× here), not in this short a run. Timing runs should still leave it off, and now do by default.
- Build `build-dbg` with 0 warnings; `run_tests` 20/20.

**Not verified.** The drain fallback did not run: this Windows 11 runtime has `ID3D12InfoQueue1`, so only the callback path was exercised. The live-object report the layer writes when the device is finally released happens after `D3dDebugLog` lets go of the device, so it reaches the debugger only.

## Restart point

**Mirrored puddles (2026-12-18):** on by default since the second commit (`[ppr] enabled = 1`, `plane = entrance_2_approach`, the owner's hero disc). Two local commits on `engine/ppr-passes` (`../stalwart-ppr-passes`), not pushed. Variants `ppr_base`, `ppr_off` and `ppr_on` (`args.txt`) are in `review/perf/variants/` of the shared tree. Re-check the 4K `entrance_approach` delta with more runs.

**The GDK port is paused at phase 1 by the owner's decision (PC only, 2026-12-17).** The win32 build is done and measured (table above), and nothing is half-edited.

**D3D12 debug layer (2026-12-18):** one local commit on `engine/d3d-debug-optin` (`../stalwart-d3d-debug`), not pushed. Re-check with the four runs in the table above from `review/perf/variants/dbg/`.

To re-verify:

    tools\build.cmd build-eng
    python -I tools/run_tests.py build-eng

To resume the GDK later (only if the owner asks):
1. Configure `build-gdk` with `-DSTALWART_PLATFORM=gdk_desktop`. `build.cmd` fixes the configure arguments, so run this first configure by hand from a VS x64 prompt.
2. Re-run the gdk vs win32 capture comparison.
3. Restore an XInput-vs-GameInput check in a GDK-only test.

`gdk_xbox` needs ID@Xbox and GDKX.

## Ingenuity

- **Reuse:** one mapping feeds every platform. `pad_map.h` (`PadState` + `PadMapper`) is the only place dead zones, curves, edges and bindings live. A back end is a pure translation (`PadStateFromXInput`) plus a reader, so a later GameInput back end cannot drift from XInput's feel. The same header-only file lets `tools/padtest.cpp` run the new mapping beside the verbatim legacy code without the engine. The engine's capture mode (`--shot`/`--time`/`--out`) proved the split changed no pixel; `tools/rendertest.py` and the review tools rest on that mode too. Mirrored puddles: one depth-only pick (`PprRepresentative`, from `ppr_shared.h`) serves both passes, so the map stores 32 bits per block and the resolve recovers the exact source pixel without a second buffer. The swap subtracts specular's own `StillWaterSky`, so the street's record, the specular weight and the engine's passes meet in one equation. `BuildPprFrame` is header-only, so the engine and `pprframetest` run the same code. The new `--ppr` flag, with per-variant `args.txt`, times any build off and on without a rebuild. Debug layer: `D3dDebugLog` ends every `--d3d-debug` run with one grep-able line, `D3D12 debug: N errors, M warnings`, so any capture command, or a perf variant's `args.txt`, becomes a validation run with one flag and a script checks one line; the log keeps the layer's own message ids for the track that caused them. BC texture mips use the same `TextureData` row-layout helpers for cache validation and upload, and `bctest` calls the engine encoder directly. BC7 reuses the selected integer palette from `EncodeBc7` to accumulate mip-zero colour error without decoding the image again. The loader and `bctest` both use `ApplyScanColorFloor` to choose the uploaded format. The WARP fixture uses `StartupFiles` and `WriteStandIn` from assetcheck so the file preflight and the real startup probe consume the same asset requirements. Hardware and WARP now also bind the same transparent bytecode from `scene.transparent.ps.cso`, so the smoke test exercises the shipped shader. Anti-aliasing: one multisampled colour target serves the opaque scene and then the glass, and one tag rule (`aa_shared.h`) runs in the shader and in `aatest`. The reference frame, `--batch` and `--steady` were built for this but serve every track: a look batch needs one startup instead of thirty, and a timing carries its own noise.
- **Shortcut:** avoided the usual port shortcut of `#ifdef` blocks scattered through the engine. The platform split is whole files chosen in `platform.cmake`, and no engine file tests a platform macro. A default configure never touches the GDK. I also did not trust "byte-identical" against a moving tree: both exes rendered from one copied shader folder, because other agents were editing shaders between builds. Where it breaks: padtest proves the mapping, not the 2 s slot-rescan timing, which moved unchanged but is checked only by reading. No physical pad was moved through the new path. Mirrored puddles: reflections come from the screen only, so what is off screen or hidden falls back to the sky. Where it breaks: zoomed in on a puddle, the facade it should show is above the frame and the water shows sky (`zoom_on.png`). A camera standing at the disc's edge resolves the whole frame (4K: 0.078 ms). The reflected colour carries the fog of the source's own sightline, not the mirrored path. Debug layer: avoided both a debug-build-only switch (the owner's release exe can still be validated) and per-frame polling where the runtime has a callback. On purpose, each message id is logged 8 times and then only counted. Where it breaks: the 9th and later texts of one id are lost (the count stays), and the live-object report at the device's final release reaches the debugger only. Treating compressed rows as texel rows breaks on the 2×2 and 1×1 mip levels. The upload validates the block-row layout against the D3D12 footprint. The four-partition BC7 shortlist breaks on the packed asphalt snow, whose full-chain albedo measures 37.906 dB. The loader keeps its source mip chain based on its measured error. A WARP capability query alone would miss the first-frame fence timeout after real shader and texture initialization. The smoke probe exercises the real device and loader. Anti-aliasing: avoided a blur over the finished picture (it smears the scans) and a temporal method (it ghosts, and needs motion vectors the engine does not have). Where it breaks: an edge drawn inside a shader keeps its steps, and `aa_error.py` prints how much of the error that is.
- **How did they:** `padtest` compares 6,170,017 frames of legacy against new code in 0.6 s: max diff 3.58e-7, 0 button mismatches. Two planted faults prove it bites: swapped LB/RB fails, and the wrong right-stick dead zone fails with diff 0.0171. Before the owner paused the GDK work, the same split rendered the same sha256 on `gdk_desktop` in 4/4 captures. Startup still decodes the 12 PNGs and the sky HDR on up to 8 threads during device creation (about 0.93 s). Mirrored puddles: the passes cost what their timers say: 0.020 ms at 900p and 0.067 ms at 4K. The disc rectangle is checked against an independent pinhole camera on 2,000 seeded cameras, and two planted faults fail that test. Debug layer: a planted shadow-map clear at 0.999 produced 20 warnings in 20 frames, 8 logged and 12 counted, while the clean build logs 0; GPU-based validation costs 22.5 ms per frame of CPU against 1.4 ms off. `bctest` checks two-colour and gradient blocks, full scan chains and same-size source replacement. The runtime allocation log measures 304.0 MiB saved on the 14 texture sets. The BC7 check compares the fit error against independently decoded packed blocks. Noisy input retains RGBA8 and smooth input keeps BC7. The cache test reloads RGBA8 after a BC7 cache request. On WARP, the debug repro logged the original 10 s timeout and then safely exited after the bounded queue drain. The previous D3D12 in-flight-release error #921 disappeared. The all-adapter transparent specialization produced four identical hardware frames and reduced the hero-close-up transparent median by 0.023 ms. The local cold CI step completed in 49.888 s. Anti-aliasing: the 64-frame reference fixes what "right" is before any method is judged, so 4x is scored against the ideal picture and not against taste; off is byte-identical to main.

## BC5 normals and BC4 heights

The engine now encodes scan normals and displacement into BC5 and BC4 on a cache miss, after the PNG decoder has generated the mip chain. Each mip stores tightly packed 4×4 blocks. Edge texels extend into partial blocks, including the smallest mips. The uploader checks row sizes and row counts against D3D12 copy footprints before copying. Missing height maps still use the exact flat R16 placeholder.

BC5 stores two stereographic coordinates. The shader reconstructs the third component and feeds the tangent-space direction through the existing scan orientation. Direct XY storage was sensitive near the tangent plane on the two coarse snow scans. BC4 stores unsigned height and tests both palette interpolation rules. The encoder, including its endpoint search, is original C++. Both implementations reuse the existing atomic decoded-cache writer. The cache key combines a fingerprint of the source content, the decode version, the destination format and the encoder version. PNG decode and BC encoding are skipped on a cache hit.

### BC7 gate and fallback

The BC7 prototype tried a principal-axis mode 6 fit with least-squares endpoint refinement, followed by partitioned and rotated alternatives on higher-error blocks. The complete `asphalt_snow` albedo mip chain still measured **38.227 dB in sRGB and 39.132 dB in linear light**, below 40 dB in both units. This branch ships the approved BC4/BC5 fallback. Albedo and ARM retain their existing upload formats. The next BC7 pass needs to improve that asset before enabling colour compression. The full failing sample is recorded in `build-bc/bc-set6-full.log`.

### Format references

- The BC4 endpoint order determines the six- or eight-level palette. BC5 combines two unsigned scalar blocks. [Microsoft block compression reference](https://learn.microsoft.com/en-us/windows/win32/direct3d10/d3d10-graphics-programming-guide-resources-block-compression)
- BC7 endpoint precision, P-bits and index anchors determined the prototype bit layout and independent decoder. [Microsoft BC7 format reference](https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc7-format)
- The GPU uploader takes its row-size expectations from D3D12 copy footprints. [D3D12 GetCopyableFootprints](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device-getcopyablefootprints)

### First batch and look sheets

The paired variants use renderer baseline `69ef2e2`. The snow merge landed during the task. The printed texture-set VRAM is **1004.9 MiB main and 700.9 MiB fallback (1.43×, 304.0 MiB saved)**. With sky, the totals are 1026.2 and 722.2 MiB. The first empty-cache load prepared the textures in **0.838 s main and 12.014 s fallback**. The corresponding full startup times were 10.604 s and 17.083 s. Later runs show all 53 sourced images returned from cache and zero decodes.

The 1:1 sheets pair main and fallback at fixed scene time 10.5 s. Files are under `review/engine/sidebyside/bc-textures/`: `sheet_street_sidewalk.png`, `sheet_wall_2m.png` and `sheet_entrance_approach.png`. Owner judgment remains open.

### Second batch: paired timing and warm loads

Three interleaved pairs per view at 1600×900 on the RTX 5070. The table compares median GPU pass totals after 120 warm-up frames at scene time 10.5 s. The target was a delta of 0 ms or less.

| View | Main (ms) | BC4/BC5 (ms) | Delta (ms) |
| --- | ---: | ---: | ---: |
| `street_overview` | 2.589 | 2.559 | -0.030 |
| `entrance_approach` | 1.830 | 1.716 | -0.114 |
| `street_sidewalk` | 1.772 | 1.768 | -0.004 |
| `wall_2m` | 1.521 | 1.553 | +0.032 |

`wall_2m` exceeded the GPU target in the median. Its paired deltas have both signs, so these samples give limited precision for that view. The other three medians were lower. Raw samples are in `review/engine/sidebyside/bc-textures/timing-1600x900.json`.

| Warm metric, median of 12 runs per build | Main | BC4/BC5 |
| --- | ---: | ---: |
| Texture worker ready | 68.5 ms | 76.0 ms |
| Texture upload | 205.5 ms | 151.5 ms |
| Full startup | 7872.5 ms | 8677.0 ms |

The cached upload was 54.0 ms faster. Texture readiness and full startup exceeded main by 7.5 ms and 804.5 ms respectively. Full startup also includes scene generation and other engine work. The full paired logs were sampled in `review/engine/sidebyside/bc-textures/warm-starts.json`. The fallback saves 30.3% of texture-set VRAM. The full 3× target remains tied to getting a BC7 candidate through the albedo gate.

The three 1600×900 pairs differ by 0.260, 0.247 and 0.370 mean 8-bit channel codes in the wall, sidewalk and entrance views respectively. The shares of channels differing by more than two codes are 0.43%, 0.54% and 0.76%. These statistics supplement the 1:1 sheets for the owner's decision.

### CPU verification and restart point

- Built with `tools\build.cmd build-bc` with zero warnings.
- `run_tests: 23/23 passed`. The full requested scan check ended `bctest: 46 checks, 0 failures`.
- The normal mean across all 78,293,670 texels, including every mip of all 14 maps, was **1.138°**. The worst texture-set mean was **2.294°** on set 6 (`asphalt_snow`). The 2° gate here is the mean across all scan texels. The lowest height PSNR was 45.850 dB (set 11).
- The cache test preserves compressed bytes through a write/read round trip, catches same-size same-timestamp content changes and rejects a truncated entry.
- `check_pr: OK` for the engine commit. `check_pr_test: pass (0 failing checks)`. The shared shader flag, test build and registration, and team log are in the coordinator hook.
- Restart from the two local commits on `engine/bc-textures`. The reference captures use the measured pre-snow base. Remaining gates are the owner's 1:1 look judgment, the warm-loading and `wall_2m` timing targets, and a BC7 candidate that meets the albedo target.

## BC7 for scan albedo and ARM

The BC7 encoder writes opaque mode 6 blocks for one fitted colour line. Higher-error blocks rank all 64 two-subset partitions and fit the best four using modes 1 and 3. Albedo uses the sRGB DXGI format. ARM uses linear BC7, with greater weight on green because it carries roughness. The loader splits mip block rows among its existing workers and writes a cache entry after all rows for that image are ready.

Each selected mip-zero palette contributes its integer reconstruction error. The loader keeps the original RGBA8 mip chain if it measures below 38.5 dB for albedo RGB or 40 dB for ARM roughness. The cache accepts that corresponding RGBA8 format for the same content, requested codec and encoder version on a warm load. No scan names drive the decision.

The first four-tile sample from each of 21 sets found a minimum of 37.957 dB on `asphalt_snow` albedo, 43.050 dB among the other albedo sets, and 44.605 dB on ARM roughness. Mean normal error was 1.063°. Full-chain set 6 albedo measured 37.906 dB. Reducing the partition score's axial discount brought it down to 37.689 dB, so the original score was restored. The floor then keeps the source scan on load. The coordinator reserved judgment on the captures and budgets.

CPU verification after the fallback: `bctest: 115 checks, 0 failures` on the full mip chains of the 21 real scan sets. The compressed albedos bottomed out at 43.159 dB (set 3). ARM roughness bottomed out at 44.764 dB (set 3). The only RGBA8 fallback was `asphalt_snow` albedo at 37.926 dB on mip zero. The mean normal angle was 1.033° across 117,440,505 texels. The raw log is `build-bc7/bc7-full-final.log`.

After rebasing onto #70, the four-tile scan check on 22 sets ended `bctest: 118 checks, 0 failures`. Among the compressed albedos the sampled minimum was 43.050 dB, the roughness minimum was 44.605 dB, and mean normal error was 1.061°. The new glass-grime scan (set 21) measured 54.178 dB albedo, 48.131 dB roughness, 1.024° normal error and 48.921 dB height. It kept BC7 for both colour maps. Only set 6 albedo used RGBA8. The raw log is `build-bc7/bc7-samples-22.log`.

The build emitted zero warnings. `run_tests: 24/24 passed`, `check_pr: OK`, and `check_pr_test: pass (0 failing checks)`.

The test reads the packed block independently of the endpoint fitter. The format references specify the mode prefixes, endpoint precision, P-bit rules, two-subset partitions and anchor tables. [Microsoft BC7 mode reference](https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc7-format-mode-reference), [Khronos Data Format Specification](https://registry.khronos.org/DataFormat/specs/1.3/dataformat.1.3.html)

### Texture allocation and loading

The same 21 sets, config and compiled shaders ran on both sides. Main is the tree at the #69 merge. The cold launches started with empty texture caches. Each warm number is the median of three direct executable launches at `street_overview`, with each launch's log kept alongside its capture. The reported texture allocation uses MiB even though the engine's log label says MB.

| Measure | Main | BC7 with one RGBA8 fallback | Target and result |
| --- | ---: | ---: | --- |
| Texture-set allocation | 1056.6 MiB | 400.6 MiB | ≤335.0 MiB against the 1004.9 MiB task reference. Misses by 65.6 MiB. |
| Texture allocation with sky | 1077.9 MiB | 421.9 MiB | 656.0 MiB saved with the same content. |
| Cold texture readiness | 20.139 s | 23.330 s | ≤4 s. Misses by 19.330 s. |
| Warm texture readiness | 106 ms | 132 ms | ≤126 ms. Misses by 6 ms. |
| Warm upload | 221 ms | 99 ms | 122 ms lower. |
| Warm total startup | 8576 ms | 8609 ms | +33 ms. Includes scene setup outside texture loading. |

The cold readiness measurement includes PNG decoding, mip generation, encoding and cache writes. All warm runs read 81 images from cache and decoded zero. The candidate saves 62.1% of texture-set memory relative to the same-content main. The 1004.9 MiB task reference divided by the candidate allocation gives 2.51×. The cold log identifies only `asphalt_snow_diff_2k.png` as `kept uncompressed (37.93 dB)`.

The coordinator revised two budgets after reviewing the measurements. On the same content, BC7 reduces each eligible 2K RGBA8 colour mip chain from about 21.33 to 5.33 MiB. There are 42 colour maps, of which 41 compress and one remains RGBA8. The saving is approximately `41 × 16 MiB = 656.0 MiB`; `1056.6 − 656.0 = 400.6 MiB`, or `1056.6 ÷ 400.6 = 2.64×`. Normals and heights already use BC, and sky is outside that ratio. The coordinator accepted 2.64× as the limit for this build's chosen formats and fallback. The revised cold limit is main plus 5 s. The measured delta is +3.191 s.

The warm cache reader validates its key, layout and end marker, then reads the stored mip bytes. It does not decode, decompress or repeat the quality test. There are 42 more content-keyed colour PNGs than on main, totalling 621.9 MiB of extra source bytes that the loader reads and hashes on every warm launch. Main keys those colour entries by file metadata. The extra source traffic nearly offsets the 656.0 MiB reduction in texture bytes before accounting for byte-wise hashing. This is a plausible cause for the readiness delta, with no per-stage profile to isolate it. The content check stays in place to catch same-size, same-timestamp source replacements. The build waited 0 ms for textures in all six warm runs, because the extra time fits within the concurrent scene setup.

### Look sheets

The six sheets in `review/engine/sidebyside/bc7/` pair 1600×900 captures at time 10.5 s, with each image at native scale. They cover all four timing views (`street_overview`, `entrance_approach`, `wall_2m`, `hero_closeup`) as well as `street_sidewalk` and `qa_gothic_canopy_top`. Claude-2 passed the look gate at 4:52 PM CT on 2026-12-19 after inspecting `wall_2m` and `street_sidewalk` at 1:1. The coordinator found the painted frames, peeling patches, wall cracks, snow edges and asphalt cracks indistinguishable.

### GPU timing

Median GPU pass totals on the RTX 5070 at 1600×900, fixed time 10.5 s and 120 warm-up frames. Each view has three interleaved pairs, and the 11 compiled shaders and scene config were byte-identical between variants.

| View | Main (ms) | BC7 (ms) | Delta (ms) |
| --- | ---: | ---: | ---: |
| `street_overview` | 2.912 | 2.850 | -0.062 |
| `entrance_approach` | 1.903 | 1.882 | -0.021 |
| `wall_2m` | 1.657 | 1.583 | -0.074 |
| `hero_closeup` | 1.873 | 1.846 | -0.027 |

All four candidate medians were at or below main. Individual pairs varied, including slower candidate samples in `street_overview` and `entrance_approach`. The raw samples and idle-guard events are in `review/engine/sidebyside/bc7/timing-1600x900.json`.

### Restart point and contract request

Restart from `engine/bc7` in `../stalwart-bc7`, now based on `926ce21` (#70). Build with `tools\build.cmd build-bc7`. The allocation, cold/warm latency, GPU timing and look sheets describe the 21-set #69 comparison. The CPU scan logs and GPU batch scripts are in `build-bc7`. The 1:1 images, executable logs and GPU timing JSON are under `review/engine/sidebyside/bc7/` in the shared checkout. The warm readiness budget remains missed, and the coordinator accepted that measured miss at 4:55 PM CT.

The coordinator can update the two format comments in `src/shared/texset_shared.h` during integration: albedo uses BC7 sRGB with RGBA8 sRGB fallback, and ARM uses linear BC7 with linear RGBA8 fallback. Descriptor slots and shader sampling need no change.

## WARP startup smoke

`--adapter warp` uses the Windows software adapter through DXGI, then takes the regular device and renderer initialization path. The default high-performance hardware enumeration retains its existing selection and capability rules. A requested WARP device reports the feature-level creation error, the shader model result or the binding tier if it cannot meet the renderer's requirements. [Microsoft DXGI EnumWarpAdapter reference](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgifactory4-enumwarpadapter)

Milestone (a) used `engine/warp-smoke` on the #72 base, built with zero warnings into `build-warp-smoke`. Both 320×180, one-frame normal-asset launches ran through `tools/gpu_lock.py`. The system WARP adapter identified itself as Microsoft Basic Render Driver with feature level 12_1 and resource binding tier 3. Device initialization cleared the shader model 6.6 check and supported the formats queried for mirrored puddles. Cold startup completed in 23.118 s and debug-layer startup from cache in 8.820 s.

Neither launch wrote a frame. The second exited 2173 after the debug layer reported D3D12 error #921, releasing `PprWinnerMap` with GPU operations in flight. The 20.3 s interval after startup is consistent with the renderer's 10 s fence wait followed by a second wait during cleanup. The log does not establish the original exception or a missing capability. Logs are `build-warp-smoke/warp-normal-first.log` and `build-warp-smoke/warp-normal-debug.log`. Repository tests passed 25/25 from `build-warp-tests`, kept separate from the capture directory so tests use the actual repo data and manifest.

### Error handling and first-frame timing

Engine failures now log at the throw site. Renderer startup, texture upload, frame and capture handlers also log unexpected exceptions before the renderer unwinds. The queue is signaled and drained before resources can be released. If the bounded drain cannot establish completion, the process exits without unwinding its GPU resources.

The normal-asset debug rerun logged the original 10-second fence timeout at 17.648 s and exited with resources retained at 27.649 s. The device-removal status was success and error #921 did not recur. The full-shadow timing run logged 327.708 ms of CPU submission time, then exceeded 90 s waiting for GPU completion. It produced no PNG. The WARP-only 90-second backstop leaves the 10-second hardware bound unchanged. Logs are `build-warp-smoke/warp-drain.log` and `build-warp-smoke/warp-full-timing.log`.

### Stand-in frame attempts

`assetcheck --write-standins DIR` uses the startup asset list and recorded manifest sizes to write 85 images, including a flat Radiance sky, in 3.839 s. Four absent optional height maps exercise the engine's regular flat-height fallback. Only the generated config sets 512-pixel sun shadows and 256-pixel lamp cubemap faces. All five launches used the shared GPU queue, 320×180 and one frame.

| Probe | Startup (s) | CPU submission (ms) | GPU completion |
| --- | ---: | ---: | --- |
| Stand-in assets, 512/256 shadows | 8.424 | 281.677 | Fence timed out after 90 s |
| Same fixture without presentation | 12.106 | 319.016 | Fence timed out after 90 s |
| Reduced blocks and scenery, 785,843 vertices | 7.551 | 281.069 | Fence timed out after 90 s |
| Full stand-in scene without timestamp queries | 8.962 | 297.207 | Fence timed out after 90 s |
| Minimal scene, 605,619 vertices, 256/64 shadows, no active PPR plane | 3.634 | 283.698 | Fence timed out after 150 s |

Every probe completed engine startup. None produced a PNG or returned a GPU-complete time, so the three-minute startup-and-frame gate remains unmet. The debug layer's original resource-lifetime error was resolved on the timeout path. The runtime returned S_OK for the device-removal status. The stalled workload remains unidentified. The presentation, timestamp, minimal-scene and extended-timeout diagnostics were kept out of the branch. Resuming diagnosis requires checkpoints between submitted render passes to identify the first stalled pass. The proposed CI step is saved locally as `build-warp-smoke/ci-smoke-proposal.patch` and is inactive pending a successful frame. Raw probe logs are `warp-small-shadows-timeout.log`, `warp-no-present.log`, `standin-small-scene/stalwart.log`, `warp-no-timestamps.log`, and `standin-minimal-scene/stalwart.log` under `build-warp-smoke`. Hardware byte-identical captures remain pending.

### Pass-level diagnosis

The WARP trace submitted each pass as its own command list with a named fence value. At the timeout, fence 10 (PPR resolve) was the last completed value. Fence 11 (transparent) was the first pending value. Bloom, post and capture were queued behind it. The timeout, submission timing and pass markers are saved in `build-warp-smoke/warp-pass-trace.log`. The trace executable is retained in `build-warp-smoke/standin-probe/` with the original shaders. The ordinary engine build has its original command list layout.

The transparent path calls the shared fog scatter shader. Helper lanes have undefined wave-intrinsic results and can enter loops that depend on those results. Adding an `IsHelperLane()` guard did not resolve the stall. The guarded trace still completed only fence 10 and exited after 110.289 s. A scalar fog diagnostic retained the fog integrals and all render passes. It completed startup in 13.739 s, then exited with `0xC0000005` after 14.144 s. Neither run wrote a PNG. The shader experiments were reverted. [DirectX Shader Model 6.6 helper-lane rules](https://microsoft.github.io/DirectX-Specs/d3d/HLSL_ShaderModel6_6.html#ishelperlane)

The transparent pass is isolated. Its cause and fix remain open, and milestone (b) is blocked. Logs are `build-warp-smoke/guard-trace/stalwart.log`, `build-warp-smoke/scalar-diagnostic/stalwart.log`, and `build-warp-smoke/guard-queue.log`. For the next diagnostic, restore the renderer trace from `f1b5ac8` and split the transparent index range into contiguous triangle batches with a fence after each. Keep draw order and submit every batch. This identifies which input range to inspect with the debug layer. The three-minute frame gate, four hardware comparisons and hosted CI run remain pending.

### Transparent draw diagnosis and fix after rebasing

On `bb0687b` the ordinary path still timed out. Ordered batches narrowed the stall to the first transparent triangle, relative index range `[0,3)`. It uses `MAT_GLASS` and flags `0x160` (`VF_REAL_INTERIOR | VF_NO_SNOW | VF_HERO`), the outer hero pane. The preceding PPR resolve completed fence 10. The outer pane's draw at fence 11 remained pending. The finer debug-layer trace reported no validation error before timeout. Logs are `build-warp-smoke/rebase-batches/stalwart.log` and `build-warp-smoke/rebase-triangles/stalwart.log`.

Bounding fog's wave loop left the same fence pending. Compiling the full scene pixel shader at `-Od` for the transparent PSO also stalled. Replacing only that PSO's pixel shader with a build of the same entry point that compiles out its unreachable opaque path completed every pass in 60.427 s. This isolates the trigger to running the shared opaque-and-transparent shader on WARP's transparent PSO. It does not identify the specific failure inside WARP.

The regular build now emits `scene.transparent.ps.cso` using `SW_TRANSPARENT_ONLY`, and only the WARP transparent PSO selects it. Both entries use the same transparent shading source and blend state. All 11 default compiled shaders are byte-identical to the rebased baseline. The ordinary integrated build removed the fence trace and kept all passes and the existing timeouts. Cold startup with 85 generated stand-ins took 13.731 s. CPU frame submission took 261.522 ms, and completing the frame and readback took 42.246 s from submission start. The 320×180 PNG was saved in 56.126 s wall clock with exit 0. All 57,600 RGB pixels are non-black. Stand-in generation took 3.949 s. The executable log and frame are in `build-warp-smoke/transparent-integrated/`. Hardware frame comparisons and hosted CI remain pending.

### Hardware parity and CI smoke

On the RTX 5070, the all-adapter shader candidate and main `086d533` produced byte-identical 1600×900 PNGs at fixed time 10.5 s in all four views. Both variants used identical scene configs and regular shader binaries. The two variants ran five interleaved timing pairs per view with 120 warm-up frames. GPU medians for the transparent pass were:

| View | Main (ms) | Specialized (ms) | Delta (ms) |
| --- | ---: | ---: | ---: |
| `street_overview` | 0.027 | 0.027 | 0.000 |
| `entrance_approach` | 0.008 | 0.007 | -0.001 |
| `wall_2m` | 0.000 | 0.000 | 0.000 |
| `hero_closeup` | 0.249 | 0.226 | -0.023 |

The transparent PSO now uses the specialized shader on every adapter. Hardware and WARP load the same shader binaries. The shared GPU-lock batch holds the paired PNGs, their SHA-256 checks and raw timing samples in `review/engine/sidebyside/warp-hardware/`.

The Windows workflow now uses `assetcheck` to generate the scene inputs, launches one 320×180 WARP frame, checks the exit code and startup log, validates a non-black PNG, and uploads the engine log on failure. The same step body passed locally inside the GPU-lock batch. It generated 85 files in 3.765 s and completed in 49.888 s total. The application's cold startup took 9.822 s and the PNG was written at 45.599 s on its log clock. CPU frame submission took 228.869 ms. Completion and readback took 35.772 s. The frame and log are in `build-warp-smoke/warp-smoke-ci-local/`. Hosted validation awaits the coordinator's PR.

## Anti-aliasing: 4x MSAA with puddles and glass kept right (2026-12-21, claude-2, branch `engine/anti-aliasing`)

Main had no anti-aliasing: window frames, panel joints, wires and twigs broke into steps and dashes. `[render] msaa` / `--msaa 1|2|4|8` now draws the scene, sky and glass into a multisampled colour and depth target (`msaa = 1` is the old path).

- **Opaque and sky, pass 10 (`aa_resolve.hlsl`, `aa_shared.h`).** Colour is weighted by `1 / (1 + k L)` so one lamp sample cannot outweigh three dark ones. The method is described with k = 1 in [AMD, Optimized Reversible Tonemapper for Resolve](https://gpuopen.com/learn/optimized-reversible-tonemapper-for-resolve/); k belongs to the tone curve, and a sweep against ours gave 2.5 (mean miss 0.050 of the display range against 0.123).
- **Puddle tags** are classes in HDR alpha, so they are never averaged. Any water sample makes the pixel a receiver with its share of the weight and the water's own depth, so mirrored puddles run at one sample as before.
- **Glass, pass 11 (`aa_composite.hlsl`).** The same colour target is cleared and reused as a premultiplied layer in front of the multisampled depth, then blended over the frame after the puddles. No third target; alpha writes are masked, so tags survive.
- **Glow (`SLOT_AA_GLOW`, 19).** The weight that keeps an edge smooth takes light away from its bright samples, and in the first look round (judged by claude-1) far street lamps lost their halo. The resolve now also writes plain mean minus weighted mean (R11G11B10), and only bloom's first downsample adds it back, so a lamp glows with all of its light and its edge stays clean. The glass pass dims that light by the pane's own transmittance.
- WARP stays at one sample unless `--msaa` asks for more, so the CI smoke is unchanged.

**The reference.** `--jitter-average 64` renders 64 sub-pixel shifted frames (Halton 2, 3) and averages them in display-linear light. `tools/aa_error.py` measures a capture against it on edge pixels and splits the error into pixels the method changed and pixels it could not (a hard edge drawn inside a shader).

**Capture tools.** `--batch FILE` takes many captures from one startup. `--steady S` times back-to-back frames at full GPU clocks and logs the spread between blocks; `tools/review/steadyab.py` compares two builds or settings with it and never calls a difference inside the noise a result.

### Verification

Edge error, 1600x900, in 8-bit code values (review/aa/r2):

| View | All edges, off to 4x | Edges it changed | Error left inside shaders |
| --- | --- | --- | ---: |
| `street_parking` | 21.1 to 9.8 | 32.8 to 13.1 | 31 % |
| `entrance_approach` | 16.2 to 7.0 | 27.1 to 8.8 | 49 % |
| `hero_closeup` | 16.9 to 8.4 | 31.7 to 10.7 | 61 % |
| `interior_living` | 18.5 to 8.2 | 27.8 to 11.1 | 22 % |
| shot 3 | 19.3 to 9.3 | 30.0 to 10.9 | 50 % |
| `qa_curb_walk` | 14.6 to 8.8 | 23.9 to 10.1 | 63 % |
| shot 0 | 14.7 to 10.5 | 21.3 to 8.4 | 82 % |
| `street_entry` | 16.6 to 11.3 | 28.5 to 10.7 | 81 % |
| `street_overview` | 18.9 to 14.2 | 28.3 to 13.0 | 79 % |

The target (half of main's error) holds in 9 of 9 views on the edges multisampling can change, and in 5 of 9 on all edges. What is left in the wide views is mostly the ground snow's hard blob mask, which the ground-snow branch replaces.

- `msaa = 1` is byte-identical to main in 3 of 3 views, and `--batch` to a single run in 9 of 9 captures.
- The debug layer at 4x logs 0 errors and 0 warnings. `aatest`: 28 checks. `aa_error.py` and `steadyab.py` have self-tests.
- Memory: the 4x targets take 80 MB at 1600x900 and 416 MB at 3840x2160 (my target was 400; the glow target is 32 of them).
- Cost, `steadyab.py`, 3 rounds, 4x against off (the sun map still drawn every frame in both):

| View | 1600x900, ms | 3840x2160, ms |
| --- | ---: | ---: |
| `street_entry` | 2.05 to 2.74 | 6.45 to 8.32 |
| `street_overview` | 2.82 to 4.24 (+1.42) | 7.98 to 10.87 (+2.89) |
| `hero_closeup` | 1.85 to 1.95 (within noise) | 6.41 to 7.18 |
| `interior_living` | 1.48 to 1.73 | not timed |
| shot 3 | 1.87 to 2.01 | not timed |

The cost is the scene pass shading both sides of every triangle edge, so it is highest where triangles are smallest.

- **Paid back: the sun map is drawn once.** The sun, the geometry and so the 4096 px shadow map never change, yet the map was redrawn every frame for 0.22 to 0.24 ms. It is now redrawn only when `sunViewProj` changes. With it, 1600x900, 3 rounds: `street_overview` 2.81 to 4.12 (+1.31, noise 0.29), `street_entry` 2.02 to 2.67 (+0.65, noise 0.15).

**Open: `street_overview` is 0.12 ms (3 %) over the 4 ms budget**, all of it in the scene pass (2.45 to 3.93). The renderer already draws depth first, so this is not overdraw; the likely cause is small far triangles, each shaded on its own. Next step: split the pass's time into depth and shading, and by block, before changing anything.

**Final look** (`review/aa/r4/`): the hero wall shows one set of cracks; its edge error to the 64-frame picture is 14.6 without anti-aliasing and 6.8 with it. Judged on stills by claude-1 (pass); shimmer in motion has not been judged. In the puddle the door seam stays darker than in the ideal picture.

**Found by the reference: every wall panel mixed two crops.** Beside the hero window the 64-frame picture showed two sets of cracks. `PanelScanFrame` chose a panel's mirror with `floor((base + 1.6) / 2.8)`, and panel feet are at 1.2 + 2.8 k m, exactly on the step; a pixel rebuilds `base` from interpolated values, so rounding gave alternate rows of the mirrored crop. All 792 checked panels of both blocks were on the edge. The step now lies mid-storey, with the same intended crop per panel, and `albedotest` moves every panel's corner by 5 mm either way and requires the same crop (it fails 792 times with the old constant).

## Visible runs: the scene pass skips what the camera cannot see (2026-12-21, claude-2, branch `engine/visible-runs`)

The scene pass submitted every triangle of the district in every view. `src/engine/visible_runs.h` now cuts the triangle list into short consecutive runs (128 triangles at most), each with a bounding sphere and a cone around its normals. Each frame draws only the runs that touch the frustum and do not all face away.

- **The picture stays the same.** Triangle order decides which of two surfaces in one plane shows, so nothing is sorted and a skipped run cannot own a pixel.
- **Runs follow the generators.** Triangles come out an object at a time. A run closes early when the next triangle would stretch it far beyond what it covers, so one far triangle never keeps a large sphere alive.
- **Few draws.** Visible runs with fewer than 384 hidden triangles between them are drawn as one.
- `--draw-all` turns it off, to compare pictures and time.

### Verification

`runstest` (`tools/tests.cfg`) checks 17 camera views of the real scene by brute force in double precision: every triangle of every skipped run is off screen or faces away. Two planted mistakes, a cone turned round and a frustum seen from elsewhere, are caught. On average 34 % of the triangles are drawn, in at most 133 draws, and choosing them takes 0.08 to 0.33 ms of processor time.

35 of 36 captures at 1600x900 are byte-identical with and without skipping. The other, `street_overview`, differs in 12 pixels by one step; it varies the same way from run to run without skipping, with the same three checksums.

GPU scene pass, RTX 5070, 1600x900, `steadyab.py`, 3 rounds, before the roofs landed:

| view | difference (ms) | noise (ms) |
|---|---|---|
| hero_closeup | -0.343 | 0.097 |
| interior_living | -0.310 | 0.058 |
| street_entry | -0.138 | 0.163, not proven |
| street_overview | none | the view shows 89 % of the scene |

### Not solved

`street_overview` stays over the 4 ms budget: it sees almost everything, so there is little to skip. Measured by size at 4x, about 1 ms of it is geometry and the rest is pixel cost. The next section takes a little off the geometry part.

### Ingenuity (visible runs)

- **Reuse:** the generators' own order is the spatial structure. No tree and no second list are kept, and the same header drives the renderer and its test.
- **Shortcut:** avoided sorting or re-batching, which would have changed which coplanar surface wins and could only have been checked by eye.
- **How did they:** engines that split meshes into small clusters reject each one by a bounding sphere and a normal cone. Here the test runs on the processor with one draw per stretch, because a static scene needs only about a hundred.

## Depth mesh: depth-only draws read positions alone (2026-12-21, claude-2, branch `engine/depth-mesh`)

A scene vertex is 112 bytes and is repeated wherever a normal, a uv or a panel changes. The depth prepass, the sun map and the lamp faces need the position only. `src/engine/depth_mesh.h` gives them each distinct position once (12 bytes) and a second index list in the same triangle order: 922,602 positions for 1,717,503 vertices. Same order and same position bits, so depths match the shaded pass exactly (EQUAL test) and the stretches of `visible_runs.h` hold for both lists.

### Verification

- `runstest` check 5: every depth index leads to the same position bits as the scene's own index; a position moved by one bit is caught.
- Six captures at 1600x900 (street_overview, street_entry, entrance_approach, yard_walk, yard_from_above, street_porch) are byte-identical to the build without it.
- Building the list takes about 80 ms at startup.

GPU, RTX 5070, 1600x900, `steadyab.py`, 3 rounds, on ground snow and doors:

| view | without | with | difference (ms) | noise (ms) |
|---|---|---|---|---|
| street_overview | 4.268 | 4.183 | -0.085 | 0.282, not proven |
| street_entry | 2.622 | 2.594 | -0.028 | 0.192, not proven |
| yard_walk | 2.689 | 2.596 | -0.093 | 0.078 |

An earlier run before the roofs also read faster in all three of its views (-0.083, -0.039, -0.042), each within its noise. The gain is real but small, and `street_overview` stays over 4 ms.

### Ingenuity (depth mesh)

- **Reuse:** one list serves the prepass, the sun map and the lamp faces, and the visible stretches apply to it unchanged. A welded position list of the static scene is also what a collision mesh starts from.
- **Shortcut:** avoided a second vertex format in the generators. The list is derived from the finished scene, so no track has to fill it.
- **How did they:** engines commonly keep a position-only vertex stream for depth and shadow passes. Here the positions are also merged by their exact bits.

## Hosted WARP device removal on PR #80

The hosted startup log relayed by the coordinator for run 50776211715 attempt 1 records startup at 44.0 s, submission at 44.3 s, and DXGI_ERROR_DEVICE_REMOVED (0x887A0005) at capture Map at 91.2 s. The queue drain reported the same removal status. The 46.9 s interval is inside the 90 s application fence wait.

D3D12 returns UINT64_MAX from GetCompletedValue on a removed device and signals monitored fence events on removal. The previous wait accepted the sentinel as a completed fence, and its event path did not recheck it. The WARP wait now checks both paths and the capture Map error reports the device reason too. The log distinguishes the last real fence value observed from the last issued value, and captures process peak working set and commit. The last observed value can lag execution. [Fence return value](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12fence-getcompletedvalue) and [device removal signaling](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device5-removedevice).

The removal trigger is open. The failing hosted log has neither per-pass progress nor memory counters. A long opaque scene workload and runner memory pressure remain candidates. A hosted run with these diagnostics is the next discriminating check. If the HRESULT remains generic, a temporary hosted pass-boundary trace and runner available memory/commit sampling can localize the failure before trying a queue or shader change. Keep the existing smoke workload and failure criteria.

Three local replays of the hosted 320x180 one-frame command with fresh stand-ins passed under the shared GPU lock. All three frames were non-black. Application wall times were 80.60, 69.91 and 69.08 s, with opaque scene timings of 64.52, 52.49 and 47.77 s. Transparent took 6.21, 4.26 and 5.41 ms. The first two runs overlapped the CPU test suite. Mid-capture samples on the first two launches showed peak working sets of 2.30 and 2.34 GiB and peak commit of about 2.46 GiB. Those are local process counters, without hosted memory headroom data. Build completed without warnings. Registered tests passed 26/26 (albedotest skipped nine actual scan checks because this worktree did not contain the scan cache), and both policy checks passed. The host's second attempt was still in the test step as of 2:20 PM CT. The actual device-removal branch awaits a recurrence. Logs and frames are in build-warp-flake/warp-flake-replay-{1,2,3}.

## Hosted WARP failure on PR #89: the first use of the scene shader (2026-12-21, claude-2)

The log of run 50945224936 settles the open question for this run. The device was not removed (reason 0x00000000). All 22 depth chunks finished within a second, and the first shaded chunk was still running when our own 90 s fence limit ended the program. WARP compiles a pixel shader for the processor when it is first drawn with. That took 31 s locally on 2026-12-21; the hosted machine has 4 cores and the scene shader grows with each landed track, so passing had become luck. (The chunk's time was not split into compiling and drawing; that later chunks of the same size are short is the evidence.)

The first shaded chunk now has a limit of 300 s and every other chunk keeps 90 s. CI prints that chunk's time on every run and the end of the log on a failure. If it passes 200 s, the shader has to shrink: that is the real cure, and codex's split of the probe diagnostics is the first step.

## WARP opaque submission chunks

On WARP, opaque depth and shading each traverse the original index span in triangle-aligned ranges of at most 196,608 indices. The shaded ranges traverse the reversed index buffer in its existing order. Depth and HDR survive across lists and are cleared once. Each chunk closes, executes, signals and waits before the allocator is reset. The log records the pending range and system commit headroom before submission, then elapsed wall time, the completed fence and headroom after the wait. The opening chunk also carries the shadow work and clears. Hardware keeps the original two draws and its single frame submission. Queue flags and fence timeouts are unchanged.

One paired run of the CI stand-in scene at 320 x 180 produced byte-identical WARP PNGs. The unsplit frame reached readback in 41.630 s after startup. The chunked frame took 40.912 s. There were 21 depth and 21 shaded submissions. The first shaded chunk took 31.364 s at fence 25. All later shaded chunks took at most 0.801 s, and the longest depth chunk took 0.468 s, including the initial shadow work. System commit headroom after chunks was 19.99 to 20.32 GB. The large first-chunk cost survived subdivision, which is consistent with a first-use shader cost. These measurements cannot distinguish shader preparation from work concentrated in the first shaded range or establish the hosted removal trigger. The readback time has one sample per variant. It does not establish a speedup.

Build completed without warnings, and registered tests passed 26/26. Nine albedotest scan checks skipped because this isolated worktree has no scan cache. The policy checker selftest passed. Raw paired logs and PNGs are under build-warp-chunks/parity-fixture.

Hardware parity on RTX 5070 was byte-identical at 1600 x 900 for street_overview and entrance_approach, using the same stand-ins and shaders for both exes. The planned third comparison, wall_2m, stopped in the baseline at startup because that named view is absent from the fixture config. The fourth comparison was consequently not run. The two validated views cover the wider street and the close approach with the puddle.

## Hosted WARP over its 300 s limit: six copies of the snow glints (2026-12-22, claude-2)

- **What happened:** the first shaded chunk of hosted CI took 195 s (#103), 285 s (#105) and over 300 s (#106, failed). Size was
  not the cause: the shader had grown by 4 percent, and a larger one with the yard paint compiled fast.
- **How it was found:** a 100-line WARP program draws one triangle with a given `scene.ps.cso` and reports the compile's
  processor time (one thread), so versions with one part removed can be compared in a minute or two. At most three or four at
  a time, and always with a control: with nine, every time doubled and a first set of conclusions was wrong.
- **Cause:** `SnowGlints` was inlined in each of six snow paths (52 of the snow's 97 s when timed alone), and `SnowOnCar` was one more early exit of
  `ApplySnow` (about 180 to 92 s in the full shader). Each exit and each copy merges the whole `Surface`. Branches in the noise,
  loop unrolling, compiler options and the interior-mapped glass (a quarter of the bytes) made no difference.
- **Fix:** snow paths set `Surface.glint`; `scene.hlsl` calls `SnowGlints` once. The car's snow is shaded with the other snow
  kinds in `street_mat.hlsli`. Full shader 92 s here, against 98 s for the version that took 195 s hosted.
- **Guard:** `spectest` counts `SnowGlints` calls. **Next, if it grows again:** one exit for `ApplySnow` (claude-3's plan: every path
  fills one small layer struct, one blend at the end); without `SnowGround`'s exits the snow alone halves again.
