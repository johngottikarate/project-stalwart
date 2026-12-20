# Quality and realism review (track: qa)

Status: **INTERIM, 2026-12-16, about 19:30.** The interior and street build tracks are still working in the same
tree. Everything said here about their work describes the files on disk at the time of review, not finished work.

- **Interior:** I built and measured a snapshot: HEAD plus the interior files and `data/scene.cfg`, copied at 19:08 into a
  scratch export of HEAD.
- **Street:** I reviewed it from source and its report only. The shared tree did not compile during this session:
  `src/geometry/street_plan.cpp(197)`, where `StreetPlan::Drop` is both a member function and a nested struct.
- **Baseline:** the earlier capture set was taken at cd936a2. Its render hash matched HANDOFF (`960c5c73...`).

## 1. What this track delivers

| Path | What it is |
|---|---|
| `docs/standards/realism-reference.md` | Yardsticks R-01..R-62 with sources (SNiP, GOST, the II-49/P-44 series, NKBA, vehicle specs), uncertainty, decisions and gaps |
| `data/realism_limits.cfg` | The same limits as machine-readable INI, read by `layoutcheck` and the review scripts |
| `tools/layoutcheck.cpp` | Checks the semantic layout records (`layoutBoxes`, `layoutPaths`) against the scene's real triangles. Registered in `tools/tests.cfg` as `[test.layoutcheck]` (ci = 1) |
| `tools/review/swreview.py` | Shared helpers: INI reader, engine runner, log parser, PNG reader and writer, camera projection |
| `tools/review/captures.py` | Fixed capture sets: views, director shots, a lateral parallax sweep, a walk to the entrance, determinism |
| `tools/review/perf.py` | Per-pass CPU and GPU timings, the median of N runs, compared against a baseline |
| `tools/review/pixelcheck.py` | Image statistics, plus a parallax sweep that tells a flat card from real depth behind the hero window |
| `tools/review/probes.cfg` | Hand-placed probe paths, for routes the build tracks have not yet recorded |
| `tools/review/baseline_perf_2026-12-16_rtx5070.json` | Tracked copy of the perf baseline (`review/` is gitignored) |
| `data/scene.cfg` `[view.qa_*]` | Six review cameras: hero grazing (now from the right, since the stair tower blocks the left), hero from the ground, inside the hero window, entrance door, porch side, curb walk |
| `review/qa/**` (gitignored, local only) | Test logs, scene exports, `baseline-2026-12-16/` and `interim-interior-1908/` capture sets, `baseline_perf.json` |

### 1.1 layoutcheck

```
layoutcheck [--cfg data/scene.cfg] [--limits data/realism_limits.cfg] [--json out.json] [--export scene.json]
            [--probes tools/review/probes.cfg] [--verbose] [--timing] [--with-selftest]
layoutcheck --selftest
```

The exit code is the number of failing rows (100 means a usage error). The tool calls `BuildScene` with its stdout
muted, builds its own deterministic BVH over all opaque and transparent triangles, then runs these checks:

| Row | Checks |
|---|---|
| box.sanity | Finite values and known kinds. A box that is flat in exactly one axis (a pane) is a warning. |
| box.dimensions | The `[dim.*]` ranges, matched by kind and name substrings: ceiling, room area and depth, worktop, appliances, radiator, door leaf, sill board, clearance depths, parking bay, play and bin areas. |
| box.containment | Objects and clearances lie inside a room. Objects set in a wall opening (`[containment] exempt`) are skipped. A window board's reveal counts as room (`host`, `host_rise`). |
| box.overlap | Oriented-box penetration between furniture and appliances. Pairs in `[overlap] allow` may overlap: things standing on or stored in another object. |
| box.clearance | Clearance volumes (walk zones, door and appliance swings, chair pull-out) contain no triangle. |
| box.support | Floor objects stand on an up-facing surface, wall items touch a wall and ceiling items a ceiling. On failure it reports how far the nearest surface below is. |
| path.sanity, path.width | Width and clear height for each path kind. For vehicles, `width` is the swept envelope as `interfaces.h` defines it. |
| path.envelope | A box swept along the path, `width` × clear height above the sampled ground, stays free of triangles. |
| path.steps, path.slope | Riser heights, running slope over 1 m, and cross slope. |
| path.turning | Fillet radius against the vehicle's minimum radius, and swept width including off-tracking. |
| site.distances | Play area, bin area and parking against windows and entrances (SNiP 2.07.01-89, SanPiN 42-128-4690-88). |
| site.lighting | Walk paths against outdoor lamps. Warnings only. |
| scene.config | Floor height, curb height, path widths and courtyard size in `scene.cfg`. |

`--with-selftest` is the CI form. It first runs the synthetic scene with planted faults: floating shelf, overlapping
units, stove outside its room, blocked fridge door, sharp car corner, 0.3 m riser, 10 % ramp. Each mismatch counts
as a failure, so the detectors cannot rot silently. Its last line, which `run_tests.py` prints, states the case
plainly. With no records yet:
`layoutcheck: pass (0 failing checks; 0 boxes, 0 paths; nothing to check yet; selftest passed)`.

### 1.2 Captures, perf and pixels (standard library, `python -I`)

- `python -I tools/review/captures.py --label NAME [--build DIR] [--sets views,shots,lateral,walk,determinism] [--reanalyse]`
  writes `review/qa/NAME/`: PNGs, the log of each run, `timings.json`, `pixel.json`, `scene_export.json` and an
  `index.html` contact sheet.
- `python -I tools/review/perf.py [--build DIR] [--out f.json] [--save-baseline]` renders five fixed shots, five
  runs each at warmup 30, and prints the median, minimum and maximum per pass. It exits 1 when a pass is more than
  15 % and 0.05 ms slower than the baseline. Without `review/qa/baseline_perf.json` it compares with the tracked
  RTX 5070 copy.
- `python -I tools/review/pixelcheck.py sweep review/qa/NAME/lateral/sweep.json` rectifies the hero glass in nine
  side-stepped frames and estimates the depth layers behind it. It exits 1 on a flat card or a clipped image.

## 2. Test results

| Tree | Result |
|---|---|
| Shared working tree, `tools\build.cmd build-qa` | **Does not compile**: 21 errors in `street_plan.cpp` (street track, mid-edit), log in `review/qa/tests/build_shared.txt`. `layoutcheck.cpp` itself compiles. |
| HEAD + qa files only (scratch export), `build.cmd build-ci` | 0 warnings. `python -I tools/run_tests.py build-ci`: **9/9 passed** (geomtest, aotest, scenetracktest, directortest, scenerytest, propstest, treetest, squaretest, layoutcheck). layoutcheck: "pass (0 failing checks; 0 boxes, 0 paths; nothing to check yet; selftest passed)" |
| HEAD + interior snapshot 19:08 + qa | Build has 0 warnings. `layoutcheck --with-selftest`: **FAIL, 5 rows, 76 boxes, 0 paths, selftest passed**. With `[interior] enabled = 0` it passes with "nothing to check yet". |
| Baseline (cd936a2, earlier today) | All tests pass. rendertest identical (SHA 960c5c734f7b...). The real-scene layoutcheck has nothing to check. With `--probes`, 4 rows fail (section 4.2). |
| `python -I tools/ci/check_pr.py --track qa --head WORKTREE` | rc 1, 41 problems. All but one concern other tracks' uncommitted files or their `scene.cfg` and `tests.cfg` sections. The one that concerns my own change is a **false positive in check_pr**: appending `[test.layoutcheck]` after a blank line counts as a change to the section above it (section 6, C-1). I confirmed it against the base `tests.cfg`. My `[view.qa_*]` block no longer trips it; I removed my comment line above the first header. Log: `review/qa/tests/check_pr_qa.txt`. |

## 3. Measurements

Hardware: NVIDIA GeForce RTX 5070. Resolution 1280 × 720. Perf numbers are the median of 5 runs at warmup 30;
GPU times in ms.

| Shot | Baseline total GPU | Interior snapshot total GPU | Change | Notes |
|---|---:|---:|---:|---|
| shot 0 @ 7 s | 1.190 | 1.184 | −0.006 | |
| shot 2 @ 10.5 s | 0.973 | 0.932 | −0.041 | transparent pass +0.016 |
| hero_closeup | 0.831 | **1.205** | **+0.374** | scene +0.243, transparent +0.127 |
| entrance_approach | 1.007 | 0.984 | −0.023 | |
| qa_hero_from_ground | 0.822 | 0.933 | +0.111 | |

The hero_closeup increase is the expected cost of real rooms and is well inside the 2.2 ms warning level.
`perf.py` flags it as a regression, so re-baseline (`--save-baseline`) when the interior is accepted.

