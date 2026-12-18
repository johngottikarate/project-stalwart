# Perf track: the three slow interior views at 4K (phase 1 measurement, phase 2 fix)

Status: phase 1 done (measurement); phase 2 fix committed on the local branch `coordinator/perf-lighting-cuts`, not
pushed (waiting for the owner), 2026-12-18 CT. Started by the perf subagent of the claude-1 coordinator
(account claude-1), which stopped at a step boundary at 03:15 CT; taken over and finished by the perf agent on account
claude-2 from 03:40 CT (it let the running queue finish, then filled in the all-views tables, gaps and sources).
Base commit a8fa2d0 (main). Main has since moved to 4794a81 (see "Main moved since the baseline"). Owner decision 4 (`review/owner-2026-12-17/README.md`): "First measure which part of the
lighting pass costs the most in those rooms, then cut it without changing the look." No tracked file in the shared
checkout was edited. Variants were built in the separate worktree `../stalwart-perf` and never committed.

## Answer in short

- **Fixed (phase 2, local branch, not merged):** at 4K `interior_living` 14.96 → **4.13 ms**, `interior_kitchen_stove`
  13.69 → **5.09**, `interior_living_armchair` 12.80 → **4.62** (median of 5 against main 4794a81). The picture is
  byte-identical to main on all 20 review views at 1600×900 and on the rooms at 4K. Section "Phase 2".
- The bullets below are phase 1's findings on a8fa2d0, which led to the fix.
- **The rooms are slow mainly because of overdraw.** The scene is one draw call in generator order, with no depth
  prepass. The expensive pixel shader therefore runs about 2.6 to 2.8 times per visible pixel in the rooms.
- **A depth prepass alone takes 4.4 to 8.5 ms off at 4K.** The look is unchanged except where two coplanar faces
  touch: 166 pixels on the book spines of `interior_living`, 1 or 2 pixels in the other rooms.
- **The costliest part of the lighting pass is looping over all 34 lights for every indoor pixel.** Only 4 of them
  can light an indoor surface. Restricting the indoor loops to the indoor lights saves 2.8 to 3.7 ms and leaves the
  picture bit-identical.
- **Fog is the next largest part:** 3.3 to 4.9 ms before the cuts and 1.1 to 2.2 ms after them. Its glow is visible
  in the rooms (mean 13 to 19 of 255 levels in `fog_only`), so it stays.
- **Specular costs little.** The sphere lights, coat lobes, shades, shadeY and bulb profile each cost ≤ 0.3 ms, which
  is within noise. All specular together costs 0.3 to 0.6 ms.
- **Recommended for phase 2:** the depth prepass, the indoor light range, and skipping the sun shadow on indoor pixels.
  - Together: `interior_living` 14.85 → **4.36 ms**, `interior_kitchen_stove` 13.83 → **5.25**,
    `interior_living_armchair` 13.02 → **4.48**, `interior_kitchen_window` 11.21 → **4.61**.
  - The shader cuts are bit-exact. The prepass changes only the coplanar pixels above.
  - Without the prepass, the shader cuts alone also bring every room under 12 ms: 10.52 / 10.57 / 9.63 / 8.12.
- **A fully bit-exact alternative to the prepass:** draw the indoor triangles first (stable order), plus the same
  shader cuts. That gives 8.46 / 7.86 / 7.17 / 6.66 ms, bit-identical on all four views.
- **Found while measuring:** the chandelier lights a little of the kitchen through the bearing wall (max 19 levels,
  0.47 % of `interior_kitchen_window`). Fixing it is a look change, so it is not part of these cuts.

## Method

**Hardware.** RTX 5070 (12 GB), Windows 11.

**What I compared.**
- `stalwart.exe` RelWithDebInfo, built from main into `build-perf`. Its `scene.ps.cso` is byte-identical to the one
  the worktree compiles without defines (md5 dd1ba696).
- Variants reuse `build-perf/stalwart.exe` and its shaders. Only `scene.ps`/`scene.vs` are recompiled, from the
  worktree with `-D PERF_*` switches (`review/perf/tools/mkvar.sh`).
- The engine variants (depth prepass, indoor-first draw order) use one worktree exe (`../stalwart-perf/build-vpre`).
  A flag file next to the exe switches the variant on, so the same exe without the flag (`wt_base`) is the control:
  +0.02 to +0.09 ms, within noise.
- Every variant runs from `review/perf/variants/<name>/` inside the shared tree, so it uses the shared `data/`, as
  fog.md does.

**Timing** (`review/perf/tools/perfab.py`). I copied the review's step_timing and the fog report's interleaved A/B.
- One batch is one view with every variant in a rotated order (reversed on odd runs), plus one discarded priming
  render to let the clocks settle.
- The idle gate runs before every batch and again after it:
  - no `cs2.exe` in `tasklist`;
  - no GPU app outside the review's allowlist in `nvidia-smi`;
  - utilisation ≤ 5 % (worst of three samples after a 3 s settle).
  
  A batch during which a newcomer appeared is redone.
- `handoff/live/GPU_BUSY` ("perf <what> <time CT>") is held for one batch only (about 1 to 2 minutes), so the post and
  specular agents could capture in between. They did, several times.
- Values are medians of 5 runs at 3840×2160 of the exe's own per-pass GPU timestamps ("passes total").
  - Baseline: `--warmup 30`, as in the review.
  - Variant sets: `--warmup 60`.
  - Each set has its own `base` column, and savings are always taken within a set.
  - The spread (max − min of the 5 runs) is 0.1 to 0.7 ms per cell, so treat deltas under about 0.3 ms as noise.
- The queue waited from 00:54 to 01:00 CT while the owner played CS2. No timing or capture ran during that time.

**Look** (`review/perf/tools/lookdiff.py`).
- Each variant and the base render at 1600×900 with `--warmup 5`.
- Per view I report the max channel difference (0 to 255), the share of pixels with any difference, and the share
  with a difference > 2.
- Raw data: `review/perf/ab/*.json` (per run and medians), `review/perf/look/look.json`, and the PNGs under
  `review/perf/look*/`.

**Main moved since the baseline.** Every number here is against a8fa2d0 (`build-perf`). Main is now 4794a81:
#21 (review-fixes contract), #22 (specular: reflections at the seen radiance, about +0.02 ms at 4K) and #23 (post:
reference bloom blend, about −0.14 ms). Those are the PR authors' figures, not re-timed here; together they are well
inside the run spread and do not change which views are over budget or the ranking of the cuts. The new main changes
`shader_shared.h` and `frame_setup.cpp` (a `bloomBlend` field in `FrameConstants`) and the `ShadeLit` light loop in
`lighting.hlsli` (`LightBRDF` takes `LightSeenTransmit`): the same files and the same loop cut 2 needs. The worktree's
`PERF_*` edits are against a8fa2d0 and will not apply cleanly there, so phase 2 must be rebuilt and timed on the new
main, with a fresh `base` column built from 4794a81.

## Baseline (main, 3840×2160, median of 5, ms)

