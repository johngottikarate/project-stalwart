# Stalwart: handoff archive

History only. These sections were moved out of `HANDOFF.md` on 2026-12-17 to keep the start-up read short; they are kept word for word. Don't start work from here: `HANDOFF.md` and `handoff/live/` are current.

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

## Completed study checkpoint

Codex completed the static-study checkpoint and prepared the cross-account handoff. All 30 selected executables across 29 demo packages have verified Ghidra exports. The companion study folder's `REPORT.md` and trace notes are ready to use.

For a study question, open `HANDOFF.md` in the companion study folder and start at **Current checkpoint**. Reuse the verified exports and saved traces. For new Xbox project work, use this repository's handoff and [architecture notes](docs/ARCHITECTURE.md) to see how Stalwart applies the study's design ideas. Keep the study files in the companion folder.

## Restart notes replaced on 2026-12-17 ~22:45 CT

2. Current work: the gothic lighting pass on `coordinator/gothic-lighting` (sections above, `handoff/live/TASK.md`). Next: mirrored puddles. Both lead to the base-scene definition of done at the top of this file.
   **State at hand-over (2026-12-17 ~13:50, Claude Code coordinator at its usage limit):**
   - **Merged on main today:** #7 contract + hand-over tooling, #8 qa cameras + VRAM tool, #9/#10/#11 geometry/scenery/shading research reports, #12 engine (one gamepad mapping, `STALWART_PLATFORM`; GDK paused). Separate worktree `../stalwart-pr` was used to build PR branches from main without touching this checkout.
   - **Done, uncommitted in this checkout (commit after the owner's review):** bake (Codex: per-channel bake, chandelier 3 bulbs + bell; TASK-bake-codex.md), post (new bloom chain + debug views), interior, specular (soft bulbs: clipped px 28-37% of before, +0.04/+0.05 ms), fog (lamp fog +0.343 ms @1600 / +1.216 ms @4K, budgets 0.4/1.5, look <= 1 LSB).
   - **Running when this session stopped (subagents die with it: check heartbeats in handoff/live/active/, restart from the task note if stale >15 min):** shading albedo fix (`TASK-shading.md`, data-only, must not touch bloom.hlsl/post.hlsl) and the fix agent (`TASK-fix.md`: canopy bulb shade, single ApplyFog on transparents).
   - **Next for the coordinator, in order:** (1) when shading + fix are done, integrate in a fresh build dir (`build-int`), run_tests all green, rendertest determinism, GPU timings at 1600x900 and 3840x2160 with nobody else rendering; (2) show the owner ONE review: before (build-before) / after captures of qa_gothic_chandelier, qa_gothic_streetlamp, qa_gothic_facade_halo + the Milestone views, timings, and two decisions: **bloom** (research: ours is added at 0.64x vs ~0.04 blended in the references, plus a threshold they don't use) and **brass arms** (specular.md: reflections use full light strength while the visible bulb is 2%, so the arms clip; fixing it changes every emitter's reflection energy); (3) after the owner's OK, one PR per track from main via the worktree (bake, interior, post, specular, fog, shading, fixes; shared files like scene.cfg/tests.cfg/sky_fog.hlsli/interior_mat.hlsli split by section or landed as a [coordinator] integration PR). Ask before each push and merge. (4) Then mirrored puddles.
   - **Careful with resume.py's track list:** this checkout's branch `coordinator/gothic-lighting` is still at c8b9be9, behind main. The engine, qa, geometry, scenery and research-report changes it lists as uncommitted are ALREADY merged on main (#8-#12). Compare against `origin/main` (`git diff --stat origin/main`), or merge origin/main into this branch, before deciding what still needs a PR.
   - **Open small items:** the `luminance` debug view is not wired in post.hlsl (post track); bake's `interiortest` note is stale (15/15 + 16/16 pass now).
   - **Owner decisions made today:** PR per track (ask before each push/merge); **PC only for now** (Xbox moved out of Milestone 1; ID@Xbox needs a registered business + domain the owner isn't paying for yet; console is a Series X; partner account exists, no game created); keep status updates sparse: one message when there is something to review.
   **Earlier hand-over (2026-12-17 afternoon) kept for history:**  nothing committed or pushed this session; about 52 changed paths across 10 tracks are uncommitted in this one worktree on `coordinator/gothic-lighting`. Integrated and tested: Codex's lighting pass (build-int, 15/15), QA verification (quality-review.md section 9), research backfill for six tracks (check 7 passes everywhere). In flight when the session ended (their subagents may have died with it; check each `TASK-<track>.md` and heartbeat): **fog** (lamp in-scatter to budget, then the canopy leak at `qa_gothic_canopy_top`), **specular** (owner: "Soften the bulbs", chandelier bulbs as bright core with falloff, no clipped discs), **engine** (GDK PC port: phase 1 plan + input interface + `STALWART_PLATFORM` CMake option, phase 2 build `gdk_desktop`; the public GDK 2610.0.9661 is installed, owner accepted the EULA). **Queued** (owner approved): the material albedo fix in `TASK-shading.md`, after fog + specular land.
   **Owner decisions still open:** (a) the coordinator recommended pausing Xbox work after the PC GDK port until ID@Xbox answers, and committing the finished tracks (one PR per track, ask before each push) as the next priority; the owner had not answered. (b) The post/bake research findings (bloom added at 0.64x instead of blended, threshold, night glare) change the look: show them with the bulb result before anyone changes bloom.
   **Xbox (updated 2026-12-17 afternoon):** the owner made their Xbox developer account; `xbox seller list` now returns one seller (it gave 403 that morning) and `xbox game list` for it is empty. The owner's console is an **Xbox Series X**. Creating the game in Partner Center is irreversible: ask first, and only when the port needs a real title. Earlier note: the owner had no Partner Center seller yet (`xbox seller list` gave 403). They were given the sign-up links (developer.microsoft.com/games/partner/signup, the Partner Dashboard, docs.xbox.com/home/onboarding, docs.xbox.com/home/setup-install/retail-console-dev-kits) and must register, enrol and apply to ID@Xbox themselves (needs a business number and studio presence). Estimated Series S frame time is roughly 5-8x the RTX 5070's, so a speed pass will be needed; measure on the console before believing that number.
