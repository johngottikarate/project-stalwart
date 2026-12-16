# Stalwart: handoff

The project is shared across three AI accounts. Read this first, then `docs/ARCHITECTURE.md`.
Repo: https://github.com/johngottikarate/xbox-cli-demo (private, branch `main`). Clone it, then run `python -I tools/fetch_assets.py`.
Update it at the end of every session (what changed, what's verified, the restart point) and commit it.

## Latest status (2026-12-16): base scene complete

- **Integrated and verified:** a clean `build` (RelWithDebInfo, stubs OFF, no extra sources) compiles /W4-clean. `geomtest`, `directortest`, `aotest`, `scenerytest`, `treetest` and `propstest` all pass.
- **Scene:** 822k vertices, 525k triangles, 25 lights, 8 markers. BuildScene plus the AO bake take 1.8 s; startup is 2.1 s. GPU is 1.54 ms a frame on an RTX 5070.
- **Scenery** is split across `scenery.cpp` (site, ground, verges, curbs, paths, drains; it calls the other two), `scenery_trees.cpp` (14 bare trees, 2 pollarded) and `scenery_props.cpp` (lamps, playground, benches, garages, fence, mounds). The shared interface is `scenery_parts.h`. Reports are in `docs/agent-reports/`.
- **Look tuning:** exposure 1.15, sky 0.16, colder fog. Panels use the cast-concrete scan at 2.71 m (the precast scan read as stone cladding). Rust metal is darkened. `garage_line_z = -40` puts the garages in the establishing shot.
- **Known gaps:** birch bark can't be white (bark is one material); twigs look coarse up close; footprints are axis-aligned only; the grime band hard-codes roof heights; `geomtest.md` was never written (the tool works). The controller is still untested in windowed mode.
- **Owner's direction:** add nothing until the base scene is confirmed. Then expand the **shaders** and grow this into a **physics sandbox**: a new `src/physics/` module driven by the Director's scene clock, with collision queries reusing the AO-bake BVH. Candidates are wind, tree sway, snow particles, swing chain, cloth, first-person walking, steam and loose objects. Write them from scratch, and ask the owner before downloading any library.
- **Build type:** pass `-DCMAKE_BUILD_TYPE=RelWithDebInfo` explicitly; a fresh configure came out as Debug once.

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

```
cmd /c ""C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" && cmake -S . -B build -G Ninja && cmake --build build"
build\stalwart.exe                                   # windowed; Director loop; controller or keyboard
build\stalwart.exe --shot 2 --time 9 --out shot2.png # one frame to PNG, then exit
```

The exe is a GUI app, so cmd and PowerShell don't wait for it. Use `Start-Process -Wait -PassThru` or Git Bash to get its exit code.

## Structure and ownership

Each track owns its folder. The coordinator owns the shared contract: `src/shared/shader_shared.h`,
`src/interfaces.h`, `src/config.*`, `CMakeLists.txt` and `docs/ARCHITECTURE.md`. Change the contract only additively,
and tell every track. Reports are in `docs/agent-reports/<track>.md`.

| Track | Files | Status (2026-12-16) |
|---|---|---|
| engine | `src/engine/**` | **Done.** Window, D3D12, WIC/HDR loading, shadow, scene, sky and post passes, `--shot`, XInput pad (`input_pad.*`). Builds /W4-clean. About 1 ms GPU per frame on a stub scene. |
| director | `src/director/**`, `tools/directortest.cpp` | **Done.** 70 s, 5-shot loop with its own scene clock, hero-window bulb, flicker channels, free-roam with mouse and controller. `directortest` passes 92/92. |
| shading | `shaders/**` | **Done.** PBR, soft PCF sun, sky ambient × baked AO, age-driven weathering, snow and wet puddles, interior-mapped windows, height fog with point-light halos, bloom, filmic grade. All stages compile cleanly. Not yet tuned on real geometry. |
| geometry (block) | `src/geometry/block_gen.*`, `mesh_builder.*`, `geo_util.h`, `scene_build.cpp` (BuildScene assembly) | **In progress** at this commit. |
| scenery | `src/geometry/scenery.cpp`, `tools/scenerytest.cpp` (interface `scenery.h`) | **In progress / not started** at this commit. |
| AO bake | `src/geometry/ao_bake.cpp`, `tools/aotest.cpp` (interface `ao_bake.h`) | **In progress / not started** at this commit. |
| geometry test | `tools/geomtest.cpp` | **In progress / not started** at this commit. |

`-DSW_DEV_STUBS=ON` builds the engine with a stand-in scene and Director (`src/engine/dev_stubs.cpp`). Integration uses OFF.

## Restart point

1. `git status` and `git log`: check which geometry files exist and whether `docs/agent-reports/{geometry,scenery,ao-bake,geomtest}.md` exist. A missing report means that track never finished.
2. Finish the missing tracks against the fixed interfaces (`scenery.h`, `ao_bake.h`, `block_gen.h`, `mesh_builder.h`). `BuildScene` in `scene_build.cpp`: BuildBlock for each `[block.*]` (main first), then BuildScenery, then BakeAmbientVisibility (`rays = [weather] ao_rays`), then bounds.
3. Integrate: configure `build` with stubs OFF and build all targets. Run `geomtest` (validation plus BMP previews), `directortest`, and `scenerytest`/`aotest` if present.
4. Render all 5 shots (`--shot 0..4` at mid-shot times) and look at them. Tune exposure, sky, fog and material values in `data/scene.cfg` and the shader constants. Known shading assumption: the parapet grime band hard-codes roof heights of 26.4 m (main) and 34.8 m (far, split at z = 47.5).
5. Test the controller in windowed mode. The owner's wired pad is detected on XInput slot 0. The right stick drifts about 1000 at rest, inside the dead zone.
6. Commit and update this file.

## Console path (from docs.xbox.com)

The console build needs ID@Xbox enrolment, the GDK with Xbox Extensions (GDKX; the public GDK is PC-only) and
the owner's retail Xbox activated as a dev kit (XRAD). Then swap XInput for GameInput inside `src/engine/` and keep the frame
budget fit for Series S. Testers can be invited with `xbox playtest` once a package is uploaded with `makepkg`.

## Rules for every account

- **References first, every time.** Before building anything visual (geometry, shaders, props, interiors, layout, lighting), look up real-world references online, such as photos and descriptions of Soviet microdistricts, panel blocks, courtyards and monuments. Base the work on them and paraphrase. Cite the sources (URL plus what each told you) in that track's `docs/agent-reports/*.md`. Put this as step 1 in every subagent brief too. The owner isn't an artist and wants a natural, real-world look, not something invented from scratch.
- Original code, names, text and assets only. Never add NVIDIA study material, decompiled code or demo files.
- Ask the owner before downloads, installs, deletions, pushes, or `xbox` commands that change anything.
- Python helpers: standard library only, run with `python -I`.
- Commit author for this repo: `Jonny <owner's email>` (set locally in `.git/config`).