| View | review 2026-12-17 | build-perf total | scene | transparent | shadow | post + bloom + sky |
|---|---:|---:|---:|---:|---:|---:|
| `interior_living` | 15.22 | **15.31** | 14.13 | 0.40 | 0.28 | 0.49 |
| `interior_kitchen_stove` | 14.18 | **14.11** | 12.34 | 0.91 | 0.22 | 0.60 |
| `interior_living_armchair` | 13.44 | **13.31** | 11.94 | 0.66 | 0.21 | 0.47 |
| `interior_kitchen_window` (control, in budget) | 11.39 | **11.35** | 9.85 | 0.73 | 0.23 | 0.53 |

- The review's numbers reproduce within 0.13 ms. `build-review/stalwart.exe`, timed interleaved in the same batches,
  gives +0.03 to +0.15 ms.
- The scene pass is 87 to 92 % of the frame.

## Where the time goes

**Lights per pixel.** The scene has 34 point lights. Indoor surfaces skip outdoor lights, so only 4 of them can light
an indoor surface:
- light 20: kitchen pendant, range 3.6 m, the one shadowed lamp (`LampShadow`, 8 taps);
- lights 21 to 23: the three-bulb living-room chandelier, range 3.2 m.

From room-surface sampling (`layoutcheck --export` light list and the room boxes in `src/geometry/interior.cpp`):
- **Kitchen:** every surface is in range of light 20. 23 % of it is also within range of a chandelier bulb on the
  other side of the bearing wall. That bulb is not shadowed (see "Worth knowing").
- **Living room:** 61 % of the surfaces are in range of all three bulbs. 28 % are also in range of light 20, so those
  pixels evaluate the 8-tap lamp-shadow cube just to get 0 behind the bearing wall.

**Per-pixel light loops.** Each indoor fragment still runs these full loops, most of them over lights it immediately
skips:
- `ShadeLit`: 34 iterations, each loading the 80-byte `PointLight` before the indoor test;
- `NearestIndoorLamp`: 34;
- `FitterShadowFill`: 21;
- `EmitterRadiance` (emissive pixels only): 34;
- `FixtureLamp` + `MirrorLights` (lampshade glass, in the transparent pass): 34 each;
- the fog's wave-bundle test over 34 lights.

**Branches by room.**
- Kitchen: tile and enamel take the coat lobe.
- Living room: fabric takes the sheen lobe.
- Everywhere: the bulbs take `BulbEnvelopeProfile`, and the chandelier tulips and the kitchen bell run
  `ShadeFixtureGlass`. Tulle runs `ShadeLit` twice plus `IndoorAmbient`.

**Subtractive profile.** Each line removes one part and times it against base in the same set. 4K total ms saved (look
change at 1600×900 in brackets: max / % of pixels changed):

| Removed | living | stove | armchair | kitchen_window | Look |
|---|---:|---:|---:|---:|---|
| whole pixel shader (`null_ps`: geometry and raster floor) | −13.52 | −12.40 | −11.74 | −9.77 | n/a. The scene pass is then 0.45 to 0.50 ms. |
| overdraw (`prepass`, below) | −8.53 | −6.67 | −6.57 | −4.44 | coplanar contacts only |
| every point light in `ShadeLit` (`no_pointlights`) | −4.56 | −3.42 | −3.87 | −2.86 | n/a |
| the 30 outdoor lights from the indoor loops (`indoor_range`) | **−3.74** | **−2.83** | **−2.92** | **−2.77** | bit-exact |
| lamp fog and fog (`--debug-view no_fog`) | −3.69 | −4.85 | −3.40 | −3.28 | visible: `fog_only` mean 13 to 19 / 255 |
| `IndoorAmbient` (its 2 light loops + sky sample) | −2.69 | −1.91 | −2.01 | −1.80 | n/a |
| all point-light specular (`no_spec`) | −0.62 | −0.34 | −0.62 | −0.26 | large (max 231, 70 %) |
| lamp-shadow cube (`no_lampshadow`) | −0.61 | −0.77 | −0.33 | −0.51 | large: light 20 leaks into the living room (max 134, 10.7 %) |
| sun shadow on indoor pixels (`sun_indoor`) | −0.58 | −0.50 | −0.27 | −0.47 | bit-exact |
| shades + shadeY (`no_shade`) | −0.26 | −0.03 | −0.19 | −0.25 | large |
| coat lobes (`no_coat`) | −0.15 | −0.12 | −0.08 | 0.00 | max 119 |
| sphere-light specular (`no_sphere`) | −0.13 | −0.10 | +0.02 | −0.05 | max 41 |
| interior procedural materials (`no_intmat`) | −0.15 | −0.09 | −0.07 | −0.16 | n/a |
| early-out for dark or back-facing lights (`skip_dark`) | −0.10 | +0.08 | +0.27 | +0.09 | bit-exact, no gain |
| bulb envelope profile (`no_bulb`) | +0.05 | −0.04 | +0.08 | +0.10 | max 129 on the bulbs |

**Reading.** What costs time is the number of loop iterations and fragments, not the BRDF arithmetic:
- Removing all specular math saves at most 0.6 ms.
- Removing the 30 skipped iterations per loop saves 2.8 to 3.7 ms.

This matches the fog report's conclusion that the big scene shader is latency-bound. Each skipped light is still a
dependent buffer load and a branch, and the large shader leaves few waves to hide that.

The gothic pass made it worse in three ways:
- more lights;
- more loops per pixel (`NearestIndoorLamp`, `FitterShadowFill`, the emitter owner search, the fog bundle);
- a heavier body for every fragment, which overdraw then multiplies about 2.7 times.

`null_ps` shows that geometry costs only about 0.5 ms. So the scene pass is almost all pixel shading.

**Where the overdraw comes from.** `BuildScene` appends blocks, then facade life, then interiors, then scenery
(`src/geometry/scene_build.cpp`). One draw call renders everything in that order with depth `LESS`.
- The `indoor_first` variant draws every `VF_INDOOR` triangle first, keeping order within each group. It recovers
  only 1.7 to 2.1 ms (see the room table).
- So most of the overdraw is inside the rooms themselves: walls and floors drawn before the furniture, shelves and
  books in front of them.
- A depth prepass removes all of it. A draw-order sort does not.

## Variants that keep the look

Same-set medians at 4K, total GPU ms. Look checked at 1600×900 against main on all four views:

| Variant | living | stove | armchair | kitchen_window | Look vs main |
|---|---:|---:|---:|---:|---|
| base | 14.85 | 13.83 | 13.02 | 11.21 | — |
| `indoor_range` | 11.11 | 11.00 | 10.10 | 8.44 | bit-exact (4/4 views) |
| `sun_indoor` | 14.26 | 13.33 | 12.75 | 10.74 | bit-exact |
| `skip_dark` | 14.74 | 13.91 | 13.28 | 11.30 | bit-exact, no gain: drop it |
| `exact3` = indoor_range + sun_indoor + skip_dark | **10.52** | **10.57** | **9.63** | **8.12** | bit-exact |
| `prepass` | 6.32 | 7.16 | 6.45 | 6.77 | 166 px (0.0115 %, max 123) living; ≤ 2 px elsewhere |
| `prepass_exact3` | **4.36** | **5.25** | **4.48** | **4.61** | same as prepass |