| Scene | Baseline | Interior snapshot |
|---|---:|---:|
| Vertices | 1,039,690 | 1,092,737 |
| Opaque triangles | 725,243 | 760,665 |
| Transparent triangles | 0 | 8,496 |
| Lights | 26 | 28 |
| Markers | 10 | 12 |
| BuildScene | 2.7 s | 3.0 s |

Files: `review/qa/baseline_perf.json` and `review/qa/interim-interior-1908/perf.json`.

**Determinism:** hero_closeup and lateral_00 are byte-identical across warmups, in both sets.

**Hero window parallax**, from `pixelcheck sweep`. "Nearest" is the nearest depth layer, "second" the next one
behind it, and MAD is measured at zero shift. All depths are behind the glass.

| Band | Baseline nearest | Baseline second | Baseline MAD | Interior nearest | Interior second | Interior MAD |
|---|---|---|---:|---|---|---:|
| Bottom | 0.08–0.13 m | 0.6 m, 1.6–4.3 m | 10–24 | 0.17 m | 2.2 m | 35 |
| Middle | 0.08–0.13 m | 0.6 m, 1.6–4.3 m | 10–24 | 0.22 m | 2.0 m | 35 |
| Top | 0.08–0.13 m | 0.6 m, 1.6–4.3 m | 10–24 | 0.04 m | 1.6 m | 10 |

In the baseline every band was dominated by the curtain plane at 0.10 m. In the snapshot the lower and middle bands
show the sill objects and the room about 2 m back. This is real depth, not a card.

## 4. Findings

Severity:

- **S1:** breaks believability at the hero distance, or is physically impossible.
- **S2:** clearly wrong to an attentive viewer.
- **S3:** polish, or a record or metadata problem.

### 4.1 Interior (interim, snapshot 19:08; the interior track is still working)

What improved: a real kitchen and living room now stand behind bays 3 and 4. They contain a fridge, stove, sink
unit, cupboards, a table with oilcloth, a radiator with risers, jars and pot plants on a real sill board, a
glazed door, curtains and tulle. There are 76 layout records.

- **Kitchen:** 2.86 × 2.95 m = 8.4 m², ceiling 2.64 m (R-01, R-03 pass).
- **Fixed from the baseline:** the hero window now shows a kitchen; the hero flat avoids the stair bay; the sill
  clutter is geometry, not a decal.
- **Captures:** `review/qa/interim-interior-1908/` (`views/qa_hero_inside.png`, `views/hero_closeup.png`).
- **layoutcheck log:** `review/qa/interim-interior-1908/checks/lc_interior.txt`.

| # | Sev | Finding | Evidence | Fix |
|---|---|---|---|---|
| I-1 | **S1** | **The hero window no longer reads as lit from the courtyard.** From below you see the kitchen ceiling, which is black (I-3). The window turned from warm amber to grey-blue. | `qa_hero_from_ground`, panes (614–664, 342–368): mean RGB (116, 97, 80), luma 99.8 → (79, 73, 71), luma 73.8. Side-by-side crop (before \| after): `review/qa/interim-interior-1908/checks/hero_from_ground_before_after.png`. | Light the upper room: a translucent or open-top shade (up-light), a bounce fill for the interior, or a baked irradiance term. Recheck this view; the director's focal point must read from the ground. |
| I-2 | S2 | **Aloe leaves pass through the glass.** The aloe's box reaches z = 0.12, and leaf triangles (`plastic`) lie at z 0.115–0.15, on the street side of the glass plane at z ≈ 0.155. The geranium reaches 0.15. | layoutcheck box.containment; probe slabs over x 10.44–10.72: `plastic x12` at z 0.115–0.135 | Clamp the plants' leaf spread in z to the board's front edge minus 1 cm (`PotPlantAloe` squashes but does not clamp). Pot centre `sz = z0 − 0.05` is too close to the glass. |
| I-3 | S2 | **The upper room is black, with a hard curved terminator.** The shaded pendant gets no bounce light, so the ceiling and upper walls stay unlit and a sharp arc runs across the walls. This reads as CG, not as a lit kitchen. | `views/qa_hero_inside.png`, `views/hero_closeup.png` | The same remedy as I-1. A real room under a 60–100 W shaded bulb still has a dim ceiling from floor and wall bounce. |
| I-4 | S2 | **The living room is 2.86 × 4.41 m = 12.6 m².** That is below R-05 (≥ 16 m² for the common room of a 2+ room flat in SNiP 2.08.01-89 §2.4; II-49 plans show 18–19 m²). | box.dimensions, `living_room` | Make it the bedroom (8–16 m², and then a stenka plus sofa-bed is still period-plausible), or deepen or widen it toward 16 m². |
| I-5 | S3 | **Window boards rest on nothing.** There is no up-facing surface within 1 m below their centre, because the panel under the reveal is hollow. It shows only as a slit between frame and board. | box.support, `kitchen_window_board`, `living_window_board` | Close the reveal bottom under the board, or seat the board on the panel's sill face. |
| I-6 | S3 | The stool pull-out zone is only 0.38 × 0.36 m. A seated person needs at least 0.6 m from the table edge (R-21). There is 1.63 m free between the counter front (x 9.67) and the table (x 11.30). | box.dimensions, `kitchen_stool_pullout` | Make the clearance 0.6–0.75 m deep from the table edge. |
| I-7 | S3 | Two records clash with their own objects. `kitchen_fridge_swing` starts 3 cm inside the fridge box and catches its own handle (22 metal triangles near (9.72, 19.21, 2.68)). `living_route` runs over the radiator (enamel near (13.86, 18.68, 1.66)). | box.clearance | Start the swing at the fridge front (box max x). End the route at the radiator face, z ≥ 1.70. |
| I-8 | S3 | `living_books` and `living_figurine` interpenetrate by 7 cm. | box.overlap | Move the figurine onto a free shelf length. |
| I-9 | S3 | The curtains read as rigid card: identical, regular pleats with sharp folds. The tulle is a set of thin vertical lines. | `qa_hero_inside.png` | Vary pleat width and depth, sag the hem, add a soft edge. Give the tulle a visible weave or opacity. |
| I-10 | S3 | The flat pairing elsewhere is still per-wall (`block_gen` FlatFor pairs bays (4,5)). Bay 5's mapped "flat" therefore includes the modelled living room, and the back facade disagrees with the courtyard facade. | `block_gen.cpp` FlatFor | Derive the mapped flats from a per-section plan that both facades share, with the stair and then flats either side. |
| I-11 | info | Kitchen door route 0.81 m wide, below the comfortable 0.85 m (warning). Planar `living_vitrine_glass` (correct). | layoutcheck warnings | None needed. |
| I-12 | info | Indoor shading: the lamp's static shadow cube works (plant shadows fall on the outer tin sill). Contact shading comes from the short-range interior AO bake. | captures | Keep it. |

Withdrawn from the earlier list: the hollow shell (true now only outside the hero flat); the random room type
(the hero is a kitchen); the shader room size (the hero is modelled); the planar sill clutter (now real objects).

### 4.2 Street (interim; source review only, not built)

On paper the street track's plan (`src/geometry/street.h`, `docs/agent-reports/street.md`) addresses the main
baseline problems:

- a public street at x = 58;
- a 5.5 m two-lane drive 5.0–10.5 m from the facade, which fits SNiP 2.07.01-89's fire-access strip of 5–8 m;
- a 1.5 m sidewalk raised 0.15 m;
- dropped curbs at 0.015 m;
- 2.5 × 5 m bays 10.5 m or more from the facade (Table 10: ≥ 10 m);
- a bin pad 25 m or more from windows and 72 m from entrance_2 (SanPiN: 20–100 m);
- an 18 × 16 m turning area, ploughed banks and inlets at the gutter lows;
- a porch with landing, steps, canopy, light, bench, bin and intercom;
- walk, accessible, car, refuse_truck and fire_access records.

