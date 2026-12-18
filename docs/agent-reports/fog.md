# Lamp cones in fog

Status (2026-12-17 afternoon): lamp in-scatter is within its GPU budgets, and the look is unchanged (max 1 LSB). fogtest passes, including a new culled-against-full check. The canopy haze at `qa_gothic_canopy_top` comes from the light description. It is not a fog bug; see "Canopy haze" below. Nothing in this track waits on the owner.

## Restart point

Track finished. To check it again from the repository root:

- `tools\build.cmd build-fog`, then `build-fog\fogtest.exe` (or `python -I tools/run_tests.py build-fog`).
- Timing: copy `build-fog\stalwart.exe` and `build-fog\shaders\*.cso` into `review/fog/ab/<name>/`, then run interleaved fog / `--debug-view no_fog` runs at the facade camera `--camera 7.0,9.2,-29.0,0.0,7.8,-1.0,46` with `--warmup 300`. Use a discarded first run and a median of 5. The scripts used are listed under Verification. Respect `handoff/live/GPU_BUSY`.
- Look: render `qa_gothic_{chandelier,streetlamp,facade_halo}` full and `--debug-view fog_only` at 1600×900 with the current and the original fog files (`review/fog/orig/`) against the same tree, and compare per channel.

## Implementation

- `FogLightChord` in `src/shared/post_fog.h` clips a view segment to the light's spherical range. It uses the point light radius and range window, including the original bounded denominator for a legacy zero-radius light. Opaque shading supplies the surface endpoint. The sky supplies an endpoint 1,500 m along the view ray.
- **Exact split of the shade.** `LightShade` is `outside + (1 - outside) * smoothstep` across the reflector's soft edge, so the chord is split into three parts:
  - `outside` times the analytic radial integral over the whole chord;
  - `(1 - outside)` times the radial integral over the spans in full beam;
  - the shade above the spill floor across the soft spans. These use four Gauss-Legendre nodes in equiangular coordinates (`FogSoftSpan(..., base)`).

  A ray under a street lamp now costs two analytic integrals instead of three. The terms go into a fixed-slot queue (`FogTerms`, no dynamically indexed array, which would spill to scratch memory). Every case then runs through one `FogRadial` site and one `FogSoftSpan` site. The DXIL of `sky.ps` went from 5,699 to 2,314 lines.

  The split is also more accurate. On 12,112 random rays whose value changed, the new result was closer to a 65,536-step integration in 95% of them. The largest change was 1.04%: the old error was 1.49% and the new one is 0.43%.
- **Edge-crossing test.** Seen from the lamp, the line's cosine to the axis is one sinusoid with a single extremum at `x = along*h2/across`. Its range on the clipped chord therefore comes from the two end values and that extremum. Cone quadratics are solved only for edges inside that range. A chord that crosses neither edge is one span.
- **Culling in `LightInScatter`, in blocks of 64 lights.** All 34 lights take one pass. Each phase rejects only lights whose chord is exactly 0:
  1. A wave bundle test. All rays start at the camera. The wave's cone uses the first lane's direction as its axis, the widest angle to it and the longest length. `WaveActiveMin`/`WaveActiveMax` run on the float bits as unsigned integers, which order like non-negative floats and allow a single-instruction reduction. Each lane tests two lights whose loads are issued together, and the two 32-bit halves of the mask reduce independently. This is one load latency instead of two in sequence.
  2. A per-lane closest-point test (`FogChordMayHit`).
  3. The chord, lowest light first.
- `LightInScatter` uses the existing camera-to-lamp approximation for transmittance and local density. Disabled circuits skip the solve.
- Fog rays stop at the visible opaque depth. Lamp-to-scatter visibility is unshadowed (see "Canopy haze").

## Performance work and measurements

The GPU is an RTX 5070 (wave32). I timed the scene pass, fog against `--debug-view no_fog`, at the facade camera.