The fog view (`--debug-view no_fog`) on top of `prepass_exact3` is 3.25 / 3.09 / 3.08 / 2.95. So after the cuts, the
lamp fog in the rooms costs 1.1 / 2.2 / 1.4 / 1.7 ms.

**Room cull and draw order** (set `review/perf/ab/room_4k.json`, same method, look against main):

| Variant | living | stove | armchair | kitchen_window | Look vs main |
|---|---:|---:|---:|---:|---|
| base | 14.79 | 13.79 | 13.02 | 11.19 | — |
| `exact3` | 10.37 | 10.54 | 9.67 | 7.99 | bit-exact |
| `room_living`: exact3, and the living room also drops light 20 | 10.32 | 10.54 | 9.59 | 8.01 | bit-exact (no gain over exact3: noise) |
| `room_both`: also drops lights 21 to 23 in the kitchen | 9.95 | 10.30 | 9.46 | 7.64 | kitchen_window max 19, 0.47 % (the leak, below); others bit-exact |
| `indoor_first`: draw `VF_INDOOR` triangles first | 12.94 | 11.23 | 10.76 | 9.88 | bit-exact (4/4) |
| `indoor_first_exact3` | **8.46** | **7.86** | **7.17** | **6.66** | **bit-exact (4/4)** |
| `prepass_exact3` | 4.44 | 5.38 | 4.69 | 4.78 | coplanar pixels only |
| `prepass_room_living` | 4.44 | 5.24 | 4.50 | 4.79 | coplanar pixels only |

`indoor_first_exact3` is the fully bit-exact package. It keeps the `LESS` test and the relative order inside each
group, so coplanar ties resolve as before. It leaves 3.5 to 5.3 ms of headroom.

**Other review views** (prepass on the exterior shots and the other rooms, 3 runs; the 1600×900 budget):
Set `review/perf/ab/allviews_4k.json` and `allviews_900.json`, 3 runs each, against `build-perf` (a8fa2d0), look at
1600×900 against main (`review/perf/look/look.json`). The "review" column is the owner review's "after" figure for the
same commit; Δ review checks that tonight's numbers reproduce it.

*3840×2160, median of 3:*

| View | review | base (Δ review) | prepass (Δ base) | prepass_exact3 (Δ base) | indoor_first (Δ base) | runs | worst spread | look prepass / prepass_exact3 / indoor_first |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| `shot0_t7` | 7.87 | 7.81 (-0.06) | 6.01 (-1.80) | 6.19 (-1.62) | 7.96 (+0.15) | 3 | 0.51 | max 157, 0.0384 % / max 157, 0.0384 % / bit-exact |
| `shot1_t5.5` | 4.89 | 4.75 (-0.14) | 4.68 (-0.08) | 5.02 (+0.27) | 4.80 (+0.04) | 3 | 0.56 | max 121, 0.0026 % / max 121, 0.0026 % / bit-exact |
| `shot2_t10.5` | 6.32 | 6.32 (+0.00) | 5.72 (-0.60) | 5.43 (-0.90) | 6.55 (+0.22) | 3 | 0.54 | max 125, 0.0087 % / max 125, 0.0087 % / bit-exact |
| `shot3_t5.5` | 7.63 | 7.61 (-0.02) | 6.59 (-1.02) | 6.30 (-1.30) | 7.76 (+0.15) | 3 | 0.36 | max 116, 0.0019 % / max 116, 0.0019 % / bit-exact |
| `shot4_t8` | 6.13 | 6.30 (+0.17) | 5.47 (-0.83) | 5.51 (-0.79) | 6.14 (-0.15) | 3 | 0.46 | max 138, 0.0383 % / max 138, 0.0383 % / bit-exact |
| `hero_closeup` | 9.08 | 9.28 (+0.20) | 7.48 (-1.80) | 6.71 (-2.56) | 11.88 (+2.60) | 3 | 0.22 | max 6, 0.0009 % / max 6, 0.0009 % / bit-exact |
| `qa_hero_from_ground` | 5.58 | 5.54 (-0.04) | 5.14 (-0.40) | 5.10 (-0.44) | 6.30 (+0.76) | 3 | 0.35 | max 125, 0.0042 % / max 125, 0.0042 % / bit-exact |
| `interior_kitchen_sill` | 10.23 | 10.22 (-0.01) | 8.85 (-1.38) | 5.86 (-4.36) | 9.79 (-0.43) | 3 | 0.65 | max 56, 0.0008 % / max 56, 0.0008 % / bit-exact |
| `interior_living_stenka` | 11.89 | 11.87 (-0.02) | 6.38 (-5.49) | 4.20 (-7.68) | 9.79 (-2.08) | 3 | 0.55 | max 32, 0.0015 % / max 32, 0.0015 % / bit-exact |
| `street_porch` | 7.90 | 8.23 (+0.33) | 5.62 (-2.61) | 5.71 (-2.52) | 8.03 (-0.20) | 3 | 2.08 | max 114, 0.0004 % / max 114, 0.0004 % / bit-exact |
| `entrance_approach` | 7.09 | 7.02 (-0.07) | 5.80 (-1.22) | 6.22 (-0.80) | 6.97 (-0.05) | 3 | 0.72 | max 103, 0.0052 % / max 103, 0.0052 % / bit-exact |
| `street_overview` | 8.96 | 8.95 (-0.02) | 7.26 (-1.68) | 6.96 (-1.99) | 8.91 (-0.04) | 3 | 0.54 | max 152, 0.1060 % / max 152, 0.1060 % / bit-exact |
| `qa_gothic_chandelier` | 10.34 | 10.32 (-0.02) | 6.47 (-3.84) | 4.49 (-5.83) | 6.87 (-3.45) | 3 | 0.64 | max 36, 0.0015 % / max 36, 0.0015 % / bit-exact |
| `qa_gothic_streetlamp` | 6.93 | 7.09 (+0.16) | 6.01 (-1.08) | 6.33 (-0.75) | 7.08 (-0.01) | 3 | 0.51 | max 163, 0.0157 % / max 163, 0.0157 % / bit-exact |
| `qa_gothic_facade_halo` | 7.69 | 7.49 (-0.21) | 6.29 (-1.20) | 6.59 (-0.90) | 7.77 (+0.28) | 3 | 0.52 | max 142, 0.0134 % / max 142, 0.0134 % / bit-exact |
| `qa_gothic_canopy_top` | 7.45 | 7.27 (-0.18) | 6.28 (-0.99) | 6.52 (-0.75) | 7.51 (+0.24) | 3 | 0.53 | max 147, 0.0151 % / max 147, 0.0151 % / bit-exact |

- Base reproduces the review: median −0.02 ms, range −0.21 to +0.33 ms over the 16 views. Run spread 0.2 to 0.7 ms,
  except `street_porch` (2.08 ms: its run 3 overlapped a CPU-heavy build at 04:10 CT; the median is unaffected).
