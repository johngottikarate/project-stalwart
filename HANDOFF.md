# Stalwart: handoff

The project is shared across three AI accounts. Read this first, then `docs/ARCHITECTURE.md` and `docs/WORKFLOW.md` (how sessions coordinate subagents, track ownership in `docs/tracks.json`, branches, pull requests and the CI checks).
The default branch is `main`. [Project repository](https://github.com/johngottikarate/project-stalwart) (renamed from `xbox-cli-demo` 2026-12-18; the old address forwards)
Reuse the local asset cache. If it is missing, ask the owner before running `python -I tools/fetch_assets.py`.
Update it at the end of every session (what changed, what's verified, the restart point) and commit it.
Older checkpoints and the NVIDIA study checkpoint are in `docs/handoff-archive.md`, which is history only. The study's companion folder has its own `HANDOFF.md`.

## Milestone 1, the base scene: definition of done (confirmed by the owner 2026-12-17)

The scene keeps growing: the owner plans to add much more to it. Stalwart grows in **milestones**, and this is the first. Each milestone is a finished, polished, tested state of the scene, so new content always lands on a solid base instead of on half-finished work.

Milestone 1 is done when every line below is true. Then its polishing stops and the next milestone starts. Each later milestone gets its own list like this one, agreed with the owner before work starts. Candidates so far, in the owner's order:
- the physics core;
- more of the district: more flats, the other entrances, the second block;
- the seeded world;
- the game's real name (owner, 2026-12-18): "Stalwart" is a working title for project Stalwart. Renaming touches the code, `stalwart.exe`, the docs and every agent's instructions, so it is a task of its own;
- new weather;
- the Xbox run, paused (owner, 2026-12-17): PC only until the owner sets up a registered business and domain for ID@Xbox. The GDK port stopped after phase 1 (input interface, `STALWART_PLATFORM` option); `gdk_desktop`/`gdk_xbox` stay unbuilt stubs.

New ideas go into the next milestone, not into this one, unless the owner asks for them here.

**1. Content in place**
- [x] The block, courtyard, square with the statue, playground and paths, and the street route to the `entrance_2` porch.
- [x] The hero flat (kitchen and living room) modelled in 3D; other windows use the interior shader.
- [x] The gothic lighting pass merged: chandelier, streetlamps, lamp fog, bloom, per-channel bake, specular (#13–#20, 2026-12-18).
- [x] Mirrored puddles (option D) merged on the hero disc. Owner (2026-12-18): only the hero disc (`entrance_2_approach`, on the walk to `entrance_2`) reflects the scene; the other puddles keep the analytic lamp lobe. Merged as #38 (planes), #39 (tags), #48 (passes, on by default) on 2026-12-18; off is byte-identical to the main before it on the 20 review views, the passes cost 0.020 ms at 1600×900 and about 0.07 ms at 4K (`docs/agent-reports/engine.md`). Checked 2026-12-18: a walking camera (claude-3's sign-off pack, `review/owner-signoff-2026-12-18/ppr-walk`: no popping, no rim shimmer); F11 (61 fullscreen toggles, dedicated VRAM flat, `review/perf/f11/`); the D3D12 debug layer (Graphics Tools installed with the owner's yes: 0 messages over a render and 21 F11 toggles, `review/perf/d3d12debug/`). Up close the walk showed a 20-sided black disc; fixed by #51 (claude-3, street: settled bowls with a smooth natural shoreline, the road's asphalt under the water). The layer is opt-in since #50 (`--d3d-debug`).

**2. Owner sign-off on the review cameras.** Each view is rendered at 1600×900 and fixed time. The owner approves it, and the approval is recorded here with the date. Any issue the owner flags reopens that view.

| View | Signed off |
|---|---|
| Director shots 0–4 (`tools/review/captures.py shots`) | 2026-12-18, owner (with Milestone 1) |
| `hero_closeup`, `qa_hero_from_ground` | 2026-12-18, owner (with Milestone 1) |
| `interior_kitchen_window`, `interior_kitchen_stove`, `interior_kitchen_sill` | 2026-12-18, owner (with Milestone 1) |
| `interior_living`, `interior_living_stenka`, `interior_living_armchair` | 2026-12-18, owner (with Milestone 1) |
| `street_porch`, `entrance_approach`, `street_overview` | 2026-12-18, owner (with Milestone 1) |
| `qa_gothic_chandelier`, `qa_gothic_streetlamp`, `qa_gothic_facade_halo` | 2026-12-18, owner (with Milestone 1) |

**3. Automatic gates**
- [x] `run_tests` green in CI, including `meshcheck`, `layoutcheck` and `interiortest` with zero findings. CI build-test passed on every PR #35–#48 (2026-12-18); locally on ee70b49 20/20, meshcheck 0 failing, layoutcheck 0 failing, interiortest 261/261.
- [x] `rendertest.py` is byte-identical at fixed time (shot 2 at 2 and 5 warm-up frames), and the light switches remove exactly their light. All 20 switch-off frames matched independently baked drop references on `598c34d`. Defaults matched main in 16/20 views. Four views differ by at most one 8-bit channel code. See `docs/design/light-circuits.md`. Re-checked on main 633571d (claude-1, 2026-12-18): switch-off 20/20 exact; the same 4 views differ by one code at 10.5 s (2-8 px of 1.44 M); lookdiff at each view's own time is exact on all 21 views. Owner (2026-12-18): accepted; hunt the cause again only if it is noticeable in game.
- [x] Every visual track's report cites its research (check 7) and answers the ingenuity questions. All 9 pass CI's checks; claude-3's audit of the spirit (2026-12-18) found six gaps, fixed in #42–#47 (shading's techniques now cited, with "no source found" where none was).

**4. Performance, measured on hardware, not assumed**
- [x] RTX 5070, every review camera: GPU at most 4 ms at 1600×900 and 12 ms at 3840×2160. Measured 2026-12-17 22:15 CT: all within 4 ms at 1600×900; at 4K three interior views were over (living 15.2, kitchen stove 14.2, armchair 13.4 ms). Fixed by #24 (merged 2026-12-18 10:03 CT, fb74d29; `docs/agent-reports/perf.md`, "Phase 2"), picture byte-identical. Re-timed on `main` 10:04–10:17 CT, median of 5 at 4K: living 4.32, kitchen stove 4.95, armchair 4.28, kitchen window 4.36 ms; outdoor views got faster too (canopy top 7.14 → 5.98 ms). Ticked 2026-12-18 (claude-2, coordinator).
- **Xbox moved out of Milestone 1 (owner, 2026-12-17): PC only for now.** ID@Xbox needs a registered business, a business domain and email for Partner Center's employment check, and the owner chose not to take on those costs yet. The owner's console is an Xbox Series X; Series S remains the design budget if Xbox returns.
- [x] The controller tested in a windowed run: move, look, shots, pause, hero and age. Owner, 2026-12-18 (about 6:20 PM CT): "i played earlier and my controller worked".

## Now (2026-12-21 2:35 PM CT, claude-2 coordinating)

- #80 (last night's stopping point) had failed its WARP smoke at 4:12 AM CT and sat unseen for ten hours. It passed on a rerun and merged. The device removal is intermittent and its cause is open: codex's diagnostics are #81, its bounded submissions are `engine/warp-chunks`.
- The owner picked anti-aliasing from the fresh-eyes review and gave a broad go-ahead for cleanup and inventive work. Landed 2026-12-21, see "Anti-aliasing is on" below: 4x MSAA that keeps puddle tags and glass right, a jitter-averaged reference picture to measure it against, `--batch` (many captures from one startup) and `--steady` (GPU timing at full clocks).
- `inbox.py status` is now a board of what every agent is doing, and `resume.py` prints digests (`--full` for everything) and lists open pull requests, failed ones first. `gpu_lock.py` now uses the shared checkout's lock from every worktree: before, a run started inside a worktree without `--root` took a private lock beside another render. Start builds and test suites with `gpu_lock.py cpu --who ... -- <command>`: they wait for timings, and timings wait for them.
- `run_tests.py` runs three tests side by side on a machine with 16 threads or more (26 tests in 70 s instead of about 170; `--jobs 1` for one at a time; CI is unchanged). `texqa.py` crashed on every scan added since 2026-12-19; it now knows all 23, follows the scans shaders pick per part, and errors when such a rule moves. Its real leftovers: satellite dishes and air conditioners (wood flakes on steel), flower-box soil (asphalt), cables (rust), intercom and lamp bracket (no scan), block-built entrance doors (rust).
- `geomtest` finds triangles that share a plane (they flicker). Garden kerbs and crossing paved walks are separated: 9.7 m2 down to 1.7, all hidden edges, and that is the test's ceiling.
- Roofs passed the look gate (claude-1, r10), ground snow too (claude-3, r6). They land in that order after anti-aliasing.

## Milestone 2, the scene overhaul (started 2026-12-18)

**Milestone 1 is done.** Owner, 2026-12-18 about 7:00 PM CT: "okay i want to say this is milestone 1 complete. I think we worked hard and did great on the lighting, puddles, and many other things. I think i want the beginning of milestone 2 to be a complete scene overhaul." The views were signed off together with it, from the final pack rendered on main 629505c (`review/owner-signoff-2026-12-18-final/`).

**Part 1: everything to the asphalt's standard** (owner, 2026-12-18: the building walls, the cars and the snow "are all very subpar textures. The texture of the concrete on the ground is very realistic. We need everything to be to that quality."; plan approved with "Yes, start"). The asphalt is a Poly Haven photo scan (colour, normal, roughness) at about 1.5 mm per pixel; the walls use one scan repeated once per panel under procedural stains, and the cars and snow use no scan at all. Done when:
- [ ] Every surface the walk can reach shows scanned detail in colour, normal and roughness at 1.5 mm per pixel or finer, measured by `tools/review/texqa.py` (qa).
- [ ] No visible repeat: each panel, car and snow bank takes its own crop and orientation of its scan (`ScanUv` from the vertex seed).
- [ ] No procedural blotches: dirt, rust and snow follow causes (drips from sills and window corners, rust on sills, arches and door bottoms, snow where it settles), with height-based blending.
- [x] Panel walls (codex, then claude-3, shading; landed by the coordinator 2026-12-19): scanned precast panels. Codex wired the scans, joints and metal over 8 rounds; claude-3 took over (coordinator's steering) and passed the look gate in round 3: a crushed-stone facing under a cast skin (set 9 + the asphalt stones as relief), a per-panel tone, a soot film banded under the joints, joint dirt, seeded sill drips, porch rust only at the drip line. The "polka dots" were set 8's paint flakes (set 8 is painted concrete). GPU at most +0.120 ms at 1600x900 (wall_10m). Scan normals decode through `TexSetNormalMapGrad` (BC5, #66): relief equal before and after. Sheets `review/shading/sidebyside/panel-walls/claude-r3/`, report `docs/agent-reports/shading.md`. Known: at 30 m still lighter than the sunlit photo (lighting), soft drips.
- [ ] Snow (claude-3: street for the bank shapes, shading for `shaders/snow.hlsli`): snow scans, no grid-shaped patches, plough-bank shapes, crystal sparkle.
- [ ] Cars (claude-2 subagent, street): bodies modelled from cited dimensions (panel gaps, chrome, rubber, glass), then scanned paint under a clear coat with rust and chips where cars rust.
- [x] Texture contract (coordinator): up to 32 scan sets with a height map each, a decoded-texture cache so startup stays fast, 10 new CC0 sets (`assets/third_party/polyhaven/CREDITS.md`). Landed 2026-12-19 (`docs/design/texsets.md`): sets at slots 32–159 (`TexSetSlot(s, k)`, 4 maps: albedo, normal, arm, height R16), set ids 4–13 for the new scans, `ScanUv`/`ScanNormal` (8 orientations from the vertex seed; `SCAN_UPRIGHT` keeps gravity) and `HeightBlend` in `src/shared/texset_shared.h`, `texsettest` 65 checks. Pictures byte-identical on the 20 review views; warm startup 6.96–7.01 s (main 6.98–7.14 s), textures upload during BuildScene; texture VRAM 1026 MB (main about 277 MB; BC compression is a later step).
- [x] Block compression, part 1 (codex, engine; landed by the coordinator, 2026-12-19): scan normals are cached as BC5 (stereographic x/y, decoded in `TexSetNormalMap`) and heights as BC4, encoded once into the decoded-texture cache (`src/engine/bc_encode.h`, `tools/bctest.cpp`). Texture VRAM 1004.9 → 700.9 MiB (1.43×). Normal error: 1.14° mean over all 78 M texels, worst set 2.29° (`asphalt_snow`); height PSNR ≥ 45.9 dB. GPU: +0.032 ms at wall_2m, faster on 3 other views. The first run after a fresh checkout encodes for about 12 s; warm loads are +7.5 ms. The 1:1 sheets (`review/engine/sidebyside/bc-textures/`) are indistinguishable (judged by claude-2). **Not done:** BC7 for albedo and ARM (the probe reached 38.2 dB against the 40 dB bar); that is where the remaining 3× of VRAM is (`docs/agent-reports/engine.md`). **Hotfix (2026-12-19 4:13 PM CT, claude-2):** #66 + #67 together stopped startup: `cotton_jersey` (set 20) is 2048x2050 and BC needs whole 4x4 blocks. `LoadPngTexture` now crops any scan to multiples of four (every map of a set alike; 2 rows of 2050 there), the cache version is 3, and `bctest` checks the crop. Found by claude-3 and by the coordinator's set-21 check within minutes of the merge; main rendered nothing in between.
- [ ] Each change shown close up from two angles, the 1600×900 and 4K budgets of Milestone 1 still met, `run_tests` green.
- [ ] Each change passes the look gate (`docs/WORKFLOW.md`, added 2026-12-19 after the owner rejected the first snow banks): a side-by-side sheet of render against reference photo, judged by someone other than its builder, shape and scan built together, and a stop after five render rounds that do not converge.

- [ ] Every visible building part to the same standard (owner, 2026-12-19: "the window panels and everything on the building need to have the same quality. These are gaps that are just going unnoticed."). Inventory: `review/qa/building_inventory.md` from `tools/review/texqa.py` (qa/texqa c48a3e9): 60 parts, 15 meet, 35 below, 10 no scan. The 8 scans it asked for plus the 4k `preconcrete_wall_001` were downloaded with the owner's yes (`assets/third_party/polyhaven/CREDITS.md`); they are sets 14-20 in `data/scene.cfg` since 2026-12-19 (claude-2; startup unchanged, 20 review views byte-identical, `docs/design/texsets.md`). The 4k `preconcrete_wall_001` stays unused: set 8 is painted concrete.

**State at the hand-over to claude-1 (2026-12-19 5:01 AM CT).** Nothing below is on main yet. The full list, with folders and what each needs, is in `handoff/live/TASK-coordinator.md` "Current step".
- Cars (street): `street/car-models` 00788e1 + dda300f (`../stalwart-cars`): modelled VAZ-2101, Moskvich-412, GAZ-24, rust scan, road spray, clear glass behind a switch. Before landing: a vehicle-glass flag in the contract (geomtest and layoutcheck treat any MAT_GLASS as a building window), then `car_clear_glass = 1`; sets 6 and 10 required at load. **Contract part landed (claude-1, 2026-12-19, `coordinator/vehicle-glass`):** `VF_VEHICLE = 2048` in `shader_shared.h`; geomtest skips it for `glass_bitangent` and panes and fails `vehicle_glass` if car glass carries window flags (selftest: a raked windscreen, two new mutations); layoutcheck's window points skip it; `TEXSET_COUNT` 4 → 14, so every scan set is required at load. Left for the cars branch: set `VF_VEHICLE` on car glass and lenses, then `car_clear_glass = 1`.
- Walls (shading, codex): `shading/panel-walls` sent back, scope widened to every concrete and metal part of the building.
- Snow (shading, claude-3): redo on `shading/snow` with the scans; the first attempt (`street/snow-banks` e1d77b6) was rejected.
- QA inventory: `qa/texqa` c48a3e9, reviewed, ready to land (`[qa]` PR).
- Next: assign the frames, sashes, doors, glass, roof and the borrowed MAT_FRAME objects to tracks using the new scans, each through the look gate.

**Inbox: an empty inbox points at the work (2026-12-19, claude-2):** `inbox.py read` and a timed-out `wait` list the agent's open `TASK-*.md` files (by `Owner:`, not done or paused) with their current step, or tell it to ask the coordinator when it has none. Codex had read "nothing new" as "wait for a task" and sat idle for an hour with an open task.

**Snow from its causes on main (2026-12-21, claude-2):** `SnowDepthFromCauses`, `SnowCoverFromDepth`, the scene wind (`SCENE_WIND_TO_X/Z`, SW, cited) and `SNOW_FALL_DEPTH_M` moved from claude-1's roof branch into `src/shared/roof_shared.h` on main, unchanged, without the roof's wiring, so the ground snow can call them now. `rooftest` checks them (each cause moves depth the right way, cover rises with depth, grain hides sooner) with two planted-bug selfchecks. claude-1's branch rebases onto it with no change of its own.

**Inbox: the coordinator's own name, and Cyrillic (2026-12-21, claude-2):** claude-3 sent its ground-snow contract `--to claude-2` while the coordinator's wait read `coordinator`; it sat unseen for 20 minutes. `send` now routes a message for the account that owns an active `TASK-coordinator.md` to the coordinator inbox. stdin is read as UTF-8 (under `-I` on Windows it was cp1252, and Russian search terms crashed `send`). Both are selftested, each check confirmed to fail with its fix undone.

**GPU lock: reused pids (2026-12-21, claude-2):** after a reboot, a Dec 19 ticket's pid belonged to a new svchost.exe and the queue waited on it (Codex blocked). `gpu_lock.writer_alive` now also requires the process to have started before its ticket or marker was written (`t=`, via GetProcessTimes) and to be queryable by this user; selftest 10 covers a reused pid, a system pid and a live writer.

**The owner's games come first (2026-12-21, coordinator):** `tools/gpu_lock.py` holds GPU work while any packaged Unreal game runs (`*-Win64-Shipping.exe`, `*-WinGDK-Shipping.exe`) or a game in its `GAMES` list; `status` says so, and the wait is not a stall. `gpu_lock.py cpu` runs builds and tests at the lowest priority, one at a time on half the cores while a game is open. The old list missed the owner's game, so GPU timings taken on 2026-12-21 after about 4:40 PM CT are not usable. Always call one current copy of the lock: an older worktree's copy does not know this.

**Wall panels no longer repeat their scan (2026-12-21, claude-2 and claude-3; look judged crosswise, passed):** each panel shows four crops of the concrete scan, one per quarter, with its own seam heights and wandering seams that fade by the relief (`weathering.hlsli`). Every storey's panels are worn at their own foot. `albedotest` TestPanelCrops holds the range, the difference between panels and the most repeated wall (window panels at most 1.7 m2; a blank panel still repeats about 3.6 m2, since it is larger than the scan). GPU: hero_closeup +0.12 ms (limit 0.15), entrance_approach within noise. A crack that crosses a seam ends there, faded.

**Washing is cloth (2026-12-21, claude-2; look passed at r3, and again after the triangle cut):** `src/shared/cloth_shared.h` says what a piece of cloth is, how it is dyed and where its pegs and folds are, for C++ and HLSL alike. `src/geometry/hung_cloth.*` (`HangPiece`) hangs garments, sheets and rugs on the balconies and in the yard; folds, sag and narrowing follow from the slack between the pegs. `ShadowPlaneOf` (`lighting.hlsli`) takes the sun shadow's receiver slope from the smooth normal, for cloth only, which removed dark shards. Washing far from every camera gets a coarser mesh. `spectest` checks the rules with planted mistakes. +29,952 triangles, BuildScene +0.12 s (limit +0.15). GPU not proven: street_overview +0.09 ms, street_entry +0.13, both inside the noise (limit +0.05), so it counts towards the street overview performance pass. The cloth does not move yet, and a collar seen from 0.7 m is still an angular tab. Details: `docs/agent-reports/specular.md`.

**Trees have real bark, round trunks and snow with a cause (2026-12-21, claude-2 scenery; look passed at r4b, judged by the coordinator):** `src/shared/bark_shared.h` holds one grain rule for C++ and HLSL: the bark scan (`TEXSET_BARK`) is sheared onto its own tile lattice, so it closes round any stem without a seam and drives relief, normal, colour and snow together. `StemMesher` in `scenery_trees.cpp` builds the stems, `shaders/bark.hlsli` shades them. Snow on the stems is a dusting on the windward side with caps on the limbs; the ground snow map decides the snow at their feet. `treetest` guards it with eleven planted mistakes. 259,978 triangles (limit 270,000), BuildScene -0.44 s. GPU at 1600x900: yard_walk +0.167 ms, street_entry +0.120, street_overview +0.099 (limit +0.10 each). Accepted over the limit because yard and entry stay under 3 ms; the cut (skip bark detail smaller than a pixel in `bark.hlsli`) belongs to the street overview performance pass. Open: the sun shadow's hard step on trunks (engine).

**A thin rain film is as rough as a full one (2026-12-21, claude-1; look passed by claude-2):** `ApplyWetness` (`weathering.hlsli`) mixed the film's roughness into the coat by its coverage, starting from the bare coat's mirror-like 0.05, so damp walls sparkled and lamps drew hard discs. It now mixes by `FilmShare`, the film's part of the coat; `spectest` holds the rule. GPU within noise (street_entry -0.05 ms, noise 0.19; street_overview -0.03, noise 0.35). It does not change the flecks on wet ground with reflection probes (48 against 46 of 1,200 pixels): their cause is still open.

**Entrance doors and small facade parts are in (2026-12-21, claude-1; look judged by claude-2, passed at round d5b):** steel entrance doors after an I-515/5 door in Moscow (kick scuffs, hand grime, primer chips, no streaks under cover), an intercom with keys and speaker, air conditioners with louvre, fan guard and bracket, round dishes, potting soil. Paint finishes are in `ShadePaintedMetal` (`street_mat.hlsli`); a door under a canopy gets no rain film. GPU at 1600x900 against ground snow: entrance_approach +0.01 ms, street_porch +0.05, street_overview +0.07, all within noise. +16,862 triangles. Open: balcony doors, claude-1's next task.

**Ground snow comes from its causes (2026-12-21, claude-3; look judged by claude-2):** `src/geometry/street_snow.*` bakes one map of the district's ground (depth, wear, melt, wind) after everything on it is placed: drift and scour round bodies, cover under crowns and balconies, thawed lines over the heating mains, trodden shortcuts. `SnowGround` in `shaders/snow.hlsli` reads it from `SLOT_SNOW_GROUND` (27). `streettest` and `snowtest` check it. Review cameras: `yard_walk`, `yard_desire_line`, `yard_heating_main`, `yard_from_above`. GPU at 1600x900 against main: street_overview, street_entry and yard_walk within noise (at most +0.08 ms), street_sidewalk +0.15 (noise 0.23). BuildScene +0.39 s. Still old style: the garage and kiosk roofs' noise patches, the heap in the playground, the kerb berms (snow finish, `handoff/live/TASK-snow-finish.md`).

**The scene pass skips what the camera cannot see (2026-12-21, claude-2):** `src/engine/visible_runs.h` cuts the triangle list into short runs with a sphere and a normal cone; order is kept, so pictures stay the same. `runstest` checks every skipped triangle by brute force in 17 views; `--draw-all` turns it off. Saves 0.34 ms in hero_closeup and 0.31 in interior_living, nothing in street_overview, which stays over its 4 ms budget. The depth prepass, the sun map and the lamp faces read a compact position list (`src/engine/depth_mesh.h`, half as many vertices, 12 bytes instead of 112): pictures identical, yard_walk -0.09 ms, street_overview 4.27 to 4.18 ms (within noise). Next for the overview: pixel cost, after trees and laundry are in.

**Roofs and walked floors are in (2026-12-21, claude-1; look judged by claude-2, passed at round 10):** `src/geometry/block_roof.*` builds the roof's membrane as a restricted quadtree with laps, patches, drains, vent-stack aprons and a raised exit; its snow comes from causes (drift, scour, melt, walked lines) and `rooftest` checks it. Material: set 17 tarred gravel. Review cameras: `roof_from_above`, `roof_top`, `rf_drain`, `rf_stack`, `rf_exit`. GPU at 1600x900 against main: roof_top +0.18 ms, roof_from_above +0.24, street_entry none, **street_overview +0.10 to +0.17 (4.25 ms, over the 4 ms budget)**; the fix is the engine's (`engine/visible-runs`). BuildScene +0.21 s.

**Anti-aliasing is on (2026-12-21, claude-2; look judged by claude-1):** `[render] msaa = 4` in `data/scene.cfg` (`--msaa 1` is the old path, byte-identical). Scene, sky and glass draw multisampled; pass 10 resolves colour, puddle tag and depth, pass 11 composites the glass after the puddles, and bloom gets back the light the resolve's weighting removed (slot 19). New capture tools: `--jitter-average N` renders a reference picture, `tools/aa_error.py` measures against it, `--batch FILE` takes many captures from one startup, and `tools/review/steadyab.py` times two builds at full GPU clocks and states its own noise: use it for GPU budgets instead of single perfab medians. New geometry thinner than a pixel is now worth modelling. Hard masks inside a shader still alias: end them with a derivative-wide edge. Report: `docs/agent-reports/engine.md`. **Over budget: `street_overview` 4.12 ms at 1600x900 against 4 ms** (main 2.81); every other timed view is within it, 4K included. The sun shadow map is now drawn once, not per frame (-0.24 ms). Every wall panel used to mix two mirrored crops by pixel rows; fixed, `albedotest` checks it.

**The real game starts in CI on WARP (2026-12-21, codex; landed by claude-2):** hosted Windows CI now generates stand-in assets from the manifest, starts `stalwart.exe --adapter warp` at 320x180, and fails on a non-zero exit, no `startup complete`, or a black frame. The WARP hang was the transparent pass: the shared scene pixel shader stalled WARP on the first glass triangle at -O3 and -Od alike. `scene.transparent.ps` (`SW_TRANSPARENT_ONLY`) keeps only the transparent branch, and is used on EVERY adapter: on the RTX 5070 four views are byte-identical, and the transparent pass is equal or faster (hero_closeup .249 -> .226 ms). So CI tests exactly the binaries that ship. The unreachable fallthrough returns opaque magenta, so a material split that stops matching is seen, not lost. WARP-only: 90 s fence waits. Local replay of the CI step: 66 s.

**Stopping point (2026-12-21 4:05 AM CT, claude-2): every agent stopped clean, everything committed, nothing pushed that is not on main.** Each track's exact restart is in its `handoff/live/TASK-*.md` "Current step". Landed tonight: the snow-from-causes functions (#76), the GPU lock's reused-pid fix (#77), inbox routing and UTF-8 (#78), and the real game starting in hosted CI on WARP (#79, green on its first run, 88 s). Open, in suggested order:
1. **Ground snow (claude-3, `shading/ground-snow` HEAD d45a4dd, `../stalwart-ground-snow`, round 4 of 5):** the baked-causes map (Winstral Sx, melt, wear; 4.74 MB, bake 0.24-0.45 s) replaces the noise. The camouflage blotches are gone: from above, 7/52/40 % bare/transition/snow against main's 63/27/10. My r1-r3 verdict: CONVERGING, with four fixes (relief through deep snow, heating main as a hard dry band, shovelled slabs as a checkerboard, causes not shown); d45a4dd answers all four. Next: r4 sheets to the coordinator and a verdict before r5, then BuildScene A/B, then land. The reference list (teplotrassa, trodden path, drift) is still owed: Commons search was busy.
2. **Roof (claude-1, `shading/roofs-floors` HEAD dca1524, `../stalwart-roofs`, rebased on #76):** budget fixed with a restricted-quadtree membrane: +75k tris over main (was +210k); GPU within +0.3 ms on every view (worst roof_top +0.161). Round 9c is 10.9 % bare from above (target 5-15 %). Step 3b is in: drain sumps with grates, aprons, raised exit threshold. To judge: `review/shading/sidebyside/roofs/roof9c/` and `roof3b/`. Next: BuildScene re-measure after 9c/3b, then land. Nearest giveaway: roof snow has no volume (the Norilsk cornice).
3. **Reflections of the district (codex, `TASK-refl-probes.md`, not started):** glass and car paint reflect only the sky. Courtyard probes, box-projected, captured at load, feeding glass, car paint, wet asphalt and PPR misses. References and a contract first. Codex stopped at 10 % usage with nothing on disk.
4. **Doors and stairwell windows (claude-3, `shading/windows`, paused at d4):** resume after the ground snow.
5. **PVC look gate:** still needs a close photo of weathered white PVC (none on Commons).
Cleanup awaiting the owner's yes: `../stalwart-gsmain` (claude-3's comparison build), and the old worktrees and `review/perf/variants` from 2026-12-19.

**Stopping point (2026-12-19 10:50 PM CT, claude-2): all three agents stopped clean, everything committed, nothing half-done.** Each open track's exact restart is in its `handoff/live/TASK-*.md` "Current step". On main: windows (#74) and entrance steps (#75). Open, in suggested order:
1. **Ground snow (not started; recommended first):** the yard and street snow is hard-edged camouflage blotches, the most-seen giveaway left. Give it to claude-3 (`shaders/snow.hlsli`), driving cover from causes with claude-1's shared `SnowDepthFromCauses` / `SnowCoverFromDepth` (on `shading/roofs-floors`, so land or cherry-pick that contract first): building lee, paths, trees.
2. **Doors and stairwell windows (claude-3, `shading/windows`, door round d3 of 5):** steel entrance door converging; the rain-shelter hook (`panelPos.y` on unpanelled painted metal) is in. Next d4: sheltered chips only at the kick and hand bands, darker primer, then the balcony door and the stairwell windows. That branch still holds its pre-landing window commits: rebase it onto main first (the landed copies drop out).
3. **Roof (claude-1, `shading/roofs-floors`, HEAD d9c2633):** snow from causes converging (12.9 % bare, the flat-roof target 5-15 %; the spb photo's near roof is pitched metal, not a reference for bare fraction). Membrane detail 3a is OVER budget (blocks 691k vs 481k tris, BuildScene +1.3-1.8 s vs +0.5): smooth the stack terms at source first, then the Norilsk sheet and step 3b.
4. **WARP smoke in CI (codex, `engine/warp-smoke`, nothing pushed):** system WARP works; the frame never finishes in the transparent pass (fence 11; PPR resolve, fence 10, completes). Restart: split the transparent draws into fenced batches to find the failing range. Never raise the timeout or skip passes.
5. **PVC look gate:** pending a close photo of a weathered white PVC window (none on Commons; the owner may take one).
Timing tonight ran with `STALWART_IDLE_UTIL=10` (the owner's video); unset it on an idle machine.

**Entrance steps (2026-12-19, claude-1, phase 2b walked floors; landed by claude-2):** `BuildPorchSteps` (`src/geometry/block_roof.cpp`) builds every porch, the street track's hero porch included: one extruded profile per 4 cm column, worn by the shared `Footfall` field (`src/shared/roof_shared.h`), with dished treads, chipped arrises (loss capped at 45 mm, `rooftest`), L50x50 nosing angles in yellow paint worn to bright steel on the walked line, cast cheek walls in the plinth's peeling paint (band path, one `IsFacadeBand` predicate shared by `ShadePanelScan` and `geomtest`), and a 12-sided handrail pipe. `MAT_TREAD` 29 (set 18, cited albedo 0.20-0.40, raw 0.273/0.274/0.274 at 2/10/30 m), MAT_COUNT 30. `ApplySnow` thins the snow on the walked line (`TreadSnowKeep`). `layoutcheck` now treats a steep first hit within 5 cm above and 4 cm behind a walkable top as that top's edge (a chipped arris), and its envelope is fixed at risers. GPU 1600x900 vs main (claude-1, 5 interleaved runs, measured with the roof work on top, so an upper bound): rf_steps_3 +0.035, entrance_approach +0.035, street_overview +0.123, qa_gothic_canopy_top +0.102 ms. BuildScene +0.37 s (budget +0.5). The roof (snow from causes, membrane detail) continues on `shading/roofs-floors`; it is over its triangle and BuildScene budgets and lands when it passes.

**Windows (2026-12-19, claude-3, shading phase 2a; landed by claude-2):** wooden windows are paired-sash joinery to GOST 11214-86 (box, stepped sashes, beads; every window in front of a modelled room gets the real inner sash and pane, the inner pane on a reduced glass path, `VF_INNER_PANE`). Frames use the painted-wood scan (set 14): crazed, greyed film with peel islands driven by exposure, means held at distance. Glass carries set 21's grime. White PVC refits (`MAT_PVC_FRAME` 27, set 15's low-frequency colour, UV yellowing, AO grime, EPDM gaskets, a lapped tilt-turn sash, a snow-holding drip sill) and plywood boards (`MAT_PLYWOOD` 28; MAT_COUNT 29). Raw albedo by `review/windows/albedo_exact.py` (each pixel inverted through its own response to forced 0..1 renders, so the post chain and footprint drop out): wood 0.399/0.400/0.405 and PVC 0.555/0.556/0.562 at 2/10/30 m, both inside cited ranges; albedotest checks the shader's measured value (`albedo_shader`). GPU 1600x900 vs main (perfab, 5 interleaved runs, the owner's video playing, so +-0.2 ms noise; `review/perf/ab/landing_windows_final.json`): win_up -0.18, win_right +0.24, wall_10m +0.05, wall_30m +0.15, street_overview +0.10, entrance_approach -0.20 ms. The first re-time found win_right +0.37 (the inner pane at full glass cost); fixed before landing. **Look gate:** wood passed (round 3); PVC converging, pending a close reference photo (none on Commons). Doors and stairwell windows are in progress on `shading/windows`. Report: `docs/agent-reports/shading.md` "Windows (phase 2a)".

**BC7 colour and ARM (2026-12-19, codex, landed by claude-2):** scan albedo is BC7_UNORM_SRGB and ARM BC7_UNORM (`src/engine/bc7_encode.h`, modes 6/1/3 with a partition search), encoded across all loader threads. The encoder judges itself: an image whose mip-0 PSNR misses the floor (38.5 dB albedo, 40 dB roughness) stays RGBA8 (`ApplyScanColorFloor`); today only set 6 asphalt_snow albedo (37.93 dB). Texture VRAM 1056.6 -> 400.6 MiB (2.64x on the same 21 sets; 3x is past this format set's ceiling, budget re-set). The 1:1 sheets are indistinguishable (`review/engine/sidebyside/bc7/`). GPU faster on 4/4 views. Cold first run +3.2 s (budget main + 5 s). Warm readiness +26 ms is a recorded miss (source fingerprinting), hidden behind BuildScene. Report: `docs/agent-reports/engine.md` "BC7 for scan albedo and ARM".

**Startup smoke test in CI (2026-12-19, claude-2):** `assetcheck` (tools/tests.cfg, ci = 1). Twice today, two PRs that each passed CI stopped startup together (the cotton 2048x2050 maps against BC; set 21 missing from the manifest). The manifest now records each image's header, and assetcheck replays startup from it through the engine's own code: the file list (`ReadEngineSettings` + `kScanMapFiles`, now shared with main.cpp), the crop rule (`ScanLoadExtent`), and the real `LoadPngTexture`/`EncodeScanTexture` on stand-in PNGs with the recorded headers. Where the assets exist, it compares every recorded header with its file. It catches both of today's breakages (tested by removing the crop, and with main's manifest). 2.8 s without assets, 4.9 s with.

**Glass grime (2026-12-19, claude-2):** ambientCG SurfaceImperfections008 is texture set 21 (`TEXSET_GLASS_GRIME`), made by `tools/make_glass_grime.py`; its opacity is the height slot (BC4, `TexSetHeight`); +50.8 MB texture VRAM (1056.6 -> 1107.4 MB), 4 views byte-identical. For claude-3's windows (phase 2a). Inbox names are accounts, and a wrong one (Codex read "engine") now fails loudly.

**Steering (2026-12-19):** the owner made steering and reassigning agents the coordinator's job. It goes through the inbox (`tools/handoff/inbox.py`, `docs/WORKFLOW.md` 6a), so claude-3 and Codex get corrections without the owner pasting them. An agent that has sent a round runs `inbox.py wait` and wakes on the reply, and the coordinator waits on its own inbox the same way, so nobody relays "done" (verified: the selftest, and an end-to-end wait on the coordinator inbox that returned when a message landed and timed out with exit 2 when none did).

Further parts of the overhaul are agreed with the owner before they start.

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
- **Shade plane (added 2026-12-17).** `PointLight.shadeY` (the former `pad`, layout unchanged): a light's shade
  applies only to receivers above that height (`LightShadeAt`, 2 cm fade band; `LightShadeSplitY` for the fog chord).
  A canopy slab then hides its bulb from the fog and the wall above while the soffit, door and steps stay lit.
  `src/geometry/slab_shade.h` fits the cone to the slab's open outline; `lighttest` and `fogtest` check it.
- **Switched light channels.** 4 hero, 5 living, 6 street, 7 spare, from `FrameConstants.lightSwitch`, `[lights]`
  and `--switch living=0,street=1`. The bake stores each channel separately so switching stays live.
- **Debug views.** `--debug-view no_bloom|bloom_only|no_fog|fog_only|luminance|direct|indirect|specular|emissive|albedo`
  and `--debug-light N` (one light only). The tracks implement each view in their own passes.
- **Bake hooks.** `SceneGeometry::bake` is uploaded to `SLOT_BAKE`; `shaders/bake.hlsli` is the only reader.
- **Street lamps** sit in their lenses (radius 0.16–0.18 m), aimed down (70 degree beam, 5 % spill) on the street circuit.
- **Baseline.** `build-before/` is a frozen copy of bc9682f with its own data; every "before" comes from it.
- Findings to fix: the facade cloud and banded lamp halo come from post.hlsl's 40 spiral taps over the 1/4 and
  1/16 bloom textures; the chandelier arms glow from the 1/max(d^2, 0.04) falloff a few centimetres from the bulbs.

## Next after the lighting pass (owner approved 2026-12-17): mirrored puddles

The owner chose **option D, pixel-projected planar reflections for ground water** (`docs/agent-reports/specular.md`, "Puddle reflections: options"). Today a puddle mirrors only the analytic lamp lobe, so the porch bulb reads as a glowing ball on the road. With D, puddles mirror the door, canopy, posts and wall from the frame already drawn, for an estimated 0.1 ms at 1600×900. The bulb stays the analytic lobe, so it is never counted twice or lost off-screen. Start it only once the lighting pass is merged.

- **Coordinator first (contract):**
  - Add the new shader (`reflect_plane.hlsl`) and a test (`tools/pprtest.cpp`) to `docs/tracks.json`.
  - Agree the HDR alpha channel's new use (reflection weight and lamp flag) with the engine and post tracks.
  - Agree the water plane heights with street (`StreetPlan`).
  - The engine's first compute pass and its UAV flag on the HDR target are engine-track work.
- **Keep from option A:** puddle normal `(0,1,0)`; ripple only while it rains.
- **Progress (2026-12-18, claude-1 coordinator):** contract merged (#30). Step 0 measured: the HDR target's UAV flag alone costs nothing measurable (all-pairs paired median −0.008 ms at 1600×900, −0.012 ms at 4K; per-view noise ±0.1–0.2 ms), so the plan keeps the flag on the HDR target and drops the separate composite fallback (`docs/design/puddles-ppr.md`, "Step 0 measured"). Merged: street `PuddlePlane` records (#38), specular HDR alpha tags (#39). In flight: the engine passes (claude-3, `engine/ppr-passes`; its CPU test `tools/pprframetest.cpp` is engine-owned), `pprtest` (codex, qa). Owner decisions still open: the hero disc (street proposes `entrance_2_approach`) and the puddle review cameras.
- **Done when:** the porch puddle mirrors the lit door and canopy in `qa_gothic_facade_halo`. A walking camera shows no flicker. `rendertest.py` hashes stay byte-identical. Measured cost ≤ 0.2 ms at 1600×900.

## What this is

An original real-time **DirectX 12** scene for Jonny (the owner): a nine-storey Soviet-era (Brezhnevka-style)
precast concrete panel block in a foggy microdistrict courtyard on a late-winter evening. It is chilling,
cinematic and explorable, in the style of a 2000s GPU tech demo. The long-term goal is Xbox (see "Console path").

- **Design reference:** a completed static study of NVIDIA's 2000–2007 demos. It is not in this repo and must never be committed, because it contains NVIDIA material. The ideas used are listed in `docs/ARCHITECTURE.md`. All code, names and text here are original.
- **Look reference:** real buildings, documented on Wikipedia's Khrushchevka and Brezhnevka pages: 9–17 storeys, 2.7 m ceilings, flat bitumen roofs, a grid of separating panel seams, drab grey. Copyrighted photo books (Eastern Blocks II, RBTH, Hyperallergic) were used for mood only.
- **Assets:** CC0 Poly Haven textures and sky, not stored in git. Run `python -I tools/fetch_assets.py` (downloads about 157 MB and verifies MD5 against `assets/manifest.json`). Credits are in `assets/third_party/polyhaven/CREDITS.md`. Set 21 (ambientCG glass grime) is made, not downloaded: the manifest's `how` gives the steps. **Adding or replacing a scan:** add it to the manifest, then run `python -I tools/fetch_assets.py --record-headers`. CI's `assetcheck` replays startup's file checks from those headers (it has no assets and no GPU) and fails when startup would stop.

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

**Stopped 2026-12-19 6:02 AM CT (claude-1 coordinator, owner's word; Codex out of usage). Resume in this order** (full detail in `handoff/live/TASK-coordinator.md`, last log entry):
1. Fast-forward the shared checkout to main (owner's yes first) so `tools/gpu_lock.py` is there; claude-3 and Codex were told to use it.
2. Cars, `street/car-models` (`../stalwart-cars`, 3 commits): lookdiff `review/perf/variants/cars3` vs `cars2g` through the GPU queue (expect byte-identical), then the 3 checks, push, PR. Landed for it: #58 (`VF_VEHICLE`, every scan set required).
3. Snow (claude-3, `../stalwart-snow`, c71c3bd + b6bb016): review its timing, sheet and the BuildScene budget (about 2.7 s vs main 1.95 s) before pushing.
4. Walls (Codex, `../stalwart-panel-walls`): round 6 (set 7) rendered, round 7 (set 8) not; round-6/7 code is uncommitted in the worktree. Judge round 6 against the photo first.

**GPU lock (claude-1, 2026-12-19 5:40 AM CT).** claude-3's snow timing deadlocked: its own shell lock wrote `GPU_BUSY`, and the `perfab.py` inside waited 30 min on that marker and stalled with nothing timed. Fixed with one lock for everyone, `tools/gpu_lock.py` (`run`, `status`, `--selftest` in CI): the holder's marker text goes into `STALWART_GPU_TOKEN`, so tools inside the wrapper treat the marker as their own. `rendertest.py` and `texqa.py` use it; the untracked review tools in the shared checkout (`review/perf/tools/perfab.py`, `lookdiff.py`, `f11_leak.py`) honour the token too. Rule in `docs/WORKFLOW.md` "Every session" 6, `CLAUDE.md`/`AGENTS.md` rule 8.

**GPU queue (claude-1, 2026-12-19 6:00 AM CT).** `gpu_lock.py run --estimate N` queues a ticket in `handoff/live/gpu_queue/`; the GPU goes first come first served, `gpu_lock.py status` is the shared board (holder, minutes left, queue with start times), patience is the work ahead + 15 min. The shared checkout's perfab/lookdiff wait for queued tickets instead of jumping them. Prompts carry a GPU plan (batches, estimate, order): WORKFLOW "Every session" 6 and the brief template.

1. Run `python -I tools/handoff/resume.py`. Wait out any active heartbeat, then start one subagent per open track it lists (`docs/WORKFLOW.md`, "When usage runs out"). Coordinator work stays with you: integration, timings, this file and the owner's questions.
2. **State at hand-over (updated 2026-12-18 01:35 CT, claude-1 coordinator):**
   - **On `main`:** the gothic lighting pass, landed as #13–#20 (2026-12-17 23:10 CT to 2026-12-18 00:11 CT). The owner's shared checkout is on `main`; the merged branches, `coordinator/pr-split-integrated` and `refs/checkpoints/pr-split-source` were deleted with the owner's yes. Owner review package: `review/owner-2026-12-17/README.md`.
   - **Owner decisions from the review** (README "Owner decisions", 2026-12-17 22:35 CT): bloom switches to the reference-style blend (post); no global exposure change (revisit with auto-exposure); brass-arm reflection strength fixed for all lamps (specular); the three 4K-slow rooms are fixed before Milestone 1 sign-off; the darker living room stays.
   - **Review fixes in flight (2026-12-18), three stacked PRs:**
     1. `[coordinator]` contract: `LightSeenTransmit` in `light_desc.h` (the share of a lamp's radiance you see on its emitter; `LightEmitterRadiance` is computed from it) with `lighttest` checks; `FrameConstants.debugPad0` renamed `bloomBlend` (no layout change); the first culture audit's report; this file.
     2. `[specular]` reflections at the radiance you see: every reflection lobe of a point light is scaled by `LightSeenTransmit`; diffuse unchanged. Brass arm/stem clipped pixels 506 → 0 (light 22's specular view), second angle 623 → 84; street lamps byte-identical; scene pass +0.018 ms at 4K. `docs/agent-reports/specular.md`.
     3. `[post]` reference-style bloom: `lerp(scene, blur of the whole picture, [post] bloom_blend = 0.04)`, no threshold, firefly weight off (`src/shared/post_bloom.h`); the engine reads the key. Ceiling wash over the chandelier +2.1 → +0.2 levels; bloom + post 0.431 → 0.290 ms at 4K. `docs/agent-reports/post.md`.
     Integrated check (`build-int`): 0 warnings, 17/17, repeat byte-identical, `bloom_blend = 0` equals the `no_bloom` view (`review/coordinator/integration/`).
   - **Carry the culture into the next milestone.** Build one piece of work that serves several systems, check visual changes close up, and publish measured misses alongside the wins. The entrance canopy is the model: one shade fitted to the actual slab serves direct light, fog, and baked bounce while the underside stays lit. The owner review used close-up crops to inspect the bulb, streetlamp halo, and facade, and recorded all three interior views over the 4K budget. See `src/geometry/slab_shade.h` and `review/owner-2026-12-17/README.md`.
     1. **Research before implementation.** Put real-world references in the visual track brief or report and say which choices they inform before building.
     2. **Record QA's ingenuity judgment.** For each visual track, write the grade and one concrete reason grounded in the code in QA's Ingenuity review table.
     3. **Check close up from two angles.** Link both views in the track report so QA can see whether the change holds up as the camera moves. The soft chandelier bulb was the audit's example of a change whose review evidence needed a second close-up angle.
   - **Next for the coordinator, in order:**
     1. Land the three PRs. Ask the owner before each push and, separately, before each merge. Done: #21, #22 and #23 are on `main` (4794a81). Approval trail after them (2026-12-18 CT): #24 pushed on "Push and open PR", merged on "merge it once CI passes" (auto-merge, 10:03); #25–#27 pushed on "Push all three", merged on "merge them once CI passes" (auto-merge enabled 10:27; #27 merged 10:30; #25/#26 failed `check_pr_test`'s Shortcut rule, fixed by one sentence each and re-pushed under the same approval). Hand-over tools: `python -I tools/handoff/check_modes.py` 7/7 PASS (10:40 CT; the earlier 4/4 was a smaller first version).
     2. **4K perf: done.** Merged as #24 (fb74d29, 2026-12-18 10:03 CT): depth prepass with the shaded draw at EQUAL in reverse triangle order, indoor light span, no indoor sun shadow. Re-timed on `main`: rooms at 4K 4.28 to 4.95 ms; section 4's box is ticked. Details in `docs/agent-reports/perf.md`.
     3. Follow-ups the review fixes left: the kitchen pendant's bell glow is not a reflection source (needs a shade radius in `PointLight`, owner's call); `posttest.cpp` landed with #23; `spectest.cpp` landed with #31 (60 checks); a motion check for shimmer with the firefly weight off; about 9 % of `qa_gothic_chandelier` still clips with no bloom (scene exposure: see auto-exposure).
     4. **Auto-exposure design** by codex: `docs/design/auto-exposure.md`, landed with the hand-over tools (`check_modes.py`, `checkpoint.py`, `resume.py`) in the `[coordinator]` team-tooling PR, 2026-12-18. Manual exposure stays the shipped default until the owner approves the comparison.
     5. **Mirrored puddles** (section above; `docs/design/puddles-ppr.md`). The contract landed as #30 (2026-12-18): slots 24–26, `FrameConstants.ppr` at 384 (432 B in all), `src/shared/ppr_shared.h`, `SceneGeometry::PuddlePlane`, `[ppr]`, `ppr_confidence` and the `reflect_plane.hlsl` compute stubs, disabled and byte-identical. Step 0 (the HDR UAV flag timed alone) is running in `../stalwart-s0` (`review/perf/run_ppr_s0.log`). Waiting on the owner: which porch disc is the hero disc, and the review cameras. Then street (`PuddlePlane` from `StreetBuilder::Puddles`), specular (receiver and emitter tags), engine (the two compute passes) and qa (`pprtest`) work in parallel.
     6. **Milestone 1 fixes landed 2026-12-18:** #32 closes the plinth at all 14 stair-tower jambs (`geomtest`: 7/7 doorways clear, 126/126 jamb rays); #33 adds the verge soil skirt (`scenerytest --strict-seams`: 0 exposed runs, fails only `seam_height` by design) and ends the walk at the door leaf (`route_door_out = -0.03`). Light-switch circuits (#41) and the QA perf grade with a second chandelier angle (#35) landed. Later the same day: #49 ticked the gates; #50 made the D3D12 debug layer opt-in (`--d3d-debug [on|gpu]`, messages and a count line in `stalwart.log`); #51 fixed the hero puddle up close. The owner passed the controller test. Left: the owner's sign-off on the review cameras (section 2), pack re-rendered on main 629505c in `review/owner-signoff-2026-12-18-final/`. Then the **physics core** (`docs/design/physics-core.md`).
   - **Culture audit, first run** (`docs/audits/2026-12-18-0026.md`). Done from its list: this file reconciled with `main`; the stale task notes archived in `handoff/live/archive/`. Approvals: #13's merge ("merge it") and #14's auto-merge ("Turn on auto-merge") were asked separately; for #15–#20 the coordinator enabled auto-merge after the owner's "Push branch N", reading it as a yes to a question that bundled push, PR, auto-merge and Auto-fix. There was no separate merge approval; the coordinator raised this with the owner on 2026-12-18 and now asks about pushes and merges separately. Still open: QA grading of the visual tracks' Ingenuity sections and second-angle evidence for the bulb change; a read-only resume and a heartbeat-only command for the auditor.
   - **Accounts and process:** `claude-1`, `claude-2`, `codex` (commit trailer `Agent-Account:`, `docs/WORKFLOW.md`); `docs/TEAM.md` (who is who, task log); `docs/CULTURE-AUDIT.md` with `.claude/agents/culture-auditor.md`. The owner's desktop folder `D:\Desktop\Stalwart` has the start prompt for each account and the auditor. GPU work: wait while `handoff/live/GPU_BUSY` exists or `cs2.exe` (or another game) runs; `nvidia-smi` does not list games.
   - **Housekeeping:** `review/fixes/timing/*.png` is ~900 MB of gitignored frames; `build-post-base/` was made by the post agent: ask the owner before deleting either. The owner's desktop "Play Stalwart" still opens `build-resume`. Open small items: `luminance` debug view not wired in `post.hlsl`; `vram.py` invalid-sample skip; the light switch shares the `flicker` field (lamp 31, entrance and stair lights not switchable); blocky snow masks at `qa_gothic_canopy_top`; lamp 32's hard V cone.
   - **Owner preferences:** times in US Central, labelled CT; sparse updates, one message when there is something to review; PC only for now (Xbox paused: ID@Xbox needs a registered business; console is a Series X; Partner Center game creation is irreversible, ask first). Earlier hand-over notes: `docs/handoff-archive.md`.
3. After the base scene, the roadmap: the physics core in `src/physics/` driven by Director time, reusing the AO BVH and `meshcheck`'s contact graph. Then the seeded world (Ingenuity table). Xbox is paused (PC only, owner 2026-12-17); the console path below stays for later.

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
- Save a recoverable checkpoint of unfinished edits before a Git operation that could affect them. Include untracked source files. Ask the owner before discarding work or rewriting shared history. Pushing a reviewed branch that passes the three checks and turning on its auto-merge need no question (owner, 2026-12-18): CI gates the merge.
- Give each subagent a base commit, its own files and a concrete completion check. Keep shared interfaces under the coordinator. At a pause, each track records its changed files, verification results, known gaps and next command or exact restart point.
- For independent work, keep the split used during recovery. Assign render and performance work, focused tests, and source or geometry review to separate subagents. The coordinator integrates and verifies the full scene, then updates this handoff.
- Verify the integrated build with `SW_DEV_STUBS=OFF` and an empty `SW_EXTRA_SOURCES` before marking a track complete. Record the commit, build configuration, tests and renders actually checked. Keep preview output, credentials and NVIDIA research materials out of commits.

- **References first, every time.** Before building anything visual (geometry, shaders, props, interiors, layout, lighting), look up real-world references online, such as photos and descriptions of Soviet microdistricts, panel blocks, courtyards and monuments. Base the work on them and paraphrase. Cite the sources (URL plus what each told you) in that track's `docs/agent-reports/*.md`. Put this as step 1 in every subagent brief too. The owner isn't an artist and wants a natural, real-world look, not something invented from scratch.
- Original code, names, text and assets only. Never add NVIDIA study material, decompiled code or demo files.
- Ask the owner before downloads, installs, deletions, or `xbox` commands that change anything. Pushes and merges: see rule 6 in `CLAUDE.md`.
- Python helpers: standard library only, run with `python -I`.
- Commit author for this repo: `Jonny <owner's email>` (set locally in `.git/config`).
