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
- The debug layer is enabled whenever it is installed, including in release builds.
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

## Restart point

**The GDK port is paused at phase 1 by the owner's decision (PC only, 2026-12-17).** The win32 build is done and measured (table above), and nothing is half-edited.

To re-verify:

    tools\build.cmd build-eng
    python -I tools/run_tests.py build-eng

To resume the GDK later (only if the owner asks):
1. Configure `build-gdk` with `-DSTALWART_PLATFORM=gdk_desktop`. `build.cmd` fixes the configure arguments, so run this first configure by hand from a VS x64 prompt.
2. Re-run the gdk vs win32 capture comparison.
3. Restore an XInput-vs-GameInput check in a GDK-only test.

`gdk_xbox` needs ID@Xbox and GDKX.

## Ingenuity

- **Reuse:** one mapping feeds every platform. `pad_map.h` (`PadState` + `PadMapper`) is the only place dead zones, curves, edges and bindings live. A back end is a pure translation (`PadStateFromXInput`) plus a reader, so a later GameInput back end cannot drift from XInput's feel. The same header-only file lets `tools/padtest.cpp` run the new mapping beside the verbatim legacy code without the engine. The engine's capture mode (`--shot`/`--time`/`--out`) proved the split changed no pixel; `tools/rendertest.py` and the review tools rest on that mode too.
- **Shortcut:** avoided the usual port shortcut of `#ifdef` blocks scattered through the engine. The platform split is whole files chosen in `platform.cmake`, and no engine file tests a platform macro. A default configure never touches the GDK. I also did not trust "byte-identical" against a moving tree: both exes rendered from one copied shader folder, because other agents were editing shaders between builds. Where it breaks: padtest proves the mapping, not the 2 s slot-rescan timing, which moved unchanged but is checked only by reading. No physical pad was moved through the new path.
- **How did they:** `padtest` compares 6,170,017 frames of legacy against new code in 0.6 s: max diff 3.58e-7, 0 button mismatches. Two planted faults prove it bites: swapped LB/RB fails, and the wrong right-stick dead zone fails with diff 0.0171. Before the owner paused the GDK work, the same split rendered the same sha256 on `gdk_desktop` in 4/4 captures. Startup still decodes the 12 PNGs and the sky HDR on up to 8 threads during device creation (about 0.93 s).