- `prepass` is faster on every view (median −1.21 ms, −0.08 to −5.49). `prepass_exact3` saves most indoors (up to
  −7.68 ms on `interior_living_stenka`); on exterior views it is within noise of `prepass` (+0.27 ms on `shot1_t5.5`).
- `indoor_first` is slower on half the views, +2.60 ms on `hero_closeup` (stable over 3 runs): drop it.
- Look: the prepass changes 0.0004 to 0.106 % of the pixels on every view (`street_overview` the most). `prepass` and
  `prepass_exact3` give identical diffs on all 20 views, so all of it is the prepass's coplanar ties and the shader cuts
  are bit-exact everywhere. Phase 2 removes the ties (section "Phase 2").

*1600×900, minimum of 3* (budget 4 ms):

| View | review | base (Δ review) | prepass (Δ base) | prepass_exact3 (Δ base) | runs | worst spread | look prepass / prepass_exact3 |
|---|---:|---:|---:|---:|---:|---:|---|
| `shot0_t7` | 2.56 | 2.26 (-0.30) | 2.15 (-0.11) | 2.23 (-0.03) | 3 | 0.69 | max 157, 0.0384 % / max 157, 0.0384 % |
| `shot1_t5.5` | 1.69 | 1.75 (+0.06) | 1.92 (+0.17) | 1.46 (-0.29) | 3 | 1.42 | max 121, 0.0026 % / max 121, 0.0026 % |
| `shot2_t10.5` | 1.85 | 1.57 (-0.28) | 1.84 (+0.26) | 1.70 (+0.12) | 3 | 1.07 | max 125, 0.0087 % / max 125, 0.0087 % |
| `shot3_t5.5` | 2.05 | 2.30 (+0.25) | 2.18 (-0.12) | 1.66 (-0.64) | 3 | 2.63 | max 116, 0.0019 % / max 116, 0.0019 % |
| `shot4_t8` | 2.27 | 2.17 (-0.10) | 1.94 (-0.23) | 1.91 (-0.26) | 3 | 2.25 | max 138, 0.0383 % / max 138, 0.0383 % |
| `hero_closeup` | 2.58 | 2.51 (-0.07) | 2.43 (-0.08) | 1.63 (-0.88) | 3 | 2.65 | max 6, 0.0009 % / max 6, 0.0009 % |
| `qa_hero_from_ground` | 1.86 | 1.74 (-0.12) | 1.92 (+0.18) | 1.45 (-0.29) | 3 | 2.87 | max 125, 0.0042 % / max 125, 0.0042 % |
| `interior_kitchen_sill` | 2.62 | 2.62 (+0.00) | 2.12 (-0.50) | 1.58 (-1.04) | 3 | 4.83 | max 56, 0.0008 % / max 56, 0.0008 % |
| `interior_living_stenka` | 2.95 | 2.59 (-0.36) | 1.62 (-0.97) | 1.26 (-1.33) | 3 | 1.32 | max 32, 0.0015 % / max 32, 0.0015 % |
| `street_porch` | 2.25 | 2.20 (-0.05) | 2.07 (-0.13) | 1.90 (-0.30) | 3 | 2.99 | max 114, 0.0004 % / max 114, 0.0004 % |
| `entrance_approach` | 2.13 | 1.69 (-0.44) | 2.07 (+0.38) | 2.07 (+0.38) | 3 | 1.66 | max 103, 0.0052 % / max 103, 0.0052 % |
| `street_overview` | 3.03 | 2.79 (-0.24) | 2.33 (-0.46) | 2.73 (-0.06) | 3 | 2.78 | max 152, 0.1060 % / max 152, 0.1060 % |
| `qa_gothic_chandelier` | 2.76 | 2.45 (-0.31) | 1.99 (-0.46) | 1.30 (-1.15) | 3 | 1.35 | max 36, 0.0015 % / max 36, 0.0015 % |
| `qa_gothic_streetlamp` | 2.13 | 1.74 (-0.39) | 2.17 (+0.43) | 2.15 (+0.41) | 3 | 2.68 | max 163, 0.0157 % / max 163, 0.0157 % |
| `qa_gothic_facade_halo` | 2.31 | 1.98 (-0.33) | 2.06 (+0.09) | 2.03 (+0.05) | 3 | 2.57 | max 142, 0.0134 % / max 142, 0.0134 % |
| `qa_gothic_canopy_top` | 2.06 | 2.11 (+0.05) | 2.10 (-0.02) | 1.90 (-0.21) | 3 | 1.24 | max 147, 0.0151 % / max 147, 0.0151 % |
| `interior_living` | 3.56 | 3.28 (-0.28) | 1.76 (-1.52) | 1.61 (-1.66) | 3 | 6.14 | max 123, 0.0115 % / max 123, 0.0115 % |
| `interior_kitchen_stove` | 3.34 | 3.05 (-0.29) | 2.17 (-0.88) | 2.06 (-0.98) | 3 | 1.94 | max 2, 0.0001 % / max 2, 0.0001 % |
| `interior_living_armchair` | 3.17 | 2.86 (-0.31) | 1.69 (-1.17) | 1.66 (-1.20) | 3 | 2.10 | max 11, 0.0001 % / max 11, 0.0001 % |
| `interior_kitchen_window` | 2.90 | 3.05 (+0.15) | 2.33 (-0.72) | 1.73 (-1.31) | 3 | 2.54 | max 42, 0.0001 % / max 42, 0.0001 % |

- **These 1600×900 runs are noisy and I report the minimum.** Run 1 (04:15 to 04:26 CT) matches the review; runs 2
  and 3 have one-sided spikes of up to 2 to 3 times, inside single interleaved batches with the GPU idle before
  (spreads up to 6.1 ms on a 3 ms frame). A light 1600×900 frame lets the GPU drop clocks between frames; the owner's
  display was off overnight, which is the likely trigger. The noise only adds time, so the minimum is the honest
  estimate; medians are in the JSON. The 4K runs are not affected (spread ≤ 0.7 ms).
- With the minimum, base is −0.26 ms below the review (median), every view stays within 4 ms with or without the cuts,
  and the prepass's effect on exterior views at 1600×900 (−0.46 to +0.43 ms) is inside the noise.

## Phase 2: the fix (branch `coordinator/perf-lighting-cuts`, local)