| # | Sev | Finding | Evidence | Fix |
|---|---|---|---|---|
| S-1 | S1 (process) | The tree does not build while the street track is mid-edit, so nothing else can be verified in the shared tree. | `review/qa/tests/build_shared.txt` | Rename the `Drop` struct (`DropCurb`) or the query. Agents should keep the shared tree compiling between steps, or work in a worktree (section 6, C-9). |
| S-2 | S2 (predicted) | **Car paths are too narrow on curves.** Their swept band is 2.2 m. At the 4.8–6 m radii they use, a VAZ-2101 (2.424 m wheelbase) off-tracks 0.5–0.65 m, so it needs about 2.6–2.7 m with 0.2 m margins. | `street_plan.cpp:841`; R-57; layoutcheck path.turning | Widen car paths on arcs, or record the band as 2.7 m. |
| S-3 | S2 (predicted) | **Refuse-truck paths are too narrow on curves.** Their band is 3.4 m. At R 7.2–8 m a GAZ-53A (3.70 m wheelbase) off-tracks 0.9–1.0 m, so it needs about 3.7–3.8 m. | `street_plan.cpp:854-866`; R-58 | Widen the turn paths to 3.8 m, or justify zero margins. |
| S-4 | S3 | The accessible route stops 5 cm before the porch riser. The door is reached only up two 0.15 m risers, with no ramp or pram rails. That is period-correct before SNiP 35-01-2001, but the facade is set in the 2000s. | `street_plan.cpp:826` | Add the 2000s pram rails (two channels) the street report mentions, or state the choice. |
| S-5 | S1 (baseline, open until built) | The baseline courtyard is a 160 × 230 m asphalt field. The entrance is a rusty plate with no leaves, frame or intercom. The pram probe fails at the curb (53 mm jump at (7.5, 0.08, −3.05)) and at the porch. | `review/qa/tests/layoutcheck_probes.txt`; baseline captures | To be rechecked with `layoutcheck --probes tools/review/probes.cfg` and the street's own records once it builds. |
| S-6 | S2 (baseline) | Props obstruct the walking line on the verge between entrances: 0.78 m objects at x −9.05 and −7.65, 0.68 m at x −4.0, cloth at (−6.01, 0.23, −2.16); cross slope 9.6 %. A car or kiosk blocks a drive at z −7 near x 30.5. | layoutcheck_probes | Recheck after the street lands. Probes are in `tools/review/probes.cfg`. |
| S-7 | S3 (baseline) | A loose slab lies on the asphalt in front of the porch (`walk/walk_08.png`); a bare pole stands mid-asphalt (`walk_00.png`); the snow has camouflage-like blotches; a square lamp is mounted at 3.44 m. | baseline captures | Recheck after the street lands. |

### 4.3 Rest

| # | Sev | Finding | Evidence | Fix |
|---|---|---|---|---|
| G-1 | S3 | Moire on the corrugated garage texture at distance. | `baseline-2026-12-16/shots/shot0_t7.png`, left | Mip bias, or a lower-frequency normal map at distance. |
| G-2 | info | The engine log keeps 4 sampled frames at the default warmup, which is too noisy for regression. | stalwart.log | Use `perf.py` (warmup 30, 5 runs). |
| G-3 | S3 | The occupation period was inconsistent: PVC windows, dishes and AC units against 1980s interiors. | facade captures | Settled in my reference as "built 1965–1985, furnished in the 1970s–80s, occupied into the 2000s", which matches `interior_plan.h`. The coordinator should confirm it in HANDOFF. |
| G-4 | S3 | `block_gen.cpp` has CRLF line endings in the working copy (git warns on diff). | `git diff` | Keep LF (the repo convention). |

## 5. Requests to the coordinator

1. **Fix check_pr's section attribution** (section 6, C-1). Until then, a qa-only PR that appends `[test.layoutcheck]`
   in the file's normal style fails the owner check.
2. **Document the yaw convention** in `interfaces.h`: `LayoutBox::yawDegrees` follows `Xform::RotY`, so local +X
   maps to world (cos a, 0, −sin a). The interior track uses it this way (`Kit::LayoutRaw`) and layoutcheck
   assumes it.
3. **Make declared contacts part of the contract.** The interior track keeps its own list (`DeclaredContacts` in
   `interior.cpp`) and layoutcheck keeps another (`[overlap] allow`). An optional `restsOn` / `inside` field on
   `LayoutBox` would give one source of truth.
4. **Expose the AO BVH** (`ao_bake.cpp`, anonymous namespace) through a small header, so that layoutcheck,
   interiortest and AO share one ray caster.
5. **Decide the interior lighting model** (I-1, I-3). It affects the director's hero framing and probably needs a
   shader-hook or engine change: an interior fill, or a baked bounce.
6. **Confirm the occupation period** in HANDOFF (G-3).
7. **Ask the street track to keep the tree compiling** (S-1).
8. Once the interior and street are accepted: re-baseline perf (`perf.py --save-baseline`) and the rendertest hash.

## 6. Review of the CI rules (`docs/WORKFLOW.md`, `tools/ci/check_pr.py`, `.github/workflows/ci.yml`)

Places where checks pass while quality drops, or fail for the wrong reason:

| # | Gap | Effect | What to add |
|---|---|---|---|
| C-1 | **Wrong section attribution in `check_pr.changed_sections`.** Blank lines and comments before a `[header]` count as part of the previous section. | Appending a section with a separating blank line, or a comment above it, "changes" another track's section: false owner failures. Shown for `[test.squaretest]` and earlier for `[view.entrance_approach]`. The same flaw lets a track edit a comment that belongs to another track's section without being flagged as the owner. | Attach trailing blank and comment lines to the next header, or strip them before comparing. Add a unit test. |
| C-2 | **No GPU work in CI.** No renders, no determinism hash (`rendertest.py` is not in `tests.cfg`) and no timings. | Every check here stays green while the hero window loses its glow from the ground (I-1) or the GPU time rises 45 % (section 3). CI cannot see what the owner complains about. | Require evidence in the PR body or track report, and have check_pr verify it exists: a `perf.py` result and capture folder newer than the code change, and the `layoutcheck` and `pixelcheck` summaries. Longer term, a self-hosted runner on the owner's PC for `captures.py`, `perf.py` and `rendertest.py`; that needs the owner's approval. |
| C-3 | **No CPU-side scene fingerprint.** | A track can change another track's geometry through shared code (`block_gen.cpp` belongs to both geometry and interior) and every test passes. | A registered test that hashes `BuildScene` output per subsystem: vertex and index counts per material or flag group, and bounds. A change outside the PR's own track then needs an explicit update. |
| C-4 | **Tests and their thresholds belong to the track that is being tested.** | A track can loosen its own test, or set `ci = 0`, in the same PR that degrades the scene. `why` is not enforced. | Flag a PR that changes both `src/...` and its own test thresholds or `ci`. Require `why` for `ci = 0`. Keep realism limits in the qa-owned `data/realism_limits.cfg` and have track tests read them. |
| C-5 | **The report check only needs the file to change.** | A one-character edit to the report passes. | Check that the "Restart point" and "Verification" sections changed and name the test commands that ran. |
| C-6 | **Vacuous passes.** `layoutcheck` passes with "nothing to check yet" when no records exist. | If a build track drops its records (or never adds them), the check stays green. | Once `[interior] enabled = 1` or `[street] enabled = 1`, require the matching records. I can add a `[require]` section (minimum boxes and paths per kind, by config switch) to `data/realism_limits.cfg` when the tracks land; that needs no contract change. |
| C-7 | **The warning grep only matches `warning [A-Z]+\d+`.** | DXC (`warning: ...`) and CMake warnings slip through the zero-warnings rule. | Also match `warning:`. |
| C-8 | **`review/` is gitignored and also counted as shared.** | Captures and baselines never reach git or the hand-over checkpoints. A PR's visual evidence cannot be audited, and a fresh session loses baselines. | Keep small evidence tracked: this track now keeps its probes and the perf baseline in `tools/review/`. Record key numbers in reports. Narrow `shared` to each track's own report. |
| C-9 | **Local `--head WORKTREE` checks a shared tree.** | Every agent sees every other agent's files as its own problems, so the local check is noise until the end. A mid-edit compile error from one track blocks everyone's build and tests (seen today). | Let each track work in its own git worktree (`git worktree add`; the coordinator sets this up, since tracks must not change git state). Or add `--paths` to check_pr to limit the check to the track's own globs. |
| C-10 | **The credit check is the trailer's presence only.** | Fine for its purpose. | None needed. |

## 7. Restart point

State: the report is written. Section 2 has the checks that ran. The working-tree edits in this track are:

- new: `tools/layoutcheck.cpp`, `data/realism_limits.cfg`, `docs/standards/realism-reference.md`,
  `tools/review/{swreview,captures,perf,pixelcheck}.py`, `tools/review/probes.cfg`,
  `tools/review/baseline_perf_2026-12-16_rtx5070.json`;
- appended `[test.layoutcheck]` to `tools/tests.cfg`;
- appended `[view.qa_*]` to `data/scene.cfg`.

Nothing is committed (no git changes by this track).

Next, when the street track's files compile, run from the repo root in Git Bash:

```
cmd //c "tools\\build.cmd build-qa"
python -I tools/run_tests.py build-qa
cd build-qa && ./layoutcheck.exe --with-selftest --json ../review/qa/tests/layoutcheck.json > ../review/qa/tests/layoutcheck.txt; ./layoutcheck.exe --probes ../tools/review/probes.cfg > ../review/qa/tests/layoutcheck_probes.txt; cd ..
python -I tools/review/captures.py --label integrated-<date>          # views, shots, lateral, walk, determinism
python -I tools/review/pixelcheck.py sweep review/qa/integrated-<date>/lateral/sweep.json
python -I tools/review/perf.py --out review/qa/integrated-<date>/perf.json
python -I tools/ci/check_pr.py --track qa --head WORKTREE
```

