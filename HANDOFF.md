# Stalwart: handoff

The project is shared across three AI accounts. Read this first, then `docs/ARCHITECTURE.md` and `docs/WORKFLOW.md` (how sessions coordinate subagents, track ownership in `docs/tracks.json`, branches, pull requests and the CI checks).
The default branch is `main`. [Project repository](https://github.com/johngottikarate/xbox-cli-demo)
Reuse the local asset cache. If it is missing, ask the owner before running `python -I tools/fetch_assets.py`.
Update it at the end of every session (what changed, what's verified, the restart point) and commit it.

## Current session (2026-12-16, Claude Code coordinator) — in progress

Resumed from `b650206` (GitHub and the local tree matched; nothing unfinished). The coordinator added the contract for real interiors and the street route, then started three parallel subagents in this working tree. No subagent commits; the coordinator integrates and commits.

- **Contract (`919bbf6`, `c0d1c1e`).** Materials `MAT_PLASTER`..`MAT_BULB` (interior) and `MAT_PAINTED_METAL`, `MAT_SNOW` (street), with `[material.*]` defaults in `data/scene.cfg`. Flags `VF_REAL_INTERIOR` (pane in front of modelled rooms), `VF_ALBEDO_OVERRIDE` (per-object colour in `windowRect`), `VF_INDOOR` (no sun, sky, snow or outdoor lights). `PointLight.indoor`, `PointLight.shadowSlot` and `LIGHT_CHANNEL_HERO`. `SceneGeometry::transparentIndices`, drawn in a new timed transparent pass after the sky. `SceneGeometry::layoutBoxes/layoutPaths` for validators. `geo::BuildInteriors` entry point and `[block.*] street_porch`. Shader hooks in `shaders/interior_mat.hlsli` and `shaders/street_mat.hlsli`. Capture options `--view NAME` (`[view.*]` in scene.cfg), `--camera ex,ey,ez,tx,ty,tz[,fov]` and `--hero 0|1`. `tools/build.cmd [build-dir]` sets up MSVC and builds with the integration settings.
- **Baseline captures** (not committed): `review/before/{hero_closeup,hero_left,hero_right,entrance_approach}.png`, 1280×720, RTX 5070. Scene pass 0.84 ms GPU, all passes 1.2 ms.
- **Subagents.** Each writes `docs/agent-reports/<track>.md` with sources, verification, timings and its restart point.

| Track | Owns | Completion check |
|---|---|---|
| Interior design and geometry | `src/geometry/interior*`, `block_gen.cpp` (flat windows only), `shaders/interior*.hlsli`, `tools/interiortest.cpp`, `[interior]` and interior materials | One researched, furnished 3D flat behind the hero window; `interiortest` (shell closure, support, overlaps, clearances, dimensions, determinism) passes; close-up captures reviewed |
| Street design and urban planning | `src/geometry/scenery.cpp`, `scenery_parts.h` (additive), `street*`, route-only edits in `scenery_props.cpp`/`scenery_life.cpp`, `shaders/street_mat.hlsli`, `tools/streettest.cpp`, `[street]`, `[scenery]`, `[life]` | Public street → courtyard → `entrance_2` porch with car and refuse-truck swept paths; `streettest` passes; walking-height captures and all five shots reviewed |
| Independent quality and realism review | `tools/layoutcheck.cpp`, `tools/review/**`, `data/realism_limits.cfg`, `docs/standards/realism-reference.md` | Sourced limits, layout/route validator, capture sweeps with timings and determinism, findings list |

- **Lamp shadow (`119682f`).** The first light with `shadowSlot = 1` gets six 95° depth faces (`SLOT_LAMP_SHADOW`, `LampShadowGPU` at `SLOT_LAMP_SHADOW_DATA`), rendered once after upload as pass 7, sampled with 8-tap PCF in `ShadeLit`. Settings: `[render] lamp_shadow_size`, `lamp_shadow_depth_bias`, `lamp_shadow_slope_bias`. Existing tests pass and the shot 2 hash stays `960c5c73…`; the lamp itself is unverified until the interior track adds one.
- **Workflow enforcement.** `CLAUDE.md` and `AGENTS.md` point every agent to `docs/WORKFLOW.md`. `.github/workflows/ci.yml` runs `tools/ci/check_pr.py` (track ownership per file and config section, report updated, test registry, commit credit, file size) and a Windows `/W4` zero-warning build plus `tools/run_tests.py` over the `tools/tests.cfg` registry. The first CI run on `dc9fce4` passed. Ruleset 29731612 ("main: pull requests with passing CI") protects `main`: changes only through pull requests (0 approvals needed), required checks `policy` and `build-test` (branch need not be up to date), no force pushes, no bypass. GitHub CLI 2.106.1 is installed and signed in as the owner.
- **Usage-limit stop (16:2x CST) and recovery (19:00 CST).** All three subagents stopped mid-task on the 5-hour limit before writing their reports. Their uncommitted files are saved in the local ref `refs/checkpoints/2026-12-16-usage-limit` (`ad2909c`, 19 files, about 5,900 lines): interior `src/geometry/interior_{kit,kitchen,living,parts,plan,rooms}.*` (not yet wired into `interior.cpp` or `block_gen.cpp`), street `src/geometry/street.h`, `street_plan.cpp` and additive `ScenerySite` fields, QA `tools/layoutcheck.cpp`, `tools/review/*.py`, `data/realism_limits.cfg`, `docs/standards/realism-reference.md` and `[view.qa_*]`. Recover with `git checkout refs/checkpoints/2026-12-16-usage-limit -- <path>`. The coordinator resumed each agent with instructions to write its report first and to register its test in `tools/tests.cfg`.
- **Automatic hand-over (19:10 CST).** If a session stops mid-task, the next AI runs `python -I tools/handoff/resume.py` (see `handoff/README.md`). `tools/handoff/checkpoint.py` snapshots the working tree to the local refs `refs/checkpoints/latest` and `refs/checkpoints/auto/*` without touching files, index or branches, and writes the gitignored `handoff/live/STATE.md` (branch, unpushed commits, uncommitted files by track, each track's restart point). The working AI keeps `handoff/live/TASK.md` current. `.claude/settings.json` runs the checkpoint at most every 5 minutes during tool use, after every turn and after a failed turn, and tells a new Claude Code session about an open task. Codex and other agents follow rules 0 and 8 in `AGENTS.md`. Verified: hook fired in this session, throttle, unchanged-tree detection, per-section ownership in STATE.md.
- **QA report and stop at the usage limit (19:40 CST).** QA finished: `docs/agent-reports/quality-review.md`. Its top finding is S1: the hero window from the courtyard went from amber to dark grey-blue because the kitchen ceiling renders black. The coordinator fixed its C-1 (check_pr counted comments above a new INI section as a change to the one before) in `3d209f9` on the local, unpushed branch `coordinator/integration`. The interior and street findings were forwarded to those agents: bounce light through IndoorAmbient and a light-passing shade, aloe through the glass, living room 12.6 m², vehicle swept widths, porch ramp, and emitting layout records. **Restart:** run `python -I tools/handoff/resume.py`. Read the interior and street reports' Restart points; if those agents are gone, resume their tracks from those reports. Then integrate on `coordinator/integration`: build `cmd //c "tools\\build.cmd build-resume"`, run `python -I tools/run_tests.py build-resume` and `tools/rendertest.py`, capture with `tools/review/captures.py`, and record timings. Ask the owner before pushing.
- **Coordinator work in progress.** Integrating the tracks, verifying the full scene and updating this handoff.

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

Build effects that share scene data and produce visible consequences for one another. These are design directions for the sandbox.

| Idea | How it grows out of Stalwart |
|---|---|
| The building comes apart the way it was built | The generator knows its prefab panels. Store panel joints and supports so cracks follow seams, panels can hang from surviving connections, and detached slabs remain recognizable. |
| Snow that actually builds up | Let GPU flakes collide against a spatial representation of the scene. Record deposits and tracks in snow-depth data the shaders read, so ledges and the statue collect snow and cars displace it. Assess how to reuse the existing AO acceleration data before choosing the GPU collision path. |
| One shared weather clock you can rewind | Drive wind, snow, wetness and building age from the Director's scene time. Record or checkpoint simulation state so a storm can be scrubbed and replayed reproducibly. |
| Laundry that tears in the wind | The facade produces laundry geometry and attachment data. Use the same wind as the rest of the scene and let cloth constraints or attachments fail in strong gusts. |
| Light that remembers | When a slab, car or other object moves, update the affected ambient visibility locally so contact shading follows the changed geometry. |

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