The owner had the claude-2 session go on to the fix overnight (claude-1's coordinator had stopped at 03:06 CT). The
branch is off main 4794a81, in the worktree `../stalwart-perf2`, committed locally and **not pushed**: push, PR and
merge wait for the owner.

**What changed** (9 files, about 100 lines):
1. **Depth prepass that keeps the old tie-break.** `src/engine/renderer.cpp`, `renderer.h`.
   - The scene pass is two draws. First the opaque triangles with the scene's own VS and no pixel shader (depth
     `LESS`, writes on). Then the scene PSO at depth `EQUAL` with writes off, so the big shader runs once per pixel.
   - **The coplanar ties are gone.** Without a prepass, of two exactly coplanar fragments the one drawn *first*
     stays (`LESS` rejects the second). At `EQUAL` both pass and the one drawn *last* stays. So the shaded draw reads
     a second copy of the opaque indices in reverse triangle order, appended to the same index buffer (each triangle
     keeps its winding). D3D12 keeps primitive order within a draw, so the last one written is the original first,
     and the picture is the same as before. The phase 1 plan needed the interior generator to separate touching faces;
     this needs no generator change and stays exact for any future coplanar pair.
   - It is valid because the VS pulls vertices by `SV_VertexID` (the index value) and nothing reads
     `SV_PrimitiveID`. Both draws use the same VS bytecode and raster state, so their depths are bit-identical.
   - Cost: the index buffer grows by one copy of the opaque indices (2,680,590 → 5,328,516 indices, +10.6 MB); the
     shadow passes still draw the first copy.
   - A comment above `PSMain` in `scene.hlsl` says the scene shader must keep every fragment it gets (no `discard`,
     `SV_Depth` or UAV writes), since the prepass has no pixel shader and depth export would force late Z (MJP,
     References). The shader has none of them today.
2. **Indoor loops walk only the indoor lights.** `src/shared/shader_shared.h`, `src/engine/frame_setup.cpp`/`.h`,
   `src/engine/main.cpp`, `shaders/lighting.hlsli`, `shaders/interior_mat.hlsli`.
   - `FrameConstants` gains `indoorLightBegin`/`indoorLightEnd` (+16 bytes, 384 of the 512-byte slot;
     `renderer.cpp` now `static_assert`s that it fits). `CountLights` fills them from the light list: the first and
     one past the last light with `indoor >= 0.5`. Nothing is hard-coded, unlike the phase 1 variant.
   - `LightLoopBegin(indoorOnly)` / `LightLoopEnd(indoorOnly)` in `lighting.hlsli` give the range. `ShadeLit`,
     `MirrorLights(indoorLights)`, `NearestIndoorLamp`, `FixtureLamp` and `FitterShadowFill` loop over it.
   - **Exact for any light order.** Each loop keeps its own indoor test, so if an outdoor light ever sits between two
     indoor ones it is still skipped, as before; only iterations over lights outside the span are saved. The span uses
     `>= 0.5` because `ShadeLit` treats `< 0.5` as outdoor and `MirrorLights` `> 0.5` as indoor: a light at exactly
     0.5 stays inside the span for both.
3. **No sun shadow on indoor pixels.** `shaders/scene.hlsl`: `MakeShadowCoord` and the 16-tap `SunShadow` only run
   when `VF_INDOOR` is clear. `VF_INDOOR` is per primitive, so the branch is uniform over each quad.

Rejected from phase 1: `indoor_first` (slower on half the exterior views) and `skip_dark` (no gain).

**Verification.**
- Builds: `build-p2` in `../stalwart-main` (4794a81, the base) and in `../stalwart-perf2` (the fix), 0 warnings.
- `python -I tools/run_tests.py build-p2`: 18/18 passed. `python -I tools/ci/check_pr.py --track coordinator --head WORKTREE`:
  passes.
- Timing and look: the same `perfab.py`/`lookdiff.py` as phase 1, queued by `review/perf/tools/run_p2.sh`
  (log `review/perf/run_p2.log`, 04:58 to 06:08 CT). `base` = 4794a81 staged as `review/perf/variants/p2_main`
  (exe md5 494a4cd6, `scene.ps` aefe2552); `fix` = the branch as `p2_fix` (exe 3763f403, `scene.ps` 67dd0548).
  After the timing I only added the `scene.hlsl` comment above; the rebuilt `scene.ps.cso` is byte-identical
  (67dd0548).
- **Look: byte-identical everywhere checked.** Max channel difference 0 on all 20 review views at 1600×900
  (`review/perf/look_p2/look.json`) and on the four rooms at 3840×2160 (`review/perf/look_p2_4k/look.json`). The PNGs
  are the same size to the byte, and the fix's log shows the doubled index buffer, so these are two different builds
  giving the same picture.

**Rooms, 3840×2160, median of 5** (`review/perf/ab/p2_rooms_4k.json`, budget 12 ms):

| View | review | base 4794a81 | fix | saved | scene base → fix | look |
|---|---:|---:|---:|---:|---:|---|
| `interior_living` | 15.22 | 14.96 | **4.13** | −10.83 | 13.84 → 3.36 | byte-identical |
| `interior_kitchen_stove` | 14.18 | 13.69 | **5.09** | −8.59 | 12.13 → 3.73 | byte-identical |
| `interior_living_armchair` | 13.44 | 12.80 | **4.62** | −8.18 | 11.59 → 3.48 | byte-identical |
| `interior_kitchen_window` | 11.39 | 11.47 | **4.31** | −7.17 | 9.92 → 3.28 | byte-identical |

Run spread 0.3 to 0.9 ms, except one slow fix run on the armchair (6.20 against 4.0 to 4.8 for the other four).
The fix is a little better than phase 1's `prepass_exact3` (4.36 / 5.25 / 4.48 / 4.61 on a8fa2d0), as expected:
`skip_dark` is not in it, and the light span also skips the outdoor lights in `MirrorLights` and `FixtureLamp`.

**All review views, 3840×2160, median of 3** (`p2_allviews_4k.json`):

| View | review | base 4794a81 (Δ review) | fix (Δ base) | runs | spread base / fix | look |
|---|---:|---:|---:|---:|---:|---|
| `shot0_t7` | 7.87 | 8.07 (+0.20) | 5.61 (-2.46) | 3 | 2.42 / 0.38 | byte-identical |
| `shot1_t5.5` | 4.89 | 4.47 (-0.42) | 4.28 (-0.19) | 3 | 0.90 / 0.59 | byte-identical |
| `shot2_t10.5` | 6.32 | 5.69 (-0.63) | 4.85 (-0.83) | 3 | 0.04 / 0.15 | byte-identical |
| `shot3_t5.5` | 7.63 | 8.38 (+0.75) | 5.98 (-2.40) | 3 | 1.74 / 0.25 | byte-identical |
| `shot4_t8` | 6.13 | 6.40 (+0.27) | 4.82 (-1.59) | 3 | 1.68 / 0.36 | byte-identical |
| `hero_closeup` | 9.08 | 10.24 (+1.16) | 5.96 (-4.27) | 3 | 1.61 / 0.56 | byte-identical |
| `qa_hero_from_ground` | 5.58 | 5.93 (+0.35) | 5.05 (-0.89) | 3 | 0.77 / 0.59 | byte-identical |
| `interior_kitchen_sill` | 10.23 | 10.59 (+0.36) | **5.46** (-5.13) | 3 | 1.35 / 0.06 | byte-identical |
| `interior_living_stenka` | 11.89 | 11.73 (-0.16) | **3.75** (-7.98) | 3 | 0.55 / 0.57 | byte-identical |
| `street_porch` | 7.90 | 7.70 (-0.20) | 6.31 (-1.39) | 3 | 0.25 / 1.79 | byte-identical |
| `entrance_approach` | 7.09 | 6.82 (-0.27) | 5.41 (-1.41) | 3 | 0.40 / 2.25 | byte-identical |
| `street_overview` | 8.96 | 8.62 (-0.34) | 6.73 (-1.89) | 3 | 0.16 / 0.48 | byte-identical |
| `qa_gothic_chandelier` | 10.34 | 9.95 (-0.39) | 4.93 (-5.02) | 3 | 0.23 / 1.50 | byte-identical |
| `qa_gothic_streetlamp` | 6.93 | 7.04 (+0.11) | 7.33 (+0.29) | 3 | 1.93 / 2.36 | byte-identical |
| `qa_gothic_facade_halo` | 7.69 | 7.29 (-0.40) | 5.97 (-1.32) | 3 | 0.13 / 3.79 | byte-identical |
| `qa_gothic_canopy_top` | 7.45 | 7.03 (-0.42) | 7.99 (+0.96) | 3 | 0.33 / 1.27 | byte-identical |