Then:

1. Recheck I-1 to I-8 against the interior track's final state.
2. Check the street's records (paths are expected to fail turning: S-2, S-3).
3. Walk the curb captures (`walk/`) against S-5 to S-7.
4. Add `[require]` record minimums (C-6) once both tracks emit records.
5. Update this report.

If the shared tree is still broken, reproduce the scratch method: export HEAD (`git archive HEAD | tar -x -C <scratch>`),
copy in the qa files (plus the interior files to test the interior), copy `assets/third_party`, and build there.

## 8. Mesh integrity check (`tools/meshcheck.cpp`, added 2026-12-16 evening)

Why: the owner found two geometry bugs in the hero flat that every object-level check missed. Two brass handles of
the stenka hung in mid-air 0.5 m below their doors, and the armchair's boxes skipped side faces that nothing
covered. Both were inside a correct `LayoutBox`, so `layoutcheck` and `interiortest` could not see them. meshcheck
works on the triangles themselves.

```
meshcheck [--cfg data/scene.cfg] [--limits data/realism_limits.cfg] [--contacts out.json] [--verbose] [--selftest]
```

The exit code is the number of failing checks, capped at 99 (100 means a usage error). It is registered as
`[test.meshcheck]` in `tools/tests.cfg` with `ci = 1`.

### 8.1 What it checks

1. **Input.** It builds the flat exactly as `interiortest` does: `BuildBlock` for the flat's block, then
   `BuildFacadeLife`, then `BuildInteriors`, with no AO bake. It takes every triangle whose three vertices carry
   `VF_INDOOR`, from both the opaque and the transparent index lists. The building around the flat (panels, frames,
   sills) is called "context" here: the non-indoor triangles within `context_margin` of the flat's bounds.
2. **Pieces.** Vertices within 0.1 mm of each other are welded into one (a hashed snap grid with a 27-cell
   neighbour search). The indoor triangles then split into connected pieces. Pieces are numbered in triangle order,
   so the output is deterministic.
3. **floating.** Each piece must be held by something.
   - Two pieces touch when they come within `touch` (2 mm) of each other. The first pass tests every vertex
     against nearby triangles in both directions, for indoor and context vertices alike.
   - A union-find joins touching pieces into groups. A group passes only if it reaches the context geometry,
     that is, the building.
   - Groups that are still unheld get a second, exact pass: the full triangle-to-triangle distance. It is zero when
     an edge crosses a face, and otherwise the minimum of 6 point-to-triangle and 9 segment-to-segment distances.
     This catches a rod pushed through a box and crossed cylinders.
   - Because the check follows groups to the building rather than looking at single pieces, a handle made of a bar
     and two posts that touch each other but not the door still fails.
4. **open.** After welding, an edge used by exactly one triangle is open. The scene pass culls back faces
   (`renderer.cpp`), so through an open edge you can look into the solid.
   - Each open edge is sampled at both ends, at its midpoint and at least every 0.1 m. Every sample must lie within
     `open` (2 mm) of a triangle of another piece or of the context geometry. That is the only legitimate reason
     to leave a face out.
   - Collinear open edges of the same piece cover each other. That is a T-junction in a subdivided face, not a
     hole. Corner edges of a real hole are not collinear, so they do not cover each other.
   - Failures are grouped per piece.
5. **Naming.** Every failure gives:
   - the smallest `layoutBoxes` entry that contains the whole piece (clearances excluded), or else the smallest
     that contains its centre, marked "centre only";
   - the majority material;
   - the triangle count;
   - the centre and the AABB, in world and block-local coordinates;
   - for floating groups, the gap to the nearest other geometry;
   - for open pieces, the number and length of uncovered edges.

   `--verbose` adds the first six uncovered edges of each piece, with the distance to the nearest other geometry
   at each edge's midpoint.
6. **Speed.** A dense CSR uniform grid with 5 cm cells covers the flat's bounds. Triangle boxes are grown by the
   tolerance, so a point query reads only its own cell. Pairs already in the same group are skipped, which avoids
   most distance tests.

### 8.2 Tolerances and allow-list (`[mesh]` in `data/realism_limits.cfg`)

| Key | Value | Meaning |
|---|---|---|
| `weld` | 0.0001 | Vertices closer than 0.1 mm are one vertex. |
| `touch` | 0.002 | A piece is held within 2 mm. |
| `open` | 0.002 | An omitted face must be covered within 2 mm. |
| `sample_step` | 0.1 | Spacing of the samples along an open edge. |
| `context_margin` | 0.05 | The building geometry that takes part. |

Allow-list: one entry.

- `open.glassware = material glassware`. The transparent pass draws both faces (`psoTransparent_` culls none), so
  one sheet of glass or net reads from either side. It exempts 5 pieces: the two tulles and the three glass tulips
  of the chandelier.
- Risk: a glass jar that lost its bottom would also pass. No floating exemptions exist.
- Entries that match nothing print `WARN ... remove it`. An entry without a reason is a config failure.

Numeric overrides must parse completely. Welding, contact, edge tolerance and sample spacing require finite
positive values. The context margin may also be zero. Invalid settings fail before any geometry checks.
The grid includes points on its upper boundary, including when the margin is zero.

The open-edge check looks for edges used once and samples them at discrete points. Edges shared by three or more
triangles and defects between samples are outside its coverage. Keep the geometry and close-up render checks
alongside it when judging a model's integrity.

### 8.3 Self-test (runs first on every invocation; each mismatch is a failing check)

| Case | Expected | Result |
|---|---|---|
| Handle tube whose ends stop 2 cm in front of its door | 1 floating, named `unit_handle` (smallest box) | ok |
| The same handle touching the door face | pass | ok |
| Box on the floor missing its +X face, nothing beside it | 1 open, named `seat` | ok |
| Box whose omitted back and bottom faces are flush with wall and floor | pass | ok |
| Two boxes touching each other, hovering 0.3 m up | 1 floating group | ok |
| Closed box with a T-junction in its top | pass | ok |
| Rod pushed through a closed box: no vertex near the other's faces | pass (exact pass) | ok |

### 8.4 Run time (this PC; the CI runner is about 4 times slower)

| Step | Time |
|---|---|
| Self-test | under 0.01 s |
| Building the flat | 0.13–0.16 s |
| Checking 56,814 indoor triangles (472 pieces, 5,647 open edges, 609k grid entries) | 0.18 s |
| Total process time | 0.3–0.4 s |
| With `--contacts` (full contact graph) | 0.4 s |

The 10 s budget on CI leaves more than 20 times headroom.

### 8.5 Proof that it catches the stenka handle bug

I did not touch the shared tree. In a scratch copy (`%TEMP%/claude/.../scratchpad/handlebug`), I put the stenka
`door` lambda in `src/geometry/interior_living.cpp` back to
`std::min(0.5f * (ya + yb), F + 1.1f)` and built meshcheck there. It reported two extra failures:

```
FAIL [floating] living_stenka (furniture): 1 piece(s), 48 tris, metal; held by nothing (nearest other geometry 0.018 m); centre (15.067, 19.100, 4.410) ...
FAIL [floating] living_stenka (furniture): 1 piece(s), 48 tris, metal; held by nothing (nearest other geometry 0.018 m); centre (15.067, 19.100, 4.490) ...
```

These are the two handle tubes at block-local y = 19.10 (F + 1.1 m), 18 mm in front of the open shelf. With the
coordinator's clamp they are gone. In the shared file, `grep` still shows the clamped line, so it was never
edited.

### 8.6 Current findings in the hero flat

Final run, 2026-12-16 late evening; the interior track is still editing. `meshcheck: FAIL (66 failing checks:
7 floating, 59 open, 0 selftest; 472 pieces, 5 exempt)`. Log: `review/qa/tests/meshcheck.txt`, with `--verbose`
edge details. The interior track owns all fixes; it was already fixing them while I wrote this. An hour earlier
the count was 106 (10 floating, 96 open). Fixed since then: both radiators (30 fins open at top and bottom), the
three stool seats (open and floating 9 mm), the clock hands, the sofa, and part of the table. Most remaining
findings come from five root causes.