**Measurement method.** I timed snapshot builds of every variant against the same source tree. Other tracks were editing `scene.hlsl` and `lighting.hlsli` during the session, which moved `no_fog` alone by up to 0.26 ms. Runs were interleaved, with 300-frame averages. The first run of each set is discarded because it reads up to 0.5 ms slow while the GPU clocks settle. With this method, repeat runs agree to about ±0.03 ms. With 60-frame runs and no discarded run, the earlier noise was ±0.2 ms.

**Final medians of 5 (`review/fog/ab/ab_orig_final.json`):**

| | 1600×900 fog / no_fog / cost | 3840×2160 fog / no_fog / cost |
|---|---|---|
| original fog files, same tree | 2.116 / 1.358 / **+0.758** | 8.377 / 5.086 / **+3.291** |
| this track | 1.692 / 1.349 / **+0.343** (budget 0.4) | 6.300 / 5.084 / **+1.216** (budget 1.5) |

**Profile at 4K** (fog view only; scene ms; temporary `FOG_PROFILE` switches, since removed):

| Variant | Scene ms |
|---|---|
| no lamp loop | 5.43 |
| bundle cull only | 5.95 |
| bundle cull with a uniform load index | 5.74 |
| bundle cull without wave reductions | 5.81 |
| with candidate loads and `FogChordMayHit` | 6.15 |
| full | 6.98 |

That is far more time than the instruction count explains. The roughly 350-instruction chord over 4.5 M lit pixels comes to about 0.1 ms of issue at this GPU's rate. The code is therefore latency-bound: long dependency chains (load, reduction, sqrt/divide, load again) in a large pixel shader with few waves to hide them. So the changes that paid off shortened the chains rather than the instruction count:

| Change (same-tree A/B, 4K fog ms) | Before | After |
|---|---|---|
| previous state → term split with integer reductions | 6.50 | 6.39 |
| → single 64-light pass with paired loads | 6.34 | 6.12 |

Two variants were measured and rejected:

- unrolling the radial terms branch-free: 6.46, no gain;
- also unrolling the soft spans: 7.21, much worse. All lanes then pay for two quadratures.

## Canopy haze (`qa_gothic_canopy_top`)

**Cause.** The entrance bulbs are bare, legacy point lights: axis 0, radius 0, range 7 m. They are built by `AddLight` in `src/geometry/block_gen.cpp`, and the street porches have the same kind in `street_build.cpp`. Each bulb hangs 0.2 m under a 1.5 m deep canopy slab. The light description has no idea the slab is there. The fog integrates the bulb's full output above the slab, and the same description lights the wall above the slab (the older direct-light leak QA found). The fog solver is doing what the light description says.

**What fixes it.** Give these bulbs the shade the slab really forms: `axis (0,-1,0)`, a cut at the slab's edge angle, and `outside = 0`. The slab's nearest edges are 1.0 m in front of the bulb and 1.4 m to each side, 0.2 m up, which puts the cut about 8 to 11° above horizontal (`coneCos ≈ -0.14`, `coneSoft 0.05`). `block_gen.cpp` can compute it from the slab dimensions it already uses. One light description then fixes the fog, the direct light on the wall above and the bake together.

**Experiment.** I built a temporary snapshot only; nothing was committed. It applied that shade to the entrance bulbs inside the fog loop. Over the slab top, the fog_only luma with only light 8 against only light 11 went from +7.19 (22.08 against 14.89) to 0.00. The glow under the front edge stays. Images and numbers are in `review/fog/canopy/`, including `compare_fog_light8_orig_vs_shaded_x3.png` and `canopy.json`.

**Why not in the fog files.** I did not hard-code it here: a fog-only special case for one light would contradict the shared light description. `block_gen.cpp` belongs to geometry/coordinator and `street_build.cpp` to street, so this goes to the coordinator. A general per-light fog shadow is the follow-up for occluders that a shade can't describe.

## Verification

- Build: `build-fog` compiles all shader stages and the C++ with no warnings.
- `fogtest` passes:
  - 60 reference cases, now including the scene's real street lamp (`coneCos 0.34`, `coneSoft 0.15`, range 24) and the legacy entrance bulb. The largest scaled error is 0.0199%.
  - **New cull check:** 524,288 random rays in 16,384 wave bundles, built the way the shader builds them, for eight light kinds and positions. Every ray rejected by `FogBundleMayHit` or `FogChordMayHit` has a full-solver chord of exactly 0. The culled solver (edge test, single-span exit, term queue) matches `FullChord`, which has no shortcuts, within 2.4e-7 relative, and is bit-exact on 510,039 of the rays.