- Every view is under 12 ms; the worst is 7.99 (`qa_gothic_canopy_top`). Base reproduces the review within −0.63 to
  +1.16 ms (median −0.18).
- Two outdoor views read slower with 3 runs: `qa_gothic_canopy_top` +0.96 and `qa_gothic_streetlamp` +0.29, both with
  a fix spread of 1.3 to 2.4 ms and the untouched shadow pass reading 0.8 ms instead of 0.2. A depth prepass can cost
  time where there is little overdraw (McGuire, References), so I re-timed them with 7 runs plus `shot1_t5.5` as a
  control (`review/perf/ab/p2_outdoor_recheck_4k.json`, 06:09 to 06:20 CT). **The fix is faster in 7 of 7 runs on all
  three:** `qa_gothic_canopy_top` 7.14 → 5.98 ms, `qa_gothic_streetlamp` 6.73 → 5.48, `shot1_t5.5` 4.58 → 4.23 (medians;
  scene pass 6.56 → 5.40, 6.11 → 4.96, 3.46 → 3.15). The 3-run readings were noise from short frames (Gaps).
- So no review view got slower: at 4K the fix saves 0.2 to 10.8 ms per view.

**All review views, 1600×900** (`p2_allviews_900.json`, minimum of 3, for the reason given under the phase 1 table):

| View | review | base 4794a81 (Δ review) | fix (Δ base) | runs | spread base / fix | look |
|---|---:|---:|---:|---:|---:|---|
| `shot0_t7` | 2.56 | 2.23 (-0.33) | 2.09 (-0.14) | 3 | 2.99 / 0.56 | byte-identical |
| `shot1_t5.5` | 1.69 | 1.31 (-0.38) | 1.35 (+0.04) | 3 | 0.38 / 2.03 | byte-identical |
| `shot2_t10.5` | 1.85 | 1.56 (-0.29) | 1.49 (-0.07) | 3 | 1.38 / 1.64 | byte-identical |
| `shot3_t5.5` | 2.05 | 1.97 (-0.08) | 1.62 (-0.35) | 3 | 2.84 / 0.31 | byte-identical |
| `shot4_t8` | 2.27 | 2.16 (-0.11) | 1.69 (-0.47) | 3 | 1.18 / 1.84 | byte-identical |
| `hero_closeup` | 2.58 | 2.21 (-0.37) | 2.05 (-0.16) | 3 | 3.38 / 1.93 | byte-identical |
| `qa_hero_from_ground` | 1.86 | 1.44 (-0.42) | 1.42 (-0.03) | 3 | 0.25 / 1.08 | byte-identical |
| `interior_kitchen_sill` | 2.62 | 2.52 (-0.10) | **1.52** (-1.00) | 3 | 0.69 / 0.47 | byte-identical |
| `interior_living_stenka` | 2.95 | 2.56 (-0.39) | **1.50** (-1.06) | 3 | 1.77 / 0.68 | byte-identical |
| `street_porch` | 2.25 | 2.12 (-0.13) | 2.09 (-0.03) | 3 | 0.56 / 0.38 | byte-identical |
| `entrance_approach` | 2.13 | 1.95 (-0.18) | 2.00 (+0.05) | 3 | 2.99 / 1.21 | byte-identical |
| `street_overview` | 3.03 | 2.78 (-0.25) | 2.66 (-0.12) | 3 | 2.53 / 0.82 | byte-identical |
| `qa_gothic_chandelier` | 2.76 | 2.43 (-0.33) | 1.17 (-1.26) | 3 | 1.59 / 0.80 | byte-identical |
| `qa_gothic_streetlamp` | 2.13 | 1.75 (-0.38) | 1.59 (-0.16) | 3 | 3.42 / 2.08 | byte-identical |
| `qa_gothic_facade_halo` | 2.31 | 1.93 (-0.38) | 1.71 (-0.22) | 3 | 1.09 / 0.64 | byte-identical |
| `qa_gothic_canopy_top` | 2.06 | 1.93 (-0.13) | 1.80 (-0.13) | 3 | 0.72 / 0.94 | byte-identical |
| `interior_living` | 3.56 | 3.25 (-0.31) | **1.54** (-1.71) | 3 | 0.33 / 0.94 | byte-identical |
| `interior_kitchen_stove` | 3.34 | 3.05 (-0.29) | **1.34** (-1.71) | 3 | 2.79 / 2.01 | byte-identical |
| `interior_living_armchair` | 3.17 | 2.81 (-0.36) | **1.42** (-1.38) | 3 | 1.67 / 1.82 | byte-identical |
| `interior_kitchen_window` | 2.90 | 2.66 (-0.24) | **1.35** (-1.30) | 3 | 0.31 / 1.59 | byte-identical |

- At 1600×900 the rooms gain 1.3 to 1.7 ms; the other views change by −1.26 to +0.05 ms (median −0.19), inside the
  overnight noise. The worst view after the fix is 2.66 ms (`street_overview`), under the 4 ms budget. Base is 0.08 to
  0.42 ms below the review.

## Ranked cuts for phase 2 (keep the look)

Phase 1's ranking, kept as the record. Phase 2 implemented cuts 1 to 3 (section "Phase 2"); where it differs from the
plan below, it says so there.

1. **Depth prepass.** Saves 4.4 to 8.5 ms in the rooms.
   - Engine work, in `src/engine/renderer.cpp` and `renderer.h`. No shader change.
   - The measured variant draws the opaque index range once with `scene.vs` and no pixel shader (depth write,
     `LESS`), then draws the scene PSO with `EQUAL` and no depth write. The prepass cost is inside the timed "scene"
     pass.
   - **Look:** pixels where two faces are exactly coplanar now show the face drawn last, where they used to show the
     face drawn first. Today these are 166 pixels on touching book spines in `interior_living`
     (`review/perf/look_early/interior_living/books_base_vs_prepass_x3.png`) and 1 to 2 pixels elsewhere.
   - To make it bit-exact, the interior generator separates touching coplanar faces (or drops the hidden one, as the
     craft rules ask anyway).
   - Keep the prepass on the same compiled VS: a separate position-only VS needs `precise` invariance and must be
     re-verified with the look check.
   - Exterior views: faster on all 16 review views at 4K (−0.08 to −5.49 ms); at 1600×900 within noise.
