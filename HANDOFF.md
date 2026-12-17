# Stalwart: handoff

The project is shared across three AI accounts. Read this first, then `docs/ARCHITECTURE.md` and `docs/WORKFLOW.md` (how sessions coordinate subagents, track ownership in `docs/tracks.json`, branches, pull requests and the CI checks).
The default branch is `main`. [Project repository](https://github.com/johngottikarate/xbox-cli-demo)
Reuse the local asset cache. If it is missing, ask the owner before running `python -I tools/fetch_assets.py`.
Update it at the end of every session (what changed, what's verified, the restart point) and commit it.

## Start here next session — gothic lighting pass

The owner is happy with the current room detail and asked to make lighting the next scene milestone. Aim for a gothic winter evening in the existing Soviet microdistrict. Use deep, readable shadows, a cold exterior with warm pools of lamplight, and sharp or broad specular highlights governed by surface roughness. Keep the early NVIDIA tech-demo sense of spectacle. Finish and review the scene before beginning the physics engine.

**Owner captures.** Local screenshot files under `C:\Users\Melst\OneDrive\Pictures\Screenshots 1\` show three reproducible review targets. Recreate these views with named cameras at fixed scene time.

| Screenshot (2026-12-16) | What to investigate |
|---|---|
| `225854.png` | The streetlamp halo smears into horizontal bands. Separate atmosphere and bloom with debug views, then keep the emitter distinct inside the halo. |
| `225845.png` | A bright blocky cloud obscures a patch of the facade. Isolate the responsible light or pass by toggling lamps, fog and bloom independently. Keep panel and window detail readable. |
| `225834.png` | The chandelier's bulbs and shades clip, its arm reads as emissive, and the surrounding room looks evenly amber. Separate bulb emission, glass transmission and metal reflection. Preserve warm light falloff and readable shadowed corners. |

**First deliverable.** Light one courtyard approach and the existing living room as a paired example. Run three subagents in parallel with separate ownership. The coordinator owns shared interfaces, integration, performance, and the handoff.

1. **Precomputed lighting.** Inspect the existing AO bake, indoor lamp shadow cube and approximate room bounce. Prototype baked indirect diffuse and local occlusion for static surfaces, evaluating lightmaps versus probes or vertex data against the close-up views. Preserve switchable lighting through separate contributions and use the same scene data for baked and dynamic lighting. Document build time, storage, and what invalidates the bake.
2. **Post and atmosphere.** Build a pronounced, tunable HDR post stack. Examine exposure and tone mapping, multi-scale bloom, fog scattering and color grading. Use debug outputs to trace the facade artifact before tuning. Keep bright fixtures shaped, dark materials readable, and exposure stable during playback and free roam.
3. **Specular and independent review.** Tune material-specific response across glass, painted metal, wet paving, glaze and fabric. Check highlight motion and size from more than one angle. Validate the three screenshots at matched exposure and camera settings. Record all pass timings, resolution, dedicated VRAM at steady state and after repeated resizes, and repeatable fixed-time captures. Compare 1600×900 and native 3840×2160.

Revisit the companion NVIDIA study's atmosphere, precomputed visibility, and split sharp/broad light responses. Apply the ideas through original Stalwart implementations. Use one light description to drive the bake, visible emitter, runtime direct light and fog contribution where practical. Review the two examples before rolling the look out to the district.

## In progress (2026-12-17): gothic lighting pass, contract settled

Branch `coordinator/gothic-lighting`. The shared lighting contract is committed; the bake, post and specular tracks
(`docs/tracks.json`) build on it in parallel. Live state: `handoff/live/TASK.md` and each track's report.
- **One light description.** `PointLight` gained an emitter `radius`, a shade (`axis`, `coneCos`, `coneSoft`,
  `outside`) and `emitterTransmit`. `src/shared/light_desc.h` evaluates it and is compiled into both the shaders
  (direct light, the visible emitter, fog halos) and C++ (the bake, `lighttest`). Zero fields keep the old behaviour,
  so the contract alone changes no pixel of the living room or the entrance approach.
- **Switched light channels.** 4 hero, 5 living, 6 street, 7 spare, from `FrameConstants.lightSwitch`, `[lights]`
  and `--switch living=0,street=1`. The bake stores each channel separately so switching stays live.
- **Debug views.** `--debug-view no_bloom|bloom_only|no_fog|fog_only|luminance|direct|indirect|specular|emissive|albedo`
  and `--debug-light N` (one light only). The tracks implement each view in their own passes.
- **Bake hooks.** `SceneGeometry::bake` is uploaded to `SLOT_BAKE`; `shaders/bake.hlsli` is the only reader.
- **Street lamps** sit in their lenses (radius 0.16–0.18 m), aimed down (70 degree beam, 5 % spill) on the street circuit.
- **Baseline.** `build-before/` is a frozen copy of bc9682f with its own data; every "before" comes from it.
- Findings to fix: the facade cloud and banded lamp halo come from post.hlsl's 40 spiral taps over the 1/4 and
  1/16 bloom textures; the chandelier arms glow from the 1/max(d^2, 0.04) falloff a few centimetres from the bulbs.

## Earlier checkpoint (2026-12-17): ingenuity answers must carry evidence

The owner asked to tighten the ingenuity check. A review found the culture uneven: QA's answers were strong, while engine's and interior's were form-filling (interior had appended a second set), and five track reports had no section.
- **`tools/ci/check_pr.py`.** Each question is answered once, in at least 12 words. **Reuse** names the thing in `code`. **Shortcut** says where it breaks or what was avoided. **How did they** gives a number or a named `test`, or says "nothing yet" and names a follow-up.
- **`tools/ci/check_pr_test.py`.** A new focused test, run by the CI `policy` job. It covers real form-filling answers that must fail, evidence-backed ones that must pass, the INI-section rule, and requires every track report in `docs/tracks.json` to pass.
- **`docs/WORKFLOW.md`.** QA now grades every Ingenuity section it reviews (strong, adequate or form-filling) in a `## Ingenuity review` table, and the coordinator sends back form-filling sections before merging.
- **Reports.** New sections in director, geometry, shading, scenery and street. Engine's and interior's were rewritten from their own measurements. Engine's "how did they" now says honestly "nothing yet" for F11 and names render scaling as the follow-up.
- **Not yet done:** the first QA grading table, which comes with the next QA review. The older non-track reports (ao-bake, props, trees, resumed-scenery) are outside the rule.

## Earlier checkpoint (2026-12-16): fullscreen inspection

Press **F11** to fill the current monitor, including the taskbar area. Press **F11** again to restore the previous window placement. This uses the existing renderer resize path. See the [engine report](docs/agent-reports/engine.md).

**Owner direction.** Finish and review the scene before building the physics sandbox. Keep the sense of awe of the early NVIDIA demos in the composition, lighting and reveals. Garry's Mod is a major reference for player freedom and experimentation in the later physics phase.

## Earlier checkpoint (2026-12-16): living-room close-up pass

The owner approved the updated room and asked for more depth in upholstery, pillows, books and decorations, including readable Russian book titles. The local `coordinator/living-room-detail` branch starts from `d9d4423` (merged [PR #3](https://github.com/johngottikarate/xbox-cli-demo/pull/3)). The geometry and fabric tracks worked in parallel. The coordinator built the soft props, integrated the changes and checked the close-ups.

- The sofa has rounded upholstery, and each pillow is a closed pair of sewn, inflated panels. Fabric normals and sheen respond to the yarn and the viewing angle. Fine yarn and stacked page detail fade with pixel footprint.
- The stenka books have distinct paper, cover boards and spines. Original Cyrillic titles include СТИХИ, СКАЗКИ, АТЛАС and ОЧЕРКИ. Turned ceramics have smooth highlights and defined rims. The crystal pieces keep their facets.
- The companion NVIDIA study informed the split between physical silhouette, filtered surface relief and directional highlights. See the [interior report](docs/agent-reports/interior.md) for sources, original implementation decisions and close-up measurements.
- **Verified.** MSVC and DXC build cleanly, all 12 tests pass, and the local sofa render is byte-identical with two and five warm-up frames. Reviewed the four close-ups at 1600×900. The sofa view averaged 2.873 ms GPU on the RTX 5070, compared with 2.814 ms before this pass.
- **Restart.** Review `review/interior/living-depth/{before,after}/`. The four repeatable inspection cameras in `data/scene.cfg` are `interior_living_sofa_detail`, `interior_living_books_detail`, `interior_living_books_angle` and `interior_living_vitrine`. Rebuild with `tools\build.cmd build-resume` and run `python -I tools/run_tests.py build-resume`.

## Earlier checkpoint (2026-12-16): armchair and flat mesh follow-up

GitHub main is at `4ee99d4` (PR #2). The subsequent armchair work was in the local Claude checkpoint on `interior/stenka-handles`. Codex resumed that checkout with an interior continuation agent and an independent mesh validation agent. The owner said the rebuilt chair is much better.

- The chair uses closed cushions and a joined wooden frame. Its design data supplies the geometry and the tests for 23 parts, 37 joints and four floor contacts.
- The stenka handles sit on their own doors. Added hinge leaves and drawer supports. Repaired gaps and unsupported parts in the kitchen and living room, including curtain rims, kitchen fixtures, sill bedding and doorway linings.
- The Windows `build-resume` build passed with zero MSVC warnings. All 12 registered tools passed, including 255 interior checks, layout validation of 119 boxes and nine paths, and meshcheck with zero findings and two intentional transparent net-curtain exemptions.
- Reviewed six captures in `review/interior/armchair/codex/`: three chair angles, stenka, living room, and hero kitchen window. At 1600×900 on the RTX 5070, the chair close-up averaged 2.395 ms GPU and 0.035 ms CPU command recording. The fixed-time render test produced identical hashes across two and five warm-up frames (`710174adfbd4…`).
- See the [interior report](docs/agent-reports/interior.md) and [mesh validation report](docs/agent-reports/quality-review.md). The contact export provides candidate connections for later physics work.
- This checkpoint merged into `main` in [PR #3](https://github.com/johngottikarate/xbox-cli-demo/pull/3). The living-room preview launched from that build.

## Earlier milestone (2026-12-16 evening): interior and street examples integrated

The interior and street tracks stopped at the usage limit at 19:27 CST. Another account resumed them at 19:35 from `handoff/live/TASK-*.md` (the hand-over works), and both finished. The coordinator integrated them in one `[coordinator]` pull request, with one commit per track.

- **Interior** (`docs/agent-reports/interior.md`): one researched, furnished 3D kitchen plus living room behind the hero window (block.main, section 2, floor 6).
  - Real geometry: walls, reveals, sill, radiator, stove, fridge, table and stools, an opal pendant, tulle on a two-row rod, plants and jars. The living room is 16.1 m² (SNiP 2.08.01-89 §2.4).
  - The QA findings S1–S3 are fixed: the pane reads warm amber from the courtyard (RGB 130,120,107).
  - `interiortest`: 101 checks pass. Open: I-10 (per-wall flat pairing in `block_gen`).
- **Street** (`docs/agent-reports/street.md`): public street → courtyard drive → `entrance_2` porch.
  - Dropped-curb crossings: 3.7 % running slope, 2.3 % cross slope.
  - Swept bands: car 2.7 m, refuse truck 3.8 m. Parking bays, bin pad, turning area, and pram rails on the porch.
  - `streettest`: 84 checks pass.
- **QA** (`docs/agent-reports/quality-review.md`): `tools/layoutcheck.cpp` checks containment, support, overlap, clearances, walk, accessible, car and truck routes, and lighting against `data/realism_limits.cfg`. The review tools are in `tools/review/`.
- **Coordinator fixes:**
  - The plinth band in `block_gen.cpp` ran behind the stair towers and closed the lower 1.2 m of every entrance doorway. It now leaves those spans open.
  - `geomtest` accepts `LIGHT_CHANNEL_HERO` (4).
  - `aotest` holds the 1 M-vertex bake to 10 s only on a development PC. On CI runners (`CI` set) it reports the time instead: the shared runner took 10.96 s and failed `main`.
  - `[containment] exempt` adds the outdoor prefixes `porch_`, `street_` and `yard_`. The support, overlap and path checks still cover those objects.
- **Verified** on `build-resume` (RelWithDebInfo, stubs off): MSVC `/W4` with 0 warnings; `run_tests` 11/11 pass.
  - Scene: 1,195,617 vertices, 840,360 triangles, 32 lights. BuildScene takes 3.9 s.
  - Shot 0 at 1600×900 on the RTX 5070: 1.80 ms GPU.
  - Captures reviewed: `street_porch`, `hero_closeup`, `qa_hero_from_ground` and shot 0.
- **Next:** the owner reviews the kitchen and street examples. Once they're approved, repeat them across the district: more flats (I-10), the other entrances, the second block. Then the physics sandbox (see Ingenuity).

## Start here — owner review after playing 1a96707

**Visual design is unapproved. Research and rebuild interiors and street layout first.** The owner found the scene impractical at player distance. In the kitchen close-up (Screenshot 2026-12-16 131740.png), jars and a plant read as cutouts, cabinet fronts look drawn on the wall and the ceiling glow hides the light source. The owner wants actual furnished 3D spaces behind the glass. Passing tests and distant cinematic shots establish a technical baseline only.

Split the next session across three subagents. The coordinator owns shared interfaces, scene configuration, integration and handoff updates. Start each design track with real plans and photographs. Record location, era, source links, dimensions, uncertainties and the decisions each reference changes in the track report. Pick a consistent building series and occupation period. Distinguish original construction from later renovations.

1. **Apartment research and geometry.** Find a matching nine-storey panel-block plan and occupied kitchen photographs. Draw a dimensioned flat keyed to existing window bays and stair cores. Start with one kitchen and adjacent room. Model wall thickness, reveals, sill, floor, ceiling, doorway, radiator, plumbing, stove, counters, cabinet depth and operable clearances. Leave room to open the refrigerator and pull out a chair. Give objects real support, thickness, materials, contact shadows and a visible light fixture. Keep household choices coherent across adjacent windows. The existing per-window room selection in `shaders/interior.hlsli` and planar `SillClutter` in `shaders/interior_detail.hlsli` explain the close-up problem. Reserve shader approximations for distant views and verify transitions.
2. **Street and courtyard research.** Compare a district plan, aerial view and eye-level winter photos. Draw the street section and trace a resident from the public sidewalk to each entrance, plus a car and a refuse vehicle from the street through their turns and back out. Check widths, parking, crossings, curb transitions, grades, drains, bin access, play areas and lamp placement. Use foot traffic, runoff and snow clearing to place worn paths, puddles and snow banks. Build one complete street-to-door route first.
3. **Independent validation.** Check plan dimensions, collisions, door swings, walking routes and vehicle clearances. Capture the same kitchen head-on, from both sides and during lateral movement. Objects must occlude each other correctly across panes. Inspect the street at walking height from curb to stairwell. Save matched before/after views and CPU/GPU costs. Review these examples with the owner before repeating them across the district.

### Research already started

- The [Zimmerli museum exhibition](https://zimmerli.rutgers.edu/node/331) groups a wood-framed upholstered chair, low table and television. Use the seating group to establish viewing distance and a clear route past the table. The [Mustamäe drawing](https://arhitektuurimuuseum.ee/eng/collection-diary/five-storey-apartment-building-in-mustamae-tallinn/) documents a five-storey precedent. The nine-storey kitchen plan still needs verification.
- The [Soviet planning standard, §§9.54–9.56](https://e-ecolog.ru/docs/9W9v9L6XMGBuXe6EUHXiD) distinguishes through routes, loops and dead ends. For a historical dead-end option up to 150 m, sketch a shared drive at least 3.5 m wide ending in a 12 × 12 m turning area. Test the swept path with parked cars and winter snow piles. Confirm the route type before applying those dimensions.

## Recovery checkpoint (2026-12-16)

The GitHub baseline at `9984dd9` built and passed its six checked-in test tools. The interrupted session had already implemented the square, statue, facade life, courtyard life and detailed interiors in the local checkout. Those tracks are now integrated with the Windows scene. Find the recovery commit in `git log` by its subject, `Recover and verify the Stalwart scene tracks`. Fetch and compare branch tips when resuming from a second checkout.

- **Scene state.** The Director's five-shot route includes the square and statue, glazed loggias, laundry, courtyard vehicles and props, and interior-mapped windows. The facade provides typed laundry attachments and the courtyard provides typed object placements and mesh spans. Refer to the [recovered scenery report](docs/agent-reports/resumed-scenery.md) for the visual references and implementation details.
- **Windows validation.** The full scene builds in `build-resume` with MSVC `/W4`, DXC, `RelWithDebInfo`, `SW_DEV_STUBS=OFF` and an empty `SW_EXTRA_SOURCES`. `geomtest --no-preview` reports zero hard failures or warnings, and its self-test passes. `directortest` (92 checks), `aotest` (25), `scenerytest`, `treetest`, `propstest`, `squaretest` and `scenetracktest` (10) all pass.
- **Captures.** Reviewed all five shots at 1280×720 at shot-local times 7, 5.5, 10.5, 5.5 and 8 seconds respectively. `rendertest.py` verified byte-identical PNGs at shot 2, 10.5 s, with two and five warm-up frames. This run's SHA-256 was `960c5c734f7ba4554e74a9ef47a1405f3c3d56a0fead006c338581e003b7523a`.
- **Known gaps.** The physical controller still needs a windowed check. Xbox packaging and hardware are unverified. Existing visual limits include one bark material, coarse twigs at close range, axis-aligned footprints and fixed roof heights in the parapet grime shader.

The establishing shot at 7.0 s used an RTX 5070 at 1280×720. The table averages four frames after dropping the first warm-up frame. CPU pass timings measure command recording. Total CPU frame submission was 0.821 ms per frame and includes Director work, waits and Present. The scene had 1,039,690 vertices, 725,243 triangles, 26 lights and 10 markers. BuildScene took 2.80 s including the AO bake.

| Pass | CPU (ms) | GPU (ms) |
|---|---:|---:|
| Shadow | 0.011 | 0.180 |
| Scene | 0.007 | 0.839 |
| Sky | 0.001 | 0.022 |
| Bloom at quarter resolution | 0.002 | 0.009 |
| Bloom at 1/16 resolution | 0.001 | 0.002 |
| Post | 0.002 | 0.072 |
| Total | 0.024 | 1.125 |

## What this is

An original real-time **DirectX 12** scene for Jonny (the owner): a nine-storey Soviet-era (Brezhnevka-style)
precast concrete panel block in a foggy microdistrict courtyard on a late-winter evening. It is chilling,
cinematic and explorable, in the style of a 2000s GPU tech demo. The long-term goal is Xbox (see "Console path").

- **Design reference:** a completed static study of NVIDIA's 2000–2007 demos. It is not in this repo and must never be committed, because it contains NVIDIA material. The ideas used are listed in `docs/ARCHITECTURE.md`. All code, names and text here are original.
- **Look reference:** real buildings, documented on Wikipedia's Khrushchevka and Brezhnevka pages: 9–17 storeys, 2.7 m ceilings, flat bitumen roofs, a grid of separating panel seams, drab grey. Copyrighted photo books (Eastern Blocks II, RBTH, Hyperallergic) were used for mood only.
- **Assets:** CC0 Poly Haven textures and sky, not stored in git. Run `python -I tools/fetch_assets.py` (downloads about 157 MB and verifies MD5 against `assets/manifest.json`). Credits are in `assets/third_party/polyhaven/CREDITS.md`.

## Completed study checkpoint

Codex completed the static-study checkpoint and prepared the cross-account handoff. All 30 selected executables across 29 demo packages have verified Ghidra exports. The companion study folder's `REPORT.md` and trace notes are ready to use.

For a study question, open `HANDOFF.md` in the companion study folder and start at **Current checkpoint**. Reuse the verified exports and saved traces. For new Xbox project work, use this repository's handoff and [architecture notes](docs/ARCHITECTURE.md) to see how Stalwart applies the study's design ideas. Keep the study files in the companion folder.

## Toolchain (verified on the owner's PC)

VS Build Tools 2026 (MSVC 14.51), CMake + Ninja (bundled), Windows SDK 10.0.26100 (d3d12 and dxc).
GPU RTX 5070 (FL 12_2, SM 6.6). The D3D12 debug layer is not installed (optional Windows feature "Graphics Tools").
The Xbox CLI 0.8.1 is installed. It manages Partner Center, playtests and PlayFab, and does not build or render.
Before using `xbox`, run `xbox --skill`. Ask the owner before any `xbox` command that changes something.

Run these commands from an x64 Visual Studio Developer Command Prompt with CMake and Ninja on `PATH`.

```text
cmake -S . -B build-resume -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSW_DEV_STUBS=OFF -DSW_EXTRA_SOURCES=
cmake --build build-resume
build-resume\stalwart.exe
build-resume\stalwart.exe --shot 2 --time 10.5 --out shot2.png --width 1280 --height 720 --warmup 5
python -I tools/rendertest.py build-resume/stalwart.exe
```

The exe is a GUI app, so cmd and PowerShell don't wait for it. Use `Start-Process -Wait -PassThru` or Git Bash to get its exit code.

## Structure and ownership

Each track owns its folder. The coordinator owns the shared contract: `src/shared/shader_shared.h`,
`src/interfaces.h`, `src/config.*`, `CMakeLists.txt` and `docs/ARCHITECTURE.md`. Change the contract only additively,
and tell every track. Reports are in `docs/agent-reports/<track>.md`.

| Track | Files | Status (2026-12-16) |
|---|---|---|
| engine | `src/engine/**`, `tools/rendertest.py` | D3D12, WIC/HDR, PNG captures, XInput, CPU recording and GPU execution time for six render passes. |
| director | `src/director/**`, `tools/directortest.cpp` | 70 s, five-shot loop with scene time, hero-window bulb, flicker channels and free roam. |
| shading | `shaders/**` | PBR, PCF sun, baked ambient visibility, weathering, snow and wet surfaces, detailed interiors, fog, bloom and fixed-time grain. |
| geometry | `src/geometry/block_gen.*`, `facade_life.*`, `scenery*.cpp`, `scene_build.cpp` | Block, facade, site, trees, props, square, statue and courtyard life. `scene_build.cpp` assembles the configured scene. |
| AO bake | `src/geometry/ao_bake.*`, `tools/aotest.cpp` | BVH construction and static ambient visibility bake. |
| scene tools | `tools/{geomtest,scenerytest,treetest,propstest,squaretest,scenetracktest}.cpp` | Geometry validation, BMP previews, and checks for the statue, facade laundry and courtyard metadata and determinism. |

`-DSW_DEV_STUBS=ON` builds the engine with a stand-in scene and Director (`src/engine/dev_stubs.cpp`). Integration uses OFF.

## Restart point

1. Locate the recovery commit and apply the recovery rules below if any work is still uncommitted. Use its verified scene and the completed NVIDIA study as the starting point.
2. Follow the owner review at the top first. Windows detected the pad on XInput slot 0. Full control testing remains open and can run alongside the design review.
3. Once the owner confirms the base scene, scope the first sandbox feature from the Ingenuity section. Start with an explicit `src/physics/` boundary driven by Director time. The existing AO BVH is a candidate for shared collision queries. The facade attachments and courtyard object placements are available for integration. Keep scene tuning in `data/scene.cfg` and give the new track a focused test, a deterministic replay check and a timing sample.
4. Keep the Xbox CLI and GDK work on the console path below and record which console steps have actually been verified.

## Console path (from docs.xbox.com)

The console build needs ID@Xbox enrolment, the GDK with Xbox Extensions (GDKX; the public GDK is PC-only) and
the owner's retail Xbox activated as a dev kit (XRAD). Then swap XInput for GameInput inside `src/engine/` and keep the frame
budget fit for Series S. Testers can be invited with `xbox playtest` once a package is uploaded with `makepkg`.

## Craft standard

- Give each system a focused test tool, like the existing block, tree, prop and Director tests.
- Measure CPU and GPU milliseconds for each render pass and report timing changes with the scene, hardware and build configuration used.
- Make fixed-time runs deterministic. The same scene time, configuration and build should reproduce the same frame on the same runtime setup. Record seeds and replay any inputs that affect the result.
- Drive scene behavior and tuning from `data/scene.cfg`. Keep the engine, Director, geometry, shader and physics interfaces explicit so tracks can work independently.

## Ingenuity — where the sandbox is headed

Build effects that share scene data and produce visible consequences for one another. These are design directions for the sandbox. The everyday habit behind them, and the three questions every track report answers, are in `docs/WORKFLOW.md` "How we build".

| Idea | How it grows out of Stalwart |
|---|---|
| The building comes apart the way it was built | The generator knows its prefab panels. Store panel joints and supports so cracks follow seams, panels can hang from surviving connections, and detached slabs remain recognizable. |
| Snow that actually builds up | Let GPU flakes collide against a spatial representation of the scene. Record deposits and tracks in snow-depth data the shaders read, so ledges and the statue collect snow and cars displace it. Assess how to reuse the existing AO acceleration data before choosing the GPU collision path. |
| One shared weather clock you can rewind | Drive wind, snow, wetness and building age from the Director's scene time. Record or checkpoint simulation state so a storm can be scrubbed and replayed reproducibly. |
| Laundry that tears in the wind | The facade produces laundry geometry and attachment data. Use the same wind as the rest of the scene and let cloth constraints or attachments fail in strong gusts. |
| Light that remembers | When a slab, car or other object moves, update the affected ambient visibility locally so contact shading follows the changed geometry. |
| No two worlds alike (owner's pick, down the line) | One world seed derives district → block → stairwell → flat → room by hashing, so a seed always rebuilds the same world and can be shared. Flats share stories: a leak upstairs stains the ceiling below, neighbours on a landing have the same wallpaper, an empty flat keeps pale patches where furniture hung, a renovated flat sits next to an untouched 1975 one. Full 3D only near the camera, the window shader for far flats, both from the same seed. The seed also sets wear (rusted hinges, cracked panels), so physics breaks something different in each world. Start with research on the real Soviet standard-series floor plans and period furnishings; every generated room must pass `meshcheck`, `interiortest` and `layoutcheck` across thousands of seeds. Not before the hero flat is approved. |
| Everything movable and breakable (owner's pick, down the line) | Every interior object is already a named object with solid parts, and `meshcheck` knows which parts touch which. That contact graph becomes the joint graph: handles snap off, doors leave their hinges, cabinets fall apart into panels. Bodies sleep until touched, so only moving things cost time. Written in C++ in `src/physics/`; a library such as Jolt needs the owner's OK. |

## Rules for every account

### Recovering an interrupted session

- First run `python -I tools/handoff/resume.py`: it prints the interrupted task's notes (`handoff/live/TASK.md`) and the current state, and takes a fresh checkpoint.
- Start with `git status --short --branch`, recent commits and the remote branch tip. Inspect staged changes, unstaged changes and untracked source files before changing branches or restarting a track. Compare the handoff with the files, build and test results.
- Save a recoverable checkpoint of unfinished edits before a Git operation that could affect them. Include untracked source files. Ask the owner before discarding work, rewriting shared history or pushing changes.
- Give each subagent a base commit, its own files and a concrete completion check. Keep shared interfaces under the coordinator. At a pause, each track records its changed files, verification results, known gaps and next command or exact restart point.
- For independent work, keep the split used during recovery. Assign render and performance work, focused tests, and source or geometry review to separate subagents. The coordinator integrates and verifies the full scene, then updates this handoff.
- Verify the integrated build with `SW_DEV_STUBS=OFF` and an empty `SW_EXTRA_SOURCES` before marking a track complete. Record the commit, build configuration, tests and renders actually checked. Keep preview output, credentials and NVIDIA research materials out of commits.

- **References first, every time.** Before building anything visual (geometry, shaders, props, interiors, layout, lighting), look up real-world references online, such as photos and descriptions of Soviet microdistricts, panel blocks, courtyards and monuments. Base the work on them and paraphrase. Cite the sources (URL plus what each told you) in that track's `docs/agent-reports/*.md`. Put this as step 1 in every subagent brief too. The owner isn't an artist and wants a natural, real-world look, not something invented from scratch.
- Original code, names, text and assets only. Never add NVIDIA study material, decompiled code or demo files.
- Ask the owner before downloads, installs, deletions, pushes, or `xbox` commands that change anything.
- Python helpers: standard library only, run with `python -I`.
- Commit author for this repo: `Jonny <owner's email>` (set locally in `.git/config`).