- Look, 1600×900, against renders from `review/fog/orig/` with today's tree (`review/fog/before_now2`):
  - `qa_gothic_chandelier`, `qa_gothic_streetlamp` and `qa_gothic_facade_halo`, full and fog_only: max 1 LSB, no channel over 2.
  - A repeat capture is byte-identical. There is no noise or temporal state.
- Timing, the look diff and the canopy measurements used these scripts from the session scratchpad: `abtime.py` (interleaved A/B), `fogcap.py`, `fogdiff.py`, `canopy.py`. Their outputs are in `review/fog/ab/` and `review/fog/canopy/`.

## References

- **Single scattering over a light-bounded segment.** Homogeneous single scattering can be evaluated over the part of the ray inside the light's range. This motivated integrating per lamp along the visible segment. Sure: it is the paper's central result. [Pegoraro and Parker, *An Analytical Solution to Single Scattering in Homogeneous Participating Media*](https://publications.sci.utah.edu/publications/pegoraro09/Pegoraro_CGF09.pdf)
- **Equiangular samples.** The equiangular substitution concentrates integration samples near the emitter, where inverse-square falloff changes quickly. Used within the reflector transition spans. Sure. [Kulla and Fajardo, *Importance Sampling Techniques for Path Tracing in Participating Media*](https://blogs.autodesk.com/media-and-entertainment/wp-content/uploads/sites/162/egsr2012_volume.pdf)
- **Wave intrinsics.** The DirectX Shader Compiler wiki, *Wave Intrinsics*, defines the semantics the wave-bundle cull relies on. `WaveReadLaneFirst` broadcasts the first active lane. `WaveActiveMin`/`Max`/`BitOr`/`CountBits` and `WavePrefixCountBits` cover active, non-helper lanes only, so a partial or divergent wave still forms a correct bundle of exactly the lanes that use it. Helper lanes get undefined wave results, which is harmless here because nothing takes derivatives of the fog. Sure: this is the specification text. [DXC wiki, Wave Intrinsics](https://github.com/Microsoft/DirectXShaderCompiler/wiki/Wave-Intrinsics)
- **Per-light culling before shading.** Harada, McKee and Yang (AMD, Eurographics 2012 short papers) cull lights per screen tile, then shade only the surviving list in the forward pass. Olsson, Billeter and Assarsson (HPG 2012) group samples into clusters for a tighter light list. The wave bundle is the same idea with the wave as the tile and the view-ray cone as its bounds. It needs no extra pass or buffer, which this track could not add, at the cost of a coarser bound for wide waves at low resolution. Sure about what the papers do; the adaptation is mine. [Harada et al., *Forward+: Bringing Deferred Lighting to the Next Level*](https://diglib.eg.org/handle/10.2312/conf.EG2012.short.005-008); [Olsson et al., *Clustered Deferred and Forward Shading* (preprint)](https://www.cse.chalmers.se/~uffe/clustered_shading_preprint.pdf)
- **Latency-bound against throughput-bound.**
  - AMD GPUOpen, *Occupancy explained*: occupancy is a SIMD's capacity to hide latency, and register use caps it. A shader whose waves stall on loads and dependent work that other waves cannot cover is latency-bound, while ALU-bound work gains little from occupancy.
  - NVIDIA, *The Peak-Performance-Percentage Analysis Method*: triage from per-unit throughput as a share of peak. Low throughput on every unit means latency or poor issue, not a saturated unit.

  I had no hardware counters (no Nsight in this environment). So I applied the same reasoning with subtractive variants instead: the profile table above. Removing work did not scale with its instruction count, but shortening dependency chains did. Fairly sure of the conclusion. The counters would confirm it directly and are the next step if this needs another squeeze. [GPUOpen, Occupancy explained](https://gpuopen.com/learn/occupancy-explained/); [NVIDIA, The Peak-Performance-Percentage Analysis Method](https://developer.nvidia.com/blog/the-peak-performance-analysis-method-for-optimizing-any-gpu-workload/)
- **Integer wave reductions.** The CUDA programming guide documents single-instruction warp reductions (`__reduce_min_sync` and others) for signed and unsigned integers only, on compute capability 8.x and higher. Floats have no such form. This is why the bundle reductions run on the float bits as unsigned integers. Medium certainty: I could not inspect the D3D driver's machine code. The measured gain (part of the 6.50 → 6.39 ms step) is the evidence, not the instruction listing. [CUDA C++ Programming Guide, C/C++ language extensions, warp reduce functions](https://docs.nvidia.com/cuda/archive/13.4.1/cuda-programming-guide/05-appendices/cpp-language-extensions.html)

## shadeY

Status (2026-12-17 evening): done. Coordinator contract change, implemented by the shadeY subagent on the design in
`review/fixes/NOTES.md` "## shadeY contract". Every canopy bulb is shaded again, without darkening the soffit. Build
`build-shadey`, task note `handoff/live/TASK-shadey.md`, data and images in `review/shadey/`. Nothing waits on the owner.

### The contract as implemented

- **Field.** `PointLight.pad` is now `shadeY` (`src/shared/shader_shared.h`): the world height from which the shade
  applies. Below it the light is bare. 0 means the shade applies everywhere, exactly as before. The struct is still 80
  bytes: `static_assert(sizeof(PointLight) == 80)` is kept, and a new `offsetof(PointLight, shadeY) == 76` assert pins
  the field to the former pad.
- **Function** (`src/shared/light_desc.h`, one definition for C++ and HLSL):
  - `LightShadeAt(L, dx, dy, dz, receiverY)` returns `LightShade` unchanged when `shadeY == 0`. Otherwise it blends
    from 1 to the shade over `kLightShadeYBand = 0.02 m` above shadeY, using `shade * t + (1 - t)` with a smoothstep
    `t`. The result is exactly 1 at and below shadeY, and exactly the shade from one band above it.
  - Every consumer with a receiver calls it: `ShadeLit` and `PointLightRadiance` in `lighting.hlsli` (so also the
    emitter cap and `MirrorLights`), both sites in `interior_mat.hlsli`, and the bake (`light_bake.cpp`, `p.y`).
- **Why a band.** With shadeY at the soffit + 1 cm, the band ends at the soffit + 3 cm. Under the slab it lies inside
  the slab (16 cm thick on the block, 12 cm on the porch), so no visible surface there sees it. Outside the slab, a lit
  surface that crosses the plane in the cone's soft edge gets a 2 cm ramp, about 4 px at 10 m in these views, instead
  of a one-pixel step.
- **Fog: chord split** (`FogLightChord`, `src/shared/post_fog.h`).
  - The chord's height is linear in x. So the part below `LightShadeSplitY` (shadeY + band/2) is one interval B, where
    the light is bare, and the rest is one interval A, where the shade applies.
  - The smoothstep is point-symmetric about the band's middle, so the hard split integrates like the band to first
    order (`lighttest`: 1e-6 m of excess weight over a 12 cm span).
  - The plane height comes from the ray origin in world units: `(splitY - origin.y - dir.y*s) / range`. A level ray
    then lands on the right side even 1 ulp from the plane. The offset form failed that test.
  - A chord crossing the plane downward is turned around (x to -x, dir to -dir: the same points), so B always comes
    first. B is then a span of full light like any other. It shares the `(1 - outside)` weight of the full spans and
    merges with the full span it touches.
  - The cosine has a single extremum, so a full set on A that is not one interval is two spans at A's two ends, and
    one of them touches B. So the three `FogTerms` slots still suffice; no fourth slot was added. A temporary counter
    over every fogtest chord, plane rays included, found 0 overflows. It was removed after the check.
  - After the plane block, `[lo, hi]` *is* A, and the whole chord is `[bHi > bLo ? bLo : lo, hi]`. A light without a
    plane therefore carries only `bLo`/`bHi` through the cone code.
  - The culls are unchanged: the plane only removes shade.
- **Light data.**
  - `src/geometry/slab_shade.h` (new, shared) holds `ShadeUnderSlab(L, outline, topRise, underY)`. The cone is the
    least-squares circle on the unit sphere through the outline's directions: the smallest eigenvector of their
    covariance, by power iteration on trace(C)·I - C. The helper also sets `outside = 0` and
    `shadeY = underY + kShadePlaneAboveUnderside` (0.01 m).
  - `block_gen.cpp`: the entrance canopy is now named constants (`canOut 1.5, canHalf 1.4, canUnder 2.62, canTop 2.78,
    bulbOut 0.5, bulbY 2.42`), used by the slab, the soffit, the lamp box, the `RecordSolid` box and the shade.
    `AddLight` returns the light.
  - `street_build.cpp`: the drip edge is now `kDripT 0.02, kDripDrop 0.05, kDripRise 0.03`. The porch lamp is fitted to
    the drip edge's outer lower outline, which tilts the cone 6.0° for the off-centre lamp: axis
    (-0.0999, -0.9943, 0.0369). Its shadeY is `canopyUnder + 0.01` = 2.66.
  - Result: 7 lights have a plane, the 6 block entrances (shadeY 2.63, cone -0.1361 ± 0.0352) and the porch (light 24).
- **The top-outline clamp stays.** NOTES suggested dropping it (`lo = max(lo, top)`, the dark end never below the
  slab's top outline). Measured against the scene's triangles (`lighttest`), the two choices err by the same total:

  | porch | open directions above the plane, kept (truth 1) | directions into the slab, leaked (truth 0) |
  |---|---|---|
  | with the clamp | 0.811 | 0.040 |
  | without it | 0.831 | 0.044 |

  The clamp makes "no light over the slab top" hold by construction for any slab, so it stays. The block's fit never
  reaches the clamp.
- **ShadeBark (shading contract request 4).** `ShadeBark(pin, albedo, rough, V)` now takes the material values like
  its siblings. It is called beside `ShadeFrame` in `scene.hlsl` and removed from `MaterialSpecular`.

### Results

| budget | target | before | after |
|---|---|---|---|
| haze above the slab, `qa_gothic_canopy_top`, fog_only light 8 - light 11 | ~0 | +7.155 | **0.000** |
| haze above the porch slab, light 24 - light 11 | ~0 | +4.652 | **0.000** |
| `street_porch` soffit luma (box 420,120-1000,200) | >= 150 | 157.53 | **157.53** |
| `street_porch` door top luma | unchanged | 174.68 | **174.68** |
| slab top, full render with light 8 / light 24 only | lower | 81.65 / 84.34 | 76.14 / 79.68 (what is left is ambient and sky) |
| before exe + after shaders: shadeY-0 code paths and the ShadeBark move | byte-identical | | **0 LSB on all 31 captures** |
| shadeY-0 chord against the pre-change `FogLightChord` (CPU) | bit-identical | | **12,800,000 random rays, 0 differ** (`review/shadey/ident.cpp`) |
| build `build-shadey` | 0 /W4, 0 DXC warnings | | **0, 0** |
| `run_tests build-shadey` | all green | | **17/17** (`review/shadey/run_tests.log`) |

**Every other review view** (1600×900, `review/shadey/captures.json`, before | after | 4× difference in
`review/shadey/cmp_*.png`):
- **0 LSB:** the six interiors, `hero_closeup`, `qa_gothic_chandelier` and shot 2.
- **2 LSB:** `qa_hero_from_ground`, in its bottom 60 rows: the fog from the entrance bulbs below the frame.
- **Changed only above a canopy, where a canopy light used to reach above its slab** (max LSB, pixels changed by more
  than 1 LSB):
  - shot 0 132 / 19k, shot 1 39 / 5k, shot 3 178 / 577k, shot 4 137 / 16k;
  - `street_porch` 123 / 90k (the facade over the canopy; the soffit is unchanged);
  - `entrance_approach` 153 / 120k, `street_overview` 196 / 8k;
  - `qa_gothic_streetlamp` 20 / 17k (the haze of the canopy bulbs at the bottom of the frame);
  - `qa_gothic_facade_halo` 148 / 78k;
  - `qa_gothic_canopy_top` 179 / 811k (the 7 m haze sphere over the slab covers most of this frame).

  In every one of these, the light that leaked onto the facade over the canopy and the glow in the fog above it are
  gone. The diff images show nothing below the slabs.

### Tests

- **`lighttest`: 415 checks.**
  - `LightShadeAt` gives exactly 1 below shadeY and at it, exactly the shade above the band, and half at the split.
    It fades in monotonically, and the hard split carries the band's weight.
  - shadeY 0 is bit-identical to `LightShade` at every height.
  - The real entrance slab, fitted by `ShadeUnderSlab`: the soffit is lit. The slab top (2.78) and the facade 0.3 m
    over the slab get 0. The cone stays within the analytic cut of a centred bulb.
  - **New scene check (`TestShadePlanes`), for every light with a plane, against the scene's own triangles:**
    - A ray cast up from the bulb finds the soffit 1 cm under shadeY (2.620 and 2.650), and the soffit is lit.
    - Down-rays over a 5 × 5 m grid find every top surface over the plane whose segment to the bulb first enters a
      horizontal underside. That surface, and the air up to 2.5 m over it, must get **0** light. All 7 lights pass:
      1,512 to 2,036 points each, worst shade 0.
    - Open directions above the plane keep 0.881 (block) and 0.811 (porch) of the bulb on average.
- **`fogtest`: 100 reference cases** (was 60).
  - Per canopy light: below the plane, above it, crossing upward and downward, level 1 mm under and over the band,
    level at the plane and ±1 ulp, down through the bulb (axial), over the bulb across the plane and both cone edges,
    and rising past the side.
  - The street lamps, with planes through the beam and under it, on the original ten rays.
  - Exact expectations:
    - below the plane = the bare light, bit for bit;
    - above the plane = the shaded chord, bit for bit;
    - a crossing chord lies strictly between them;
    - reversing a crossing chord leaves it unchanged;
    - −1 ulp is bare and +1 ulp is shaded;
    - a level ray inside the band lies between both sides.
  - 262,144 plane rays in the culled-against-full check. The full solver splits the chord its own way: the bare part
    is integrated separately, with no shared terms and no merged spans. The worst difference is 8.8e-6, and 241,763
    rays are bit-exact.
  - The original 524,288-ray check is unchanged: 510,039 bit-exact, worst 2.42e-7, checksum 24799.784590.
- **Each case fails without the feature** (`review/shadey/removed/*.txt`, script `review/shadey/removed.py`):

  | feature removed | lighttest | fogtest |
  |---|---|---|
  | `LightShadeAt` ignores shadeY | **12 failures** (soffit unlit on all 7 lights, plane maths) | **17 failures** |
  | `FogLightChord` without the split | 0 | **93,939 failures**, worst error 95% |
  | `ShadeUnderSlab` without the top clamp | 0 | 0 |

  Without the clamp the slab top still stays dark. That result is why the clamp's value is measured above, not
  assumed.
- **Found on the way:** the existing solver's value for a chord passing within millimetres of an emitter depends on
  its orientation, by up to 5e-4 relative, because the cone roots are ill-conditioned there. This is not new. With no
  plane, the forward and reversed chords give 3.6576 and 3.6592, against a reference of 3.699. So the full solver
  turns plane-crossing chords the way the shader does.

### Timing

Interleaved A/B, 300 warmup frames, first run discarded, median of 5, GPU ms (`review/shadey/timing/timing.json`).
Variants:
- **before:** the untouched tree.
- **shaderonly:** the before exe with the after shaders. No light has a plane yet, so this is the shader cost alone.
- **after:** everything.

| view | scene pass before / shaderonly / after | whole frame before / shaderonly / after | Δ frame, shaders | Δ frame, all |
|---|---|---|---|---|
| kitchen 1600×900 | 2.052 / 2.086 / 2.077 | 2.539 / 2.584 / 2.573 | +0.045 | +0.034 |
| kitchen 3840×2160 | 9.258 / 9.488 / 9.486 | 10.736 / 10.986 / 10.987 | +0.250 | +0.251 |
| chandelier 1600×900 | 2.083 / 2.098 / 2.084 | 2.458 / 2.467 / 2.448 | +0.009 | -0.010 |
| chandelier 3840×2160 | 8.733 / 8.835 / 8.854 | 9.596 / 9.718 / 9.721 | +0.122 | +0.125 |
| facade_halo 1600×900 | 1.637 / 1.653 / 1.670 | 1.958 / 1.977 / 1.995 | +0.019 | +0.037 |
| facade_halo 3840×2160 | 6.349 / 6.356 / 6.397 | 7.054 / 7.060 / 7.104 | +0.006 | +0.050 |
| street_porch 1600×900 | 1.476 / 1.498 / 1.523 | 1.781 / 1.806 / 1.834 | +0.025 | +0.053 |
| street_porch 3840×2160 | 6.664 / 6.744 / 6.865 | 7.350 / 7.432 / 7.550 | +0.082 | +0.200 |

**The shader cost, split up** (kitchen 4K, the view that moved most, shader-only variants on the before exe,
`review/shadey/timing/diag_kitchen_4k.json` and `diag2_kitchen_4k.json`, whole frame against `v_none`, the before
shaders rebuilt and byte-identical to them):
- chord split alone: **+0.193 ms** (scene +0.158), and +0.203 in the second run (`v_fog1` there);
- `LightShadeAt` calls alone: +0.071 ms (scene +0.051);
- ShadeBark move alone: +0.032 ms (scene +0.015, within noise);
- all three: +0.269 / +0.256 ms.

No light has a plane in these variants, so the plane code never runs. The cost is the larger shader: scene.ps grew from
36,144 to 36,885 DXIL lines and 457 to 472 loads, and sky.ps from 2,429 to 2,671 lines. That points to register
pressure or occupancy. It is not executed work.
- **The reduced-state try did not help.** I tried a version that carries no extra A bounds through the cone code
  (`[lo, hi]` becomes A after the plane block). It passed every test and was bit-identical at shadeY 0, but it measured
  +0.199 against +0.203 for the first version. It is not kept.
- **The street_porch gap is executed work.** street_porch 4K adds another +0.12 ms over shaderonly, because there the
  plane path runs for light 24 across the whole facade.

**The +0.3 to 0.4 ms 4K whole-frame question.** The shader change does not explain that gap and does not move it. In
every row the whole-frame delta follows the scene-pass delta to within 0.03 ms. Sky and transparent move by at most
0.016 ms. Nothing outside the passes changes.

**No cheap fix is proven.** The one I would try next keeps the plane case out of the shared cone code: the chord
function returns at once for a plane-free light (bit-identical), and a separate `[branch]` handles a plane light. That
light is wave-uniform in the loop, so the plane registers would only be live inside that branch. It is untested, so it
is a follow-up, not a claim.

### Limits

- **A cone is not a rectangle.** Directions between the slab's lower and upper outline are dark for a receiver just
  over the slab and lit for a far one. The cone has to pick one of these. Against the scene's triangles it errs by
  0.04 of the bulb in directions into the slab and keeps 0.81 to 0.88 in open space (see the table above).
- **The drip edge hangs 5 cm under the porch soffit.** The plane is set by the soffit (2.65 + 0.01), so a 6 cm wedge
  just outside the drip edge, between 2.60 and 2.66, still sees the porch lamp bare. The real drip edge shades it.
  Moving the plane down would darken the soffit again. A second, outline-shaped plane would be the fix if it ever
  shows. It does not show in any review view.
- **A level ray inside the 2 cm band** takes one side of the split or the other, while the band itself would give a
  blend. Only a camera within 2 cm of shadeY (2.64 or 2.67 m) sees this, as one row of pixels at its horizon.
- **The bake** traced occlusion rays before this change, so it already stopped at the slab. `LightShadeAt` only keeps
  it identical to the runtime light description.

### References (shadeY)

- **Plane fit by the smallest eigenvector.** Shakarji (NIST, 1998) shows that the correct eigenvector for a
  least-squares plane is the one of the smallest eigenvalue (or the smallest singular vector). `ShadeUnderSlab`'s
  cone is that plane through the outline's unit directions: its normal is the axis, and its offset is the cone's
  cosine. Sure: I checked the paper's text. [Shakarji, *Least-Squares Fitting Algorithms of the NIST Algorithm
  Testing System*, J. Res. NIST 103(6)](https://nvlpubs.nist.gov/nistpubs/jres/103/6/j36sha.pdf)
- **Single scattering with occluders.** Billeter, Sintorn and Assarsson (HPG 2010) compute single scattering in
  homogeneous media with shadows from arbitrary occluders. They build a light volume from a shadow map and rasterize
  it. That is the general follow-up for occluders a shade cannot describe (a wall between a lamp and the viewer).
  shadeY is the closed-form special case for a horizontal slab over the light. Sure about the paper's subject: I
  checked its title and abstract. [Billeter et al., *Real Time Volumetric Shadows using Polygonal Light
  Volumes*](https://www.cse.chalmers.se/~uffe/volumetricshadows.pdf)
- **The analytic chord** is still the one from Pegoraro and Parker, cited under References above. The plane only cuts
  the chord into two intervals of the same integral.

### Restart point

Done. To check it again:
- `cmd //c "tools\\build.cmd build-shadey"`, then `python -I tools/run_tests.py build-shadey`.
- Captures: `python -I review/shadey/shadeycap.py <repo>`. It renders whatever PNG is missing under
  `review/shadey/{before,shaderonly,after}/`.
- Timing: `python -I review/shadey/shadeytime.py <repo> <views>` (env `SHADEY_VARS`, `SHADEY_RES`). Run it under
  `handoff/live/GPU_BUSY`.
- Shader variants: `review/shadey/variants.py`.

## Ingenuity

- **Reuse:** `FogLightChord`, `FogBundleMayHit` and `FogChordMayHit` in `src/shared/post_fog.h` compile for HLSL and C++, so `tools/fogtest.cpp` checks the exact shader code. The wave-bundle cull could serve any per-pixel light loop that starts at the camera, such as glass or particles. `PointLight`'s shade parameters, the same ones the surface lighting uses, also drive the fog, so the canopy fix belongs in `block_gen.cpp` light data and nowhere else. shadeY carried that through: one `LightShadeAt` in `src/shared/light_desc.h` serves the surfaces, interiors, bake and fog chord, and `ShadeUnderSlab` in `src/geometry/slab_shade.h` fits a shade for any lamp under any slab outline (the block entrances and the porch use it now).
- **Shortcut:** Transmittance and density use one camera-to-lamp value per light, which drifts on long chords through steep height gradients. Lamp-to-fog visibility is unshadowed, so occluders a shade cannot describe still leak, such as a wall between a lamp and the viewer. I avoided any approximation of the chord itself: every cull is exact, and fogtest proves it on 524,288 rays. shadeY's cone still breaks where a slab is not round: just over the slab it leaks 0.04 of the porch lamp into the slab's directions, and a 6 cm wedge outside the porch drip edge stays bare. I avoided the sliver shortcut of joining near-emitter spans, which drifted 2.7e-4 from the full solver.
- **How did they:** One wave's 32 view rays share a single cone test per light, two lights per lane, so 34 lamps cost each pixel two bounding tests. The chord is split exactly at the reflector's spill floor. `fogtest` shows 0 culled-but-lit rays in 524,288, with a worst difference of 2.4e-7 from the full solver. Lamp-fog cost fell from +3.29 to +1.22 ms at 4K and from +0.76 to +0.34 ms at 1600×900 on the same tree, with the look within 1 LSB. shadeY removed the canopy haze over the slab (+7.155 to 0.000, porch +4.652 to 0.000) with the soffit at 157.53 both before and after. Removing the chord split fails 93,939 `fogtest` cases.