2. **Loop indoor pixels over the indoor lights only.** Saves 2.8 to 3.7 ms, bit-exact.
   - Today the 4 indoor lights are contiguous (indices 20 to 23), which is how the variant hard-codes it. Phase 2
     needs a real range or list.
   - Contract (coordinator): `src/shared/shader_shared.h` `FrameConstants` gets an indoor-light first and count (or a
     small index list). They are filled in `src/engine/frame_setup.cpp`, and the engine sorts or asserts
     contiguity at upload.
   - Consumers:
     - `shaders/lighting.hlsli`: `ShadeLit` and `MirrorLights(indoorLights=true)`. Specular-owned.
     - `shaders/interior_mat.hlsli`: `NearestIndoorLamp`, `FixtureLamp`, `FitterShadowFill`. Interior-owned.
   - Bonus, measured in `room_living`: per-room ranges also drop the living room's lamp-20 shadow lookups, which are
     exactly 0. Measured: no gain within noise (`room_living` vs `exact3`), so the global indoor range is enough.
     Per-room ranges in the kitchen (`room_both`) save another 0.2 to 0.4 ms, but they change the look (the leak in
     "Worth knowing").
3. **No sun shadow on `VF_INDOOR` pixels.** Saves 0.3 to 0.6 ms, bit-exact. `shaders/scene.hlsl` only.
   - `MakeShadowCoord` + the 16-tap `SunShadow` run for every pixel today, and indoor surfaces never use them.
   - `VF_INDOOR` is per primitive, so the branch is quad-uniform and the derivatives stay valid. Indoor transparents
     never read `sunShadow`.