| Root cause | Objects (failing pieces) | Fix |
|---|---|---|
| **A. `Kit::Sheet` two-sided sheets are not stitched at the rim.** The two faces lie 2 × halfThick apart (5 mm for curtains, about 3 mm for leaves), so the rim is a slit you can see through. | `kitchen_curtain_left` (2), `kitchen_curtain_right` (2), `living_curtain_left` (2), `living_curtain_right` (2), `kitchen_aloe` (18 leaves) | Stitch the rim in `Kit::Sheet` when `!oneSided`: one quad strip along the four borders. One change fixes all of them. |
| **B. `Box` skip masks where nothing covers the face.** | `living_stenka` (12): door and drawer fronts skip their back face (F_PX), but the 3 mm gaps between doors and the open shelves leave the edges uncovered, and the carcass piece has 54 edges. `kitchen_sink_unit` (2), `kitchen_base_cabinet` (1, metal plinth strip), `kitchen_stove` (1, side panel at z 0.52–1.02), Also three pieces that only the `kitchen_room` box contains whole, because they span objects: a wood piece at x 9.09–9.65, y 18.00–18.83, z 1.03–2.33 (the sink unit carcass and plinth, edges 3 mm short), a stainless piece at y 18.69–18.85 (the sink top, edges 3–6 cm from cover), and a wood piece at x 9.07–9.35, z 0.32–2.36 (6 mm). | Drop the skip bit, or close the face where nothing stands against it. |
| **C. Single-wall lathes and tubes ending off-axis.** | `kitchen_lamp` (shade rim; inner wall 1.5–3 mm off), `kitchen_tap` (4: spout and handle ends), `kitchen_gas_pipes` (1, valve), `kitchen_geranium` and `kitchen_aloe` pots (plaster rim) | End profiles on the axis (r = 0), or give vessels an inner wall that meets the outer one at the rim. |
| **D. Shell gaps at reveals and the floor.** | `kitchen_room` wallpaper (75 edges): the door-reveal bottom at the floor, about 2.9 cm from the floor near (11.69–11.93, 18.00, 3.27), and window-reveal edges 1.5 cm from the board at y 18.85. `living_room` wallpaper (82 edges): the wall bottom along z = 1.52, x 12.32–13.06, has **no floor within 0.1 m**. `kitchen_window_board`, `living_window_board` (wood and plaster): board ends 5 cm from the reveal and a 1.5 cm slit under the board. `kitchen_table` (1, 11 edges): oilcloth corner edges. | Run reveals down to the floor and board faces, meet the floor under the walls, and close the board ends. |
| **E. Floating by a few millimetres.** | `kitchen_kettle` (5 mm above the stove), `kitchen_fridge` top group (3 pieces, 4 mm), `kitchen_lamp` bulb and holder group (16 mm from the socket), `kitchen_geranium` leaves and stems (10 pieces, 3 mm), `living_crockery` (3 upright plates, 2–2.5 mm from the shelf and rail) | Seat each object on its holder: set y to the top of the support, or extend the stem into the part that holds it. |

The armchair (the owner's second example) is no longer in the list. The interior track's rebuild closed it
between my first and second runs, and an earlier run had 6 `living_armchair` open pieces.

### 8.7 Contact graph export

`meshcheck --contacts review/qa/meshcheck_contacts.json` writes a JSON file with two lists:

- `pieces`: `id`, `object`, `kind`, `material`, `tris`, `group`, `held`, `min`, `max`.
- `contacts`: `a`, `b`, `dist`, `at`, `crossing`. Here `b` is either a piece id or `"ext"`, the building.

Current graph: 472 pieces, 899 contacts. 73 of them were found only by the exact triangle-triangle pass, and 4 are
anchors to the building. In this mode the union-find no longer skips known pairs, so every touching pair is
recorded, not just enough of them to decide pass or fail.

Use the graph to find candidate joints for review. The reported distance for a pair found by the vertex probes
can exceed its true minimum. The exact pass sets `crossing` when distance is within the contact tolerance,
including separated surfaces. A contact alone does not establish a physical joint.

### 8.8 Verification

| Check | Result |
|---|---|
| `cmd //c "tools\\build.cmd build-qa"` | rc 0, 0 warnings. `meshcheck.cpp` was recompiled clean at /W4. |
| `cmd /d /c "tools\\build.cmd build-qa meshcheck"` and `build-qa/meshcheck.exe --selftest` | Rebuilt at /W4 with zero warnings and passed all seven synthetic scenes. Seven numeric config probes failed as expected (invalid text, zero divisor, negative tolerance, nonfinite tolerance, range error, trailing text and negative margin). The zero-margin probe passed. |
| `python -I tools/run_tests.py build-qa` | 11/12 passed. meshcheck fails on the 66 real findings above (106 earlier in the evening); every other test passes. |
| `python -I tools/ci/check_pr.py --track qa --head WORKTREE` | rc 1, with no problem in qa files: `tools/meshcheck.cpp`, `data/realism_limits.cfg` and `[test.meshcheck]` pass the owner check, and the report item clears once this report is saved. The remaining items are other tracks' working-tree files: AGENTS.md, CLAUDE.md, WORKFLOW.md, tracks.json, check_pr.py, interior sources, interiortest, `[view.interior_living_armchair*]`. Log: `review/qa/tests/check_pr_meshcheck.txt`. |

### 8.9 Restart point (meshcheck)

Files:

- `tools/meshcheck.cpp`: new.
- `data/realism_limits.cfg`: `[mesh]` appended.
- `tools/tests.cfg`: `[test.meshcheck]` appended.
- `handoff/live/TASK-qa.md`.

Nothing is committed. To re-run:

```
cmd //c "tools\\build.cmd build-qa meshcheck"
cd build-qa && ./meshcheck.exe --verbose > ../review/qa/tests/meshcheck.txt; ./meshcheck.exe --contacts ../review/qa/meshcheck_contacts.json
```

meshcheck turns green when the interior track fixes causes A–E. If an exemption seems needed, add it to `[mesh]`
with a reason rather than loosening `touch` or `open`.

## 9. Gothic lighting verification (build-int, 2026-12-17)

Build `build-int` (stalwart.exe 08:32:44, RelWithDebInfo), RTX 5070, 1600x900, `--warmup 4`, scene time 0 unless
noted. Driver: `python -I review/qa/gothic/qa_gothic.py --steps det,switch,pair,bloom,halo,canopy` (renders are
cached by name, every number below is in `review/qa/gothic/results.json`) and
`python -I review/qa/gothic/vram_resize.py` (uses `tools/review/vram.py` unchanged). Pixel diffs reuse
`swreview.read_png`; a pixel counts as changed above 2 luma levels (0-255).

| # | Check | Result | Numbers | Evidence |
|---|---|---|---|---|
| 1 | Determinism | PASS | 6/6 byte-identical with the same arguments: the three `qa_gothic_*` views, normal and `bloom_only`. Also identical between `--warmup 4` and `--warmup 9`, so the fixed-time grain doesn't depend on the frame index | `review/qa/gothic/det/` |
| 2 | Live switches | PASS | Chandelier view, `living=0`: every pixel darker, mean -125 luma, none brighter. `hero=0` there: max 1.0 luma, because the kitchen isn't in frame. So I added `qa_gothic_hero_pair` (kitchen window and living loggia in one frame). `living=0` changes only x 907-1158 (1.18 % of pixels) and the kitchen pendant keeps 233.8 luma. `hero=0` changes only x 451-675 (2.39 %). Both together equal the sum of the two. `street=0`: streetlamp view 95.3 % darker, facade 46.2 % darker, chandelier view byte-identical. Across all 16 pairs, no pixel above the threshold got brighter | `review/qa/gothic/switch/` (`diff_*.png`: red = darker) |
| 3 | Bloom debug modes | PASS | normal, `no_bloom` and `bloom_only` differ pairwise in all three views (normal vs no_bloom max 139 / 125 luma). `bloom_only` 1:1 crops: steps at 2/4/8/16-px texel boundaries 1.01-1.15x the in-between gradient (a nearest-neighbour block would be well above 2x). One local maximum per bulb (1, 1, 2 at bulbs 0-2), no shifted copies. The streetlamp lens is one smooth rounded halo. The 41-tap spiral's copies are gone | `review/qa/gothic/bloom/crops/*_1x.png`, `*_4x.png` |
| 4 | VRAM and resize | PASS | Dedicated VRAM: 583.7 MiB windowed at 1600x900, peak 841.7 MiB at native 3840x2160 (F11 borderless), 843.5 MiB at the second 4K entry. After 3 rounds of 7 sizes, 3 fullscreen toggles and 40 rapid resizes (72 swap-chain resizes in the log), back at 1600x900: 588.2, 589.1, 587.8, 588.5, 589.3 MiB. That is a one-off +4.5 MiB after the first 4K trip, then flat. Clean exit (code 0), no errors in the log | `review/qa/gothic/vram/summary.json`, `stalwart_windowed.log` |
| 5a | Bulb separation | PASS, with a note | Chandelier: three distinct emitters. Along the lines between bulbs the luma drops 255 -> 64 -> 255 and 255 -> 109 -> 255 (`bloom_only`: 154 -> 0 -> 154 and 154 -> 41 -> 154). Note: each bulb is a flat clipped disc (343-486 pixels at 255 per bulb, no glass or filament gradient), and the ceiling and walls show one merged warm wash with no per-bulb highlight. The bulb also has hard, aliased edges | `review/qa/gothic/bloom/crops/qa_gothic_chandelier__normal__*` |
| 5b | Facade halo | PASS | `qa_gothic_facade_halo`: lamp 32's halo is a smooth downward cone in front of the facade. The housing occludes the fog correctly and there is no blocky cloud | `review/qa/gothic/halo/facade_*__lamp32_2x.png` |
| 5c | Halo through a nearer occluder | FAIL (fog), plus an older direct-light leak | New camera `qa_gothic_canopy_top`: the entrance_3 bulb (light 8, y 2.42) sits under its canopy slab (y 2.62-2.78, 1.5 m deep). With only light 8 on, `fog_only` adds 15.0 -> 27.3 luma over the canopy top, which hides the bulb: a warm haze in front of the occluder. Separately, light 8's direct light lights the wall above the slab, 52.5 -> 138.3 luma. That is in `build-before` too (144.8 vs 140.7 now), so it isn't from this pass. `qa_gothic_halo_behind` (the block hides lamp 30) shows no leak: the wall changes by +0.02 luma on average, because the wall is 16 m from the lamp | `review/qa/gothic/halo/canopy_*.png`, `canopy_normal_before.png`, `diff_canopy_*` |

Findings for other tracks:
- **fog** (`sky_fog.hlsli`): the unshadowed in-scattering from the fog report shows up at `qa_gothic_canopy_top`: +12 luma
  haze over a slab that fully hides the bulb. The camera is now a regression view for the planned light-shadow sample.
- **specular / bake** (`lighting.hlsli` direct term, or bake visibility): entrance bulbs (`shadowSlot` 0) light the
  facade through their own canopy (+86 luma above the slab). Older than this pass; a per-light occluder or baked
  visibility for static lights would fix both this and the fog haze.
- **coordinator (contract):** the switch channel shares `flicker` (`light_desc.h`/`sky_fog.hlsli` line 80: channels
  >= 4 are switches). Courtyard lamp 31 (playground) uses flicker channel 1 for its breathing, so `--switch street=0`
  cannot turn it off. Entrance and stair lights (flicker -1/0) aren't on any switch either.
- **post / specular (owner look):** the chandelier bulbs clip to flat white discs and the brass arms still exceed the
  bloom threshold (visible in `bloom_only`). The filter itself is fine.
- **qa (tools):** `tools/review/vram.py` failed twice on the first sample after F11 ("data in one of the performance
  counter samples is not valid") and succeeded on retry. My driver retries; the tool should skip invalid samples.

Added QA cameras in `data/scene.cfg`: `view.qa_gothic_hero_pair`, `view.qa_gothic_halo_behind`, `view.qa_gothic_canopy_top`.
Restart: GPU_BUSY absent, then the two commands at the top of this section (delete a PNG to re-render just that one).

## 10. Building texture inventory (Milestone 2 part 1, `tools/review/texqa.py`, 2026-12-19)

claude-2, qa subagent, branch `qa/texqa` from origin/main 82f843e. Owner, 2026-12-19: "the window panels and
everything on the building need to have the same quality. These are gaps that are just going unnoticed." Milestone 2
part 1 asks every surface the walk can reach for scanned colour, normal and roughness at 1.5 mm per texel or finer and
no visible repeat, like the Poly Haven asphalt. Nobody had a list of which building parts meet that. This is the list.

### 10.1 The tool

```
python -I tools/review/texqa.py [--assets DIR] [--out DIR]       inventory: review/qa/building_inventory.md + .json (0.1 s)
python -I tools/review/texqa.py --render EXE                       + close-ups (GPU_BUSY gate), contact sheets (about 4 min)
python -I tools/review/texqa.py --reanalyse | --selftest | --check-candidates
```

One row per building part a walker can see: 60 parts from `block_gen.cpp`, `facade_life.cpp`, the hero porch in
`street_build.cpp` and the hero window board in `interior_parts.cpp`. The tool works out from the code what the code
says: the `MAT_*` id (`shader_shared.h`), the set and tile (`[material.*]`, `[textures]`), the scan's pixels (PNG
header), the builder's file:line (one anchor regex per part, so a moved builder fails the run with exit 1), the
per-object uv variation (the seed crop in `scene.hlsl`, `ScanUv`/`ScanApply` once tracks use them) and which shader
functions replace a scan's colour or roughness (it reads the `Shade*`/`Weather*` bodies that `scene.hlsl` calls on each
material). The rest is written in its parts table with a reason: the real material, which scans are that material, the
object's size and how close the walk gets. Physical scan sizes come from the Poly Haven API (`dimensions`).