4. **Not worth doing.**
   - `skip_dark` (no gain).
   - Cheaper specular for rough surfaces: all point-light specular is only 0.3 to 0.6 ms, and any cut is visible.
   - Fewer coat lobes: ≤ 0.15 ms.
   - Dropping shadeY or the bulb profile: within noise, visible.
   - Fewer transparent layers: the transparent pass is 0.4 to 0.9 ms, and `indoor_range` already takes it to
     0.23 to 0.57.
   - The lamp-shadow lookup itself: 0.3 to 0.8 ms, and it is needed.
   - Fog: 1.1 to 2.2 ms after the cuts, clearly visible. If more is needed later, the next step is the chord itself
     (fog.md's profile).

**Order.**
- Cuts 2 and 3 touch `lighting.hlsli`, `interior_mat.hlsli` and `scene.hlsl`: schedule them after the specular fix
  lands.
- Cut 1 touches no shader and can go first.
- Either of the first two alone brings all three rooms under 12 ms. The indoor light range alone leaves
  `interior_living` at 11.11 ms, or about 11.5 with the review's 30-frame runs, which read 0.3 to 0.5 ms higher. That
  margin is thin. The prepass is the robust cut, and all three together leave 7 ms of headroom.

## Worth knowing (seen while measuring)

- **Chandelier light through the bearing wall.** The three living-room bulbs are unshadowed indoor point lights with
  a 3.2 m range. By geometry they reach 23 % of the kitchen's surfaces through the 0.14 m bearing wall: the kitchen
  floor and ceiling near the wall, at the faint tail of the range window. The kitchen pendant is shadowed, so it
  does not leak the other way.
  - `room_both` drops lights 21 to 23 in the kitchen. Its look diff against main measures the leak.
    - `interior_kitchen_window` changes 0.47 % of pixels, max 19 levels. The changes are on the wall clock's rim and
      the ventilation grille on the bearing wall, the table corner next to it, and the ceiling corner there.
      Picture: `review/perf/look/interior_kitchen_window/room_both_leak_diff.png`.
    - The other three views are bit-identical.
  - Removing the leak is a look change, so it is the owner's or coordinator's call, not part of a "keep the look"
    cut.
- **Z-fighting on the books.** Touching coplanar book faces resolve by draw order today. Any change of order (prepass,
  sorting) flips them (see cut 1).

## Risks

- **Index assumption.** The phase 1 variants hard-code light indices 20 to 23 and the room split at x = 12.0. The
  phase 2 fix does not: `CountLights` derives the span from the light list, and every loop keeps its indoor test, so a
  reordered list only costs speed, never the picture.
- **More lights later.** The cuts do not fix the underlying scaling: every new light outside a room still costs
  outdoor pixels a loop iteration. Tiled or clustered culling is the general answer if the scene grows (References).
- **A `discard` in the scene shader** would leave prepass depth where nothing was shaded (holes showing the
  sky or clear colour). None exists; the comment above `PSMain` says why it must stay that way.
- **Prepass cost elsewhere.** The prepass doubles the vertex work (about 0.4 to 0.5 ms at most, from `null_ps`), so a
  view with little overdraw could get slightly slower. The all-views check found no view slower at 4K; at 1600×900 the effect is within the run noise.
- **Noise.** Run spread is 0.1 to 0.7 ms with 60-frame runs. The cuts recommended here are 10 to 30 times the spread.
  The sub-0.3 ms items are not resolved.

## Ingenuity

- **Reuse:** The measurement kit in `review/perf/tools/` (`perfab.py`, `lookdiff.py`, `mkvar.sh`, `run_all.sh`) times
  any set of shader or engine variants interleaved, behind the idle gate. It pairs each timing with a bit-exact look
  diff. A future track can reuse it for its own variants by adding a `-D` switch. The per-room light range proposed
  for `FrameConstants` is also the data a tiled or clustered light list would start from.
  The indoor-light span in `FrameConstants` is that start: a per-room or per-tile list replaces the two numbers.
- **Shortcut:** Phase 1 took one on purpose, for measurement only: hard-coded light indices and a room split at
  x = 12. Phase 2 has none: the span comes from the light list, and each loop keeps its own indoor test so the result
  is exact for any light order. The prepass is not a "close enough" prepass either: its coplanar ties were the one
  place it changed pixels, and instead of asking the generator to avoid coplanar faces, the shaded draw runs in
  reverse triangle order so ties resolve exactly as with a single `LESS` pass. The result is checked to the byte on
  every review view, not by eye.
- **How did they:** The rooms' main cost was not the new lighting math but each pixel being shaded about 2.7 times and
  looping over 30 lights it can never see. Removing both takes `interior_living` from 14.96 to 4.13 ms at 4K with a
  byte-identical picture (`lookdiff.py`, all 20 views). The reverse-order trick is the less obvious part: an EQUAL
  pass keeps the last of two equal-depth fragments, `LESS` kept the first, so reversing the draw order maps one onto
  the other at the cost of one extra copy of the index list.

## References

Pages marked "(read 2026-12-18)" were opened and read in the takeover session; the summaries are mine.

- **Forward+ includes a depth prepass.** Takahiro Harada's page for *Forward+: Bringing Deferred Lighting to the Next
  Level* (Harada, McKee, Yang, AMD, Eurographics 2012 short papers), https://takahiroharada.github.io/forward+
  (read 2026-12-18).
  - The pipeline is three steps: a depth prepass, light culling into per-tile (16×16 pixel) light lists in a compute
    pass, then forward shading where each pixel loops only over its tile's lights.
  - It lists the prepass as there to reduce overdraw, which is cut 1 here; the per-tile lists are the general form
    of cut 2. Paper record: https://diglib.eg.org/handle/10.2312/conf.EG2012.short.005-008.
- **Clustered shading.** Olsson, Billeter, Assarsson, *Clustered Deferred and Forward Shading*, HPG 2012, pp. 87–96,
  abstract at https://research.chalmers.se/en/publication/161725 (read 2026-12-18).
  - It groups view samples by 3D position and/or normal instead of 2D tiles, so lights map to samples more tightly,
    with fewer lighting computations and a better worst case at large depth discontinuities (our room walls and
    windows are exactly such discontinuities). Normals also allow per-cluster back-face culling of lights.
  - It is the scalable answer if the light count grows (Risks); for 4 indoor lights, a per-room range is enough.
- **When a depth prepass pays off.** Morgan McGuire, *Z-Prepass Considered Irrelevant* (2013),
  https://casual-effects.blogspot.com/2013/08/z-prepass-considered-irrelevant.html (read 2026-12-18).
  - The trade is a second submission of the scene (transform, rasterizer setup) against the overshading it saves;
    good front-to-back sorting already gets much of the gain. In his forward+ tests at 720p, removing the prepass
    changed frame time by 0 to 1 ms.
  - Here the opposite holds: `null_ps` puts geometry at about 0.5 ms, and `indoor_first` (a sort) recovers only 1.7 to
    2.1 ms of the 4.4 to 8.5 ms the prepass saves, because the overdraw is inside the rooms (shelves, books, furniture
    against walls) where a coarse sort cannot help. The all-views table checks his warning that a prepass can cost time
    on views with little overdraw.
- **Early-Z rules and the EQUAL pass.** Matt Pettineo (MJP), *To Early-Z, or Not To Early-Z* (2025),
  https://therealmjp.github.io/posts/to-earlyz-or-not-to-earlyz (read 2026-12-18).
  - The driver chooses early or late Z. `discard` with depth writes lowers the early cull rate; depth export and
    UAV writes force late Z. A depth prepass followed by the full opaque pass with an EQUAL test keeps the heavy shader
    off hidden pixels.
  - For phase 2: the scene pixel shader must not gain a `discard`, depth export or UAV write in the EQUAL pass, or the
    saving shrinks. This also replaces the unconfirmed GPUOpen point below.
- **Early depth test.** NVIDIA, *Life of a triangle: NVIDIA's logical pipeline*
  (https://developer.nvidia.com/content/life-triangle-nvidias-logical-pipeline). It says the raster engine can reject
  pixels by depth (Z-cull) before shading, and the final depth test happens in the ROP, after the pixel shader.
  - So fragments that pass the early test against an incomplete depth buffer are shaded and later overwritten. That
    is the overdraw the prepass removes.
  - The page does not discuss a prepass itself.
- **Depth prepass with an equal test.** AMD GPUOpen, *RDNA Performance Guide*
  (https://gpuopen.com/learn/rdna-performance-guide/). Verbatim, it names a Z pre-pass among the passes that overlap
  well with async compute.
  - The fetched page was truncated. Its pixel-shader advice to use an equal depth test after a Z prepass came to me
    only through a summary, so I treat that part as unconfirmed.
  - The measured variant is the evidence here.
- The indoor and per-room light ranges are the coarsest form of Forward+ and clustered shading: the room is the
  cluster. The full papers were not opened (the first session got a 403 and a PDF without extractable text); the
  summaries above come from the author's page and the publication abstract.
- **Latency-bound shaders.** `docs/agent-reports/fog.md`, "Performance work and measurements", with its GPUOpen and
  NVIDIA references. I used its interleaved A/B and subtractive-variant method unchanged.

## Gaps

- **Not on `main` yet.** Everything in "Phase 2" is the local branch. The milestone box is ticked only after the merge
  and a re-time on `main` with the review's own `render.py --steps timing` (perfab reads the same per-pass GPU
  timestamps, but the review's runs are 30 frames and read 0.3 to 0.5 ms higher).
- **1600×900 is noisy overnight** (one-sided spikes, the GPU dropping clocks between light frames with the display
  off). The minimum is reported; every view is under 4 ms either way, with base 2.66 ms at worst.
- **Short frames are noisier.** After the fix a room frame is 4 to 5 ms of GPU work, while the CPU side takes up to
  about 10 ms per frame, so the GPU idles between frames and some runs read high, including passes the fix does not
  touch (the shadow pass). That is why the outdoor views were re-timed with 7 runs (section "Phase 2").
- **CPU frame time is not measured.** The GPU budget is the milestone's. The exe's "CPU frame submission" line (4
  sampled frames, includes waits and Present) is bimodal, about 1 or about 10 ms, for both builds alike, so it says
  nothing about the fix.
- **Not cut, on purpose:** the lamp fog (1.1 to 2.2 ms after the cuts, visible) and the chandelier light reaching
  the kitchen through the bearing wall (a look change: owner's call, "Worth knowing").
- **The kit and the raw data are local.** `review/` is gitignored (as the owner's review package is), so
  `review/perf/tools/`, the JSONs and the PNGs live only on the owner's PC. Moving the two scripts to `tools/perf/` would
  let any track reuse them from git; that is a separate change.

## Restart point

- **Phase 2 (where it stands):** branch `coordinator/perf-lighting-cuts` in `../stalwart-perf2`, one local commit on
  4794a81, not pushed. Next: the owner says whether to push it and open the `[coordinator]` PR; merging is a separate
  question. After the merge, re-time on `main` with `review/owner-2026-12-17/tools/render.py --steps timing` and tick
  HANDOFF section 4.
- **Re-run the phase 2 checks:** `sh review/perf/tools/run_p2.sh > review/perf/run_p2.log 2>&1` from the shared repo
  root, after rebuilding `build-p2` in both worktrees (`cmd //c "tools\\build.cmd build-p2"`). It restages
  `review/perf/variants/p2_main` and `p2_fix` and resumes each step from its JSON (delete a JSON to re-time it).
- Phase 1, as left:

- **Variants.** Staged in `review/perf/variants/<name>/` (exe + `shaders/*.cso`, a flag file for engine variants).
  The worktree `../stalwart-perf` holds the `PERF_*` switches and the engine flag code. It is uncommitted, and these
  are its only changes.
- **Rebuild a shader variant:** `EXE=<exe> sh review/perf/tools/mkvar.sh <name> PERF_X [PERF_Y ...]` (run it from
  anywhere).
- **Re-time:**
  `python -I review/perf/tools/perfab.py --root . --out review/perf/ab/<set>.json --views <v,...> --variants base=build-perf,<name>=review/perf/variants/<name>,... --runs 5 --warmup 60`
  from the shared repo root. It resumes from its JSON.
- **Phase 2:** done on the branch above; the plan written here before it (cuts split across the engine, specular,
  interior and scene owners) became one `[coordinator]` change, because every file it touches is a shared interface
  or a small loop-bound edit and the specular PR it had to wait for is on `main`.