A part **meets** the standard when its material samples a scan of its real material, no shader replaces colour or
roughness, a texel is 1.5 mm or finer, the scan is drawn within 25 % of its captured size, and one object is no larger
than 1.05 repeats of the scan (rods and cables exempt). These are the asphalt's own properties (`asphalt_02`, 3.0 m on
2048 px, 1.46 mm). "Meets" is the texture check only, not the look gate.

Renders: 14 cameras, 12 of them close-ups 1.2-3 m from the parts (section 1 of `block.main`, the hero porch, the roof),
plus a facade overview and the asphalt as reference, poses computed from `[block.main]` with block_gen's formulas, each rendered lit and with
`--debug-view albedo` at 1600x900 from `review/perf/variants/qa-inventory/` (a build of 82f843e). Every measured part is
boxed and numbered on its group's sheet: `review/qa/inventory/{walls,windows,loggias,entrance,porch,roof,life,reference}.png`.

### 10.2 Result: 15 meet, 35 below, 10 no scan

Of the 53 parts seen from the walk: 12 meet, 31 below, 10 no scan. Full table, reasons and the camera list:
`review/qa/building_inventory.md`.

| verdict | parts |
|---|---|
| meets (15) | panel edge returns, plinth vent grille and reveal, window reveal, outside sill, loggia parapet top and recess, drying rack, loggia down pipe, door handle, door reveal, entrance canopy slab, roof drain, vent stacks, antennas |
| below (35) | panel face, sealant, plinth, parapet inner face, coping, window frame, sash, plywood pane, PVC windows, loggia front, loggia floor, balcony door, loggia glazing (block and facade-life), cladding, corrugated infill, crate, tower face, tower sides, tower cap, stairwell frames, entrance door, block and porch steps, porch canopy, porch felt, pram rails, roof, machine room and lid, dishes, AC units, flower boxes, flower soil, cables |
| no scan (10) | glass (flats and stairwell), hero window board, canopy lamp, drip edge, porch posts, wall lamp bracket, intercom, icicles, laundry |

What gives the building away, nearest and most visible first (sheets in brackets):

1. **Every window frame is a rust scan under a paint table** (windows, loggias). `MAT_FRAME` samples `rusty_metal_02`;
   `ShadeFrame` replaces the colour (three paint colours, the scan only as luma "grain") and the roughness, and draws
   the peeling as Fbm blotches. Seven parts (frames, sashes, balcony doors, stairwell frames, both kinds of loggia
   glazing, plywood panes) and every facade-life object that borrows `MAT_FRAME` (PVC windows, dishes, AC casings,
   flower boxes, crates) share it.
2. **The entrance doors are bare rusted steel** (entrance, porch): `MAT_RUST_METAL` = `rusty_metal_02`, a 1 m scan
   repeated twice up each 2.1 m leaf. Soviet entrance doors are painted steel; `rusty_painted_metal` is already on disk
   (set 10), so this needs no download.
3. **The glass has no surface** (windows): `tex = -1`; in the daylight close-ups the panes read as black boards, with no
   dust, rain spots or smears.
4. **The hero porch's painted steel has no scan** (porch): drip edge, posts, lamp bracket and intercom are flat tints
   with large procedural rust blobs (`ShadePaintedMetal`, Fbm chips).
5. **Concrete has the right scans but repeats inside objects**: the panel is 3.0 m, the scan 2.71 m, so a 0.29 m
   strip repeats on every panel; the plinth runs 15 m, the tower sides 27 m and the parapet 72 m in planar metres with
   no seed; the sealant strips (26 m) use the concrete scan darkened to 5 %.
6. **The two panel-sized scans on disk fail 1.5 mm at 2k** (finding for codex's panel work): `preconcrete_wall_001` is
   a 4 m scan (1.95 mm per texel) and `concrete_panels` an 8 m scan (3.91 mm). A scan that covers a whole panel needs
   the 4k `preconcrete_wall_001` (0.98 mm) or a large scan for shape blended with a small one for grain.
7. **Horizontal tops are mostly snow in the captures** (roof, porch, entrance): the roof and canopy felt measure
   albedo 192-199 against the walls' 160-182, although bitumen is far darker than concrete; treads and sills are dusted
   too. Their look depends on claude-3's snow more than on their own scan. The roof uses road asphalt for bitumen roll
   roofing and is not seen from the walk.
8. **Laundry is one flat colour per object** (life): `life.hlsli` is still the coordinator's placeholder.

Render numbers (local contrast, mean |L - 3x3 mean| / mean L in the albedo capture): asphalt 0.141, concrete scans
0.011-0.020, the rust-scan door 0.040-0.044, painted metal without a scan 0.023-0.033 (procedural chips). The measure
depends on the material, so it confirms what each patch shows rather than deciding a verdict.

### 10.3 Scans to ask the owner for (checked 2026-12-19, nothing downloaded)

Checked with `api.polyhaven.com/info|files/<id>` and `ambientcg.com/api/v2/full_json` (`texqa.py --check-candidates`:
14 of 14 exist). Sizes are the 2k PNG maps (Poly Haven: diff, nor_gl, arm, disp) or ambientCG's 2K-PNG zip.

| scan (CC0) | page | captured | mm/texel at 2k | size | for |
|---|---|---|---|---|---|
| `wood_peeling_paint_weathered` | https://polyhaven.com/a/wood_peeling_paint_weathered | 0.76 m | 0.37 | 22.5 MB | window frames, sashes, balcony doors, loggia glazing, crates, flower boxes |
| `tarred_gravel` | https://polyhaven.com/a/tarred_gravel | 2.20 m | 1.07 | 69.6 MB | roof membrane, canopy felt (bitumen roll roofing with gravel) |
| `concrete_floor_worn_001` | https://polyhaven.com/a/concrete_floor_worn_001 | 3.00 m | 1.46 | 71.1 MB | entrance and porch treads, loggia floors |
| `dirt` | https://polyhaven.com/a/dirt | 2.00 m | 0.98 | 68.2 MB | flower-box soil; also the courtyard verge (`MAT_DIRT` uses the asphalt scan today) |
| `plywood` | https://polyhaven.com/a/plywood | 0.50 m | 0.24 | 30.2 MB | boarded panes |
| `weathered_pvc_tank` | https://polyhaven.com/a/weathered_pvc_tank | 0.98 m | 0.48 | 60.3 MB | PVC windows, AC casings, dishes (crop between its moulded bands) |
| `cotton_jersey` | https://polyhaven.com/a/cotton_jersey | 0.26 m | 0.13 | 74.6 MB | laundry |
| `SurfaceImperfections008` | https://ambientcg.com/view?id=SurfaceImperfections008 | not published | - | 39.1 MB | glass dirt and smear overlay (photo-based) |
| **8 first choices** | | | | **435.6 MB** | |

Alternatives, only if a first choice fails its look gate (288.8 MB): `weathered_peeling_timber` (66.1 MB),
`weathered_plank_siding` (61.9), `green_metal_rust` (28.8), `blue_metal_plate` (49.3), `terry_cloth` (78.9),
ambientCG `Carpet016` (65.7). Already on disk, no download: `rusty_painted_metal` (doors, porch painted steel),
`metal_plate` (interim for galvanised flashing: no flat galvanised scan exists on Poly Haven or ambientCG),
`painted_metal_shutter` and `rusty_corrugated_iron` (cladding, infill). Rejected: Poly Haven `bitumen` (a 20 m scan:
9.8 mm per texel at 2k), ambientCG `PaintedWood*` (procedural, not scans). Joint mastic: no suitable CC0 scan found.

Fixes that need no download, for the owning tracks: doors to set 10, cladding to sets 11/13 (geometry: the block and
facade life); a per-bay seed plus `ScanUv` for the plinth, tower sides and parapet; the sealant its own material
(shading); a scan as large as the panel (codex, panel walls).

### 10.4 Limits

- The verdict is mechanical; "meets" passes the five texture checks, not the look gate (no side-by-side was made).
- Facade-life objects are placed by the C++ RNG, so they are shown in one overview (`life.png`) and not measured.
- `nearest` (how close the walk gets) is set per part by hand from its lowest occurrence; the pixel sizes assume a 50
  degree view.
- Not registered in `tools/tests.cfg`: `run_tests.py` runs only `<name>.exe` and `check_pr.py` pairs each section with
  a `tools/<name>.cpp`. `texqa.py --selftest` checks the verdict rules, the shader parser, the contrast measure and the
  projection (pass).

### 10.5 Restart point

Worktree `../stalwart-texqa` (branch `qa/texqa`), build `build-texqa`, staged in the shared checkout at
`review/perf/variants/qa-inventory/`. Regenerate: `python -I tools/review/texqa.py --assets ../stalwart/assets --out
../stalwart/review/qa` (add `--render ../stalwart/review/perf/variants/qa-inventory/stalwart.exe` after a scene change;
delete a capture to render it again). Task note `handoff/live/TASK-qa-inventory.md`.

Task log for the coordinator: 2026-12-19 5:00 AM CT · claude-2 · qa · building texture inventory (60 parts: 15 meet,
35 below, 10 no scan), 8 scans to ask for · `review/qa/building_inventory.md`, `tools/review/texqa.py`

## Ingenuity

- **Reuse:** meshcheck's pieces and contacts are the seed of the physics joint graph (`meshcheck --contacts out.json`,
  472 pieces and 899 contacts; schema in section 8.7), and `review/qa/gothic/qa_gothic.py` gives every light switch
  and debug view a pixel diff. `tools/review/texqa.py` turns the scene's own code into a texture inventory every
  Milestone 2 track can rerun: `building_inventory.json` lists per part the set, mm per texel, uv variation and
  verdict, and its `Block` camera poses come from `[block.main]` with block_gen's formulas.
- **Shortcut:** I avoided eyeballing and hand-kept lists. Switches are judged by signed pixel diffs, contact by true
  triangle distance, and the inventory by anchors that fail the run when a builder moves. Where it breaks: the 2-luma
  threshold hides leaks under about 1 % of display range, a 2 mm contact gap passes, texqa's real-material and
  how-close-the-walk-gets fields are judgement written in its table, and its contrast measure depends on the material.
- **How did they:** one fixed-time run proves 6/6 byte-identical frames, and switches compose exactly
  (living and hero diffs sum with 0 brightened pixels). The `meshcheck` test finds floating parts in 0.3 s, and
  `texqa.py` reads 60 parts' materials, scans and shader overrides from the code in 0.1 s and found that both
  panel-sized scans on disk miss 1.5 mm per texel at 2k (1.95 and 3.91 mm).

## Ingenuity review

**QA session, 2026-12-18 02:12 CT.** codex acted as the QA track in a separate session from the culture auditor that wrote `docs/audits/2026-12-18-0026.md`. Grades are for the work and its evidence. I read the current code, test assertions and available prior captures or measurements. This review ran no tests, build, game or GPU work. Capture coverage is recorded separately. Files under `review/` were available in the shared checkout, and may need to be shared separately for a later audit.

| Track | Grade | Evidence and reason | Two close angles for visual changes |
| --- | --- | --- | --- |
| bake | strong | `src/geometry/light_bake.cpp:128` and `:158` use the same measured mean that `tools/albedotest.cpp:114` checks. `TestMaterialAlbedo` compares packed bounce to a per-vertex override at `tools/baketest.cpp:307`. The report identifies the lost local color and large-triangle limits. | **Partial.** `review/bake/albedo/diff_street_porch_indirect_x8.png` shows the concrete-bounce change close up. `diff_entrance_approach_indirect_x8.png` is the same entrance from 14 m back (`data/scene.cfg:607`). The canopy bounce needs a second close angle. |
| director | form-filling | `tools/directortest.cpp:162`–`202` proves scripted seek and play-from-start agreement. The broader claim that every visible state follows the four timeline values fails for the manual hero bulb, which reads `liveTime` at `src/director/director.cpp:429`–`433`. The existing test does not establish replay of those manual effects. | — |
| engine | strong | The real XInput backend and `padtest` share `PadStateFromXInput` and `PadMapper` (`src/engine/pad_xinput.cpp:50`, `tools/padtest.cpp:139`–`152`). The legacy comparison asserts analog and button parity at `tools/padtest.cpp:275`–`279`. The report names the hardware and slot-rescan behavior outside that proof. | — |
| fog | strong | One slab-derived shade feeds bake, surfaces and fog (`src/geometry/block_gen.cpp:604`, `src/geometry/light_bake.cpp:117`, `shaders/lighting.hlsli:470`, `src/shared/post_fog.h:221`). `tools/fogtest.cpp:331`–`359` compares culling against the full solver. The report measures the leak and documents where a circular cone differs from the slab. | **Partial.** `review/shadey/cmp_qa_gothic_canopy_top.png` and `cmp_street_porch.png` show overhead and soffit effects at different fixtures: entrance 3 and entrance 2 (`data/scene.cfg:666` and `:687`). The report lacks a close above/below pair on the same canopy. |
| geometry | strong | `BlockInfo` is reused by site layout (`src/geometry/scenery.cpp:656`–`680`) and its panel slots by facade life (`src/geometry/facade_life.cpp:113`–`128`). `tools/geomtest.cpp:319`–`339` and `:402` validate the generated geometry. The report identifies unshared seams at right-angle joins. The prefab joint graph remains future work. | — |
| interior | strong | `ArmchairDesign` drives the emitted chair through `src/geometry/interior_living.cpp:467`–`478`. `tools/interiortest.cpp:554`–`599` checks named joint contacts, graph connectivity and four floor supports. The report identifies where cloth relief and static cushions stop holding up. | **Yes for the chair and books.** `review/interior/armchair/codex/interior_living_armchair_{side,back}.png` and `review/interior/living-depth/after/interior_living_books_{detail,angle}.png` are distinct close views. In the detail pass, the sofa/pillows and vitrine each have one named close view. Sofa repeats verify determinism at the same camera. |
| perf (#24, `fb74d29`) | strong | `Renderer::UploadScene` copies opaque triangles in reverse order without changing their winding, and the shaded EQUAL pass draws that copy. The old LESS pass kept the first equal-depth fragment. The reversed EQUAL draw writes that fragment last. The report ties the implementation to 20 byte-identical views and `interior_living` going from 14.96 to 4.13 ms at 4K. The indoor span also retains its per-light indoor test. | The optimization has a fixed-time comparison across 20 views. The separate bulb and halo review below adds a second close angle for those effects. |
| post | strong | `shaders/post.hlsl:96`–`105` uses the same blend for composite and isolation. `tools/posttest.cpp:118`–`125` exercises the shared helper, and `docs/agent-reports/post.md:49`–`66` reports an isolated A/B. The report states the trade-off when subpixel sparkle loses firefly damping. | **Partial.** `review/post/blend/chandelier_4k_crop_before_after.png` and the 1600×900 chandelier comparison are the same camera (`review/post/blend/blend_caps.py:125`). The streetlamp and living room validate other content. The chandelier halo and ceiling wash still need an alternate close angle. |
| scenery | form-filling | `SiteBlocked` genuinely serves trees and props (`src/geometry/scenery_trees.cpp:508`, `src/geometry/scenery_props.cpp:696`). Edge-aligned grid lines exist at `src/geometry/scenery.cpp:341`. `scenerytest` checks triangle winding and overall extent at `tools/scenerytest.cpp:333`–`355` and does not establish the headline claim of watertight curb joins. | — |
| shading | adequate | The measured base-color path and its guard against scan changes are backed by `tools/albedotest.cpp:114`–`163`, with texture verification conditional on the asset cache. The bark mean fade exists at `shaders/weathering.hlsli:241`–`251`. The texture test supports measured mean albedo and does not establish exact bark albedo at every distance. | **Partial.** `review/shading/albedo/bark_close_after.png` and `bark_mid_after.png` show the same trunk from the same side at different distances. This checks scale behavior. A close oblique view of the bark remains missing, and the material-wide contact sheet does not supply it. |
| specular | strong | `LightSeenTransmit` is shared by the visible emitter and reflected light (`src/shared/light_desc.h:88`–`98`, `shaders/scene.hlsl:112`–`113`, `shaders/lighting.hlsli:423`–`427`). `tools/lighttest.cpp:432` checks the emitter relationship. The clipping results are recorded at `docs/agent-reports/specular.md:88`–`93`, and the report names the missing reflected shade lobe. | **Yes for brass.** `review/specular/brass/compare_arms_4x.png` and `compare_arms_cam2_4x.png` are distinct close angles. **Missing for soft bulbs.** `review/specular/bulbs/compare_emissive_bulbs_4x.png` uses one close camera. The hero-pair check is distant and the brass A/B isolates a different change. |
| street | strong | The same street plan drives the build and semantic QA paths and boxes (`src/geometry/street_build.cpp:41` and `:73`–`75`, `tools/layoutcheck.cpp:1018`–`1030`). `tools/streettest.cpp:725`–`756` explicitly checks whether local gutter lows drain to inlets. The report names the assumed turning-radius limit. | **Partial.** `review/street/view_entry.png`, `view_sidewalk.png` and `view_porch.png` cover the crossing and porch at walking height (`docs/agent-reports/street.md:108`–`111`). There is no identified pair of close angles on the same gutter sag, inlet and curb junction. |

### Chandelier bulbs and halo from the second close angle

Captured on the `13f2a22` build with the QA camera config, at 1600×900, scene time 10.5 s, five warm-up frames.
`qa_gothic_chandelier_side` shifts the eye about 1.53 m to the side while keeping the same target and 50° FOV.
The full, emissive and fog-only frames for both angles are in `review/qa/chandelier-second-angle/`.

- **Holds up.** The three globes stay distinct and keep graded warm rims as their apparent size and overlap with the stem change. The fog-only frames show localized warm scattering around each globe, fading into one diffuse halo around the fixture. The laterally shifted view keeps the foreground shade readable and shows no obvious discontinuity in the halo.
- **Limits.** Bright cores still clip in both full frames. In fixed circular probes just inside the three globe outlines, all-channel 255 counts were 65/529, 57/377 and 73/613 pixels at the original angle, and 59/441, 115/901 and 71/613 at the side angle (screen-left to right). The side angle also shows a narrow bright highlight on the front shade edge and a broad near-white ceiling wash. The review establishes separation and a lit rim at both angles. Retain those features if the owner later adjusts the hot cores or ceiling wash.

#### Verification on the rebased QA worktree (`598c34d`)

- `check_pr: OK` (QA ownership and report, worktree)
- `check_pr_test: pass (0 failing checks)`
- `run_tests: 19/19 passed` (`build-qa-angle`)

Task log for the coordinator

- 2026-12-18 11:32 CT · codex · qa · graded the perf report and reviewed the chandelier bulbs and fog halo from two close angles · `docs/agent-reports/quality-review.md`

### Send back before merging

- **Director.** Scope the deterministic claim to scripted seek and identify the manual input and lamp clock exceptions. Existing `directortest` is enough to support the narrower claim. A claim about full live-frame rewind needs a recorded manual-input replay check that includes bulb and age changes across pause and seek.
- **Scenery.** Keep the proven placement reuse and describe the ground result as edge-aligned construction with bounds and winding checks. To keep the watertight claim, add a curb–ground seam check that fails on a planted gap or mismatch, and link its output.

### Planned or stale evidence references

- **`spectest` is planned.** The option table at `docs/agent-reports/specular.md:191` names it, and `docs/tracks.json:293` and `:300` reserve the source and registry section. The checkout has neither `tools/spectest.cpp` nor `[test.spectest]` in `tools/tests.cfg`. The existing `lighttest` and bulb-profile script cover different checks.
- **`luminance` is accepted but unwired.** `HANDOFF.md:83` advertises it, `src/engine/frame_setup.cpp:227` accepts the name, and `src/shared/shader_shared.h:126` reserves the ID. The post shader's debug branches at `shaders/post.hlsl:96`–`105` have no false-color luminance path. Treat filenames containing `__luminance` as unverified debug output until the shader implements the view.
- **`posttest` exists.** The “future” wording at `docs/agent-reports/post.md:296` and missing-file note at `HANDOFF.md:167` are stale. The source is present and `tools/tests.cfg:105` registers it. This review did not rerun it.

## layoutcheck: chipped edges count as ground (2026-12-19, claude-1, [coordinator] hook)

- **Fault:** `Ground()` dropped every triangle with n.y <= 0.35. A down ray that hit the steep face of a chipped nosing
  went on through the hollow block to the pavement, so `walk_street_to_entrance_2` read a 0.374 m step and a blocked
  envelope at the new precast landing.
- **Fix:** a steep first hit counts as the edge of a walkable top when an up-facing surface lies within 5 cm above it and
  4 cm behind it (opposite the face's horizontal normal). Anything else is a wall, and the ray goes on as before.
- **Selftest:** the 0.3 m block's arris is now chipped, and it still fails path.steps (the 30 cm kerb still blocks). A new
  two-step `chipped_step` flight with a chipped upper nosing passes. Mutation check: with the old `Ground()`, the selftest
  reports `path.steps expected 1, got 2: MISMATCH`, because it reads the 0.300 m step again.
- **path.envelope at steps (fixed, same commit series):** the envelope was wrong at risers. Each 0.25 m box ran its bottom
  straight from one ground level to the next, so it cut the top of any step it crossed: the selftest's porch_step and
  chipped_step both failed, and real paths passed only where the samples happened to line up with the risers. A piece
  now ends at a ground step (> 3 cm between fine samples), and the step gets a level box at the higher ground. A planted
  `low_beam` (a beam 1.9 m over a 2.2 m walk) is now the only envelope fault expected (`path.envelope 1`). Mutation check:
  with the split turned off, the selftest reports `path.envelope expected 1, got 3: MISMATCH`.

