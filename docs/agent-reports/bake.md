# Gothic lighting bake

## Restart point

**Bounce albedo fix (2026-12-17): done, nothing half-finished.** The bake now bounces each material's measured mean albedo through `MeanMaterialAlbedo` (see "## Bounce albedo fix"). Build dir `build-bakefix`; reproduce with `cmd //c "tools\\build.cmd build-bakefix"` and `python -I tools/run_tests.py build-bakefix` (17/17). Captures: `python -I review/bake/albedo/capture.py --exe build-bakefix/snap_after/stalwart.exe --out <dir>` (takes `handoff/live/GPU_BUSY`). The coordinator updated `tools/interiortest.cpp` for the one-pendant HERO layout and it passes (261 checks), so the old interiortest note is closed. No code was committed or pushed by this track.

**Post handoff.** The owner flagged pixelation around the bulbs in the current build. The `no_bloom` and `bloom_only` captures are byte-identical because the current post shader does not consume those controls. Both retain the halo, so the debug comparison cannot yet isolate its cause. The existing 40-tap spiral in `post.hlsl` is the first path to inspect. The post track owns filtering and bloom. The specular track owns the brass, glass and emitter appearance.

## Storage decision

| Option | Desk estimate | Close-up behavior |
|---|---|---|
| Sparse vertex samples, selected | 4.97 MB vertex lookup plus 48 bytes per baked vertex. At 105,965 interior vertices the combined estimate is 10.06 MB. The measured interior and entrance buffer is 12.54 MB. | Samples sit on each wall side and are traced against the actual 8 cm partition. Large triangles can smear a steep gradient. |
| Irradiance probes | 4,160 probes at 25 cm spacing in 65 m³. About 2.25 MB for ten RGB16 sets of nine coefficients before visibility storage. | Interpolation crosses narrow partitions unless visibility is tested. Epic documents this leak and the density tradeoff. [Volumetric Lightmaps](https://dev.epicgames.com/documentation/unreal-engine/volumetric-lightmaps-in-unreal-engine?lang=en-US) |
| Lightmap atlas | At 2 cm pitch, 2,500 texels/m² and 10 MB per 100 m² for ten 32-bit RGB groups before padding. | Better control of detail away from vertices. Needs a new UV workflow, storage and seam validation. |

The 106k-vertex flat already has roughly 25 cm room tessellation. The first 16-ray pass exposed visible sample variation, so the scene now uses 96 rays per selected vertex. The courtyard prototype fades to zero across the last 4 m of a 20 m radius around entrance_2. Unbaked outdoor surfaces still use the existing AO and sky. A constant cool sky group enters the modelled flat through unoccluded rays; the nine-coefficient HDR projection is deferred.

For reflectance, the CIBSE guide places ceilings at 0.7–0.9 and large furnishings at 0.2–0.7. The flat uses authored linear whitewash around 0.69–0.74, wallpaper channels of 0.34–0.52, and darker furniture wood. These colors are material estimates. The bake clamps the snow channels to 0.76–0.82, below the up-to-90% reflectance cited for freshly fallen clean snow. [CIBSE lighting guide](https://www.cibse.org/media/mxymm5no/en12464-2011.pdf#page=24) · [NSIDC snow albedo](https://nsidc.org/learn/ask-scientist/snow-cover-changing)

## Implementation

- `MeshRayCaster` exposes the AO BVH's closest hit, source triangle, barycentric weights and any-hit queries. It can filter emitters while retaining opaque wall occlusion. The AO validation suite still passes.
- `BuildLightBake` traces a deterministic cosine-weighted one-bounce gather. Visibility and reflected diffuse use the shared `LightFalloff`, `LightShade` and `LightSourceRadius` functions. Each of the ten groups is stored independently. The shader applies live channel levels at vertex fetch. Its debug selector isolates a channel, so multiple bulbs on one channel appear together.
- The kitchen lamp is on HERO, radius 0.028 m, 38° downward opening and 0.5 spill. Three living bulbs are on LIVING, radius 0.022 m, 0.24 m from the hub axis and 0.095 m above the hub, with upward shades and a third of the previous fixture intensity each. The positions follow the current chandelier geometry's seed and dimensions. The fallback bounce uses `LightFlux`. The old bell subtraction and separate flux factor were removed together.
- This is indirect diffuse with one reflection and a simplified sky entry contribution. It does not bake specular transport, sky HDR, movable props or layered glass transmission. Local AO remains in the existing geometry data and the gather also uses physical visibility.
- The Photon study §5.8 showed why a voxel flood is a poor fit for these thin partitions, and §5.5 informs the deferred sky projection. The implementation uses Stalwart's geometry and CPU BVH.

## Verification and measurements

- MSVC/DXC build completed. The shared suite passed 13 of 14 tools. `aotest` passed 25 checks, `lighttest` passed 374, `meshcheck` passed, and `baketest` passed. Its closed-box integrated result was 12.69891 versus 12.56637 expected for one bounce, a 1.05% difference. The `interiortest` failures all concern the old two-light HERO layout.
- The scoped bake selected **157,613 of 1,243,617 vertices**, used **12.54 MB** (11.96 MiB), and took **1.58–2.19 s** over five shared-machine runs with 96 rays. The wider 16-ray draft used 35.47 MB before the entrance-area limit.
- Matched 1280×720 fixed-time captures are in `review/bake/` as `codex-before-interior_living.png`, `codex-before-entrance_approach.png`, `codex-final-living.png` and `codex-final-courtyard.png`. The frozen baseline was copied under `build-bake` for capture so no files in `build-before` changed. GPU full-pass smoke samples were 1.905 → 2.496 ms for the living room and 1.058 → 1.396 ms for the courtyard. These numbers include other in-flight lighting changes and shared GPU activity. The coordinator owns final isolated timings.
- Indirect-only living captures were byte-identical with 2 and 5 warm-up frames (`ec3b91ccbaa2…`). Setting `living=0` changed the hash (`b9922a077001…`) and the synthetic test checks that the HERO and sky records stay independent.
- The track policy check sees all lanes in the shared branch, including the coordinator contract and the explicitly assigned single `scene_build.cpp` line. The coordinator should place that line in the integration change and rerun policy on the intended PR diff. The owned file whitespace check passed.

## Bounce albedo fix (2026-12-17)

Shading contract request 5, approved by the coordinator. The shading albedo pass gave each outdoor `[material.*]` a
measured `albedo` and derived `tint = albedo / texture mean`, so dark warm scans now have tints above 1. The bake used
`tint` as its bounce reflectance, capped at 0.9, so concrete bounced 0.9 instead of its measured 0.36.

**Change.**
- `src/geometry/light_bake.h/.cpp` now has one function, `MeanMaterialAlbedo(cfg, section)`, plus
  `MeanMaterialAlbedos(cfg)` for all materials in material-id order. It answers "what does material M reflect on
  average". It returns the declared `albedo` when there is one. Otherwise it returns `tint` (default 0.45), which is
  exactly the old rule, so every material without `albedo` bounces the same value as before.
- `BuildLightBake` reads its per-material bounce colour from that function.
- `tools/albedotest.cpp` (shading's file) takes its target albedo from the same function. It is a four-line change
  and its checks are unchanged. The bake and the test can no longer disagree about a material's colour.
- `VF_ALBEDO_OVERRIDE`, the metal and glass ×0.15 factor and the snow clamp of 0.76–0.82 are unchanged.

**The 0.9 cap stays as a physical safety limit.** No measured diffuse white goes above it: fresh snow is 0.85–0.90
and white paint 0.75–0.85 (References 3 and 6). With measured albedos it never binds on an outdoor material, since the
highest is panel at 0.40. It now binds only on flat colours above 0.9: `[material.cloth]` (tint 1, 1, 1, laundry) and
the green channel of `[material.glassware]` (0.95). Both bounced 0.9 before and still do.

| Material | Bounce before, tint capped (lum) | Bounce after, measured albedo (lum) |
|---|---|---|
| panel | 0.900, 0.900, 0.900 (0.900) | 0.400, 0.390, 0.370 (0.391) |
| concrete | 0.900, 0.900, 0.900 (0.900) | 0.370, 0.360, 0.340 (0.361) |
| paving | 0.900, 0.900, 0.900 (0.900) | 0.300, 0.295, 0.280 (0.295) |
| asphalt | 0.900, 0.900, 0.900 (0.900) | 0.155, 0.152, 0.145 (0.152) |
| dirt | 0.900, 0.900, 0.900 (0.900) | 0.165, 0.145, 0.120 (0.147) |
| roof | 0.728, 0.727, 0.783 (0.731) | 0.085, 0.083, 0.080 (0.083) |
| bark | 0.310, 0.300, 0.280 (0.301) | unchanged (untextured, so tint equals albedo) |
| all others (interior materials, snow, sealant, frame, rust, statue, lamp, glass, cloth) | tint | unchanged |

**Verification.**
- `cmd //c "tools\\build.cmd build-bakefix"`: 0 warnings at /W4. `python -I tools/run_tests.py build-bakefix`: 17/17.
  `baketest` reports 0 failures and `albedotest` checks 7 materials with 0 failures.
- New `baketest` case `TestMaterialAlbedo`:
  - A config material with `albedo = 0.25` and `tint = 2.0, 2.2, 3.1` must give packed bounce bytes identical to the
    same box with a per-vertex override of 0.25.
  - A tint-only material must still bounce its tint.
  - `MeanMaterialAlbedos` must return one entry per section, in file order, with a 0.45 default.
  - Mutation check: when the function ignores `albedo`, the case fails two checks.
- Full-scene CPU comparison (scratch tool, same scene, `scene.cfg` with and without its `albedo` lines). The bake
  changed 30,423 of 67,696 outdoor samples. Mean bounce luminance over outdoor samples fell to 0.28× on the street
  channel, 0.45× on steady lights and 0.43× on channel 0. The drop is not 0.4× everywhere because a sample's bounce
  mixes surfaces whose albedo did not change.

**Interiors are not quite byte-identical, and that is physically right.** All materials without `albedo` bounce
exactly as before. However, 5,148 of the 89,917 interior bake samples (5.7 %) changed. Their gather rays hit
panel-material surfaces inside the flat: 118 non-indoor `MAT_PANEL` vertices lie inside the flat's bounds, which are the
window reveals and jambs. The kitchen pendant lights those reveals, and they now bounce 0.39 instead of 0.9. The mean
interior effect is −0.2 % on HERO (0.02923 to 0.02916 mean luminance), under 0.1 % on LIVING, and exactly 0 on the sky group.

Captures at 1600×900 with warm-up 5. Before and after use the same compiled shaders and the same `scene.cfg`
(sha256 `da82561f…`), so the only difference is the bake. Every image repeated byte-identically in a second before run.

| View | Normal: mean display luma | Indirect debug view: mean display luma |
|---|---|---|
| shot 0 (t 7) | 78.84 → 78.82 | 48.80 → 48.71 (−0.2 %) |
| shot 2 (t 10.5) | 86.75 → 86.75 | 25.78 → 25.78 |
| `entrance_approach` | 84.89 → 84.25 (−0.8 %) | 28.37 → 27.08 (−4.5 %) |
| `street_porch` | 100.20 → 97.86 (−2.3 %) | 29.20 → 25.25 (−13.5 %) |
| `hero_closeup` | 109.36 → 109.28 | 43.26 → 43.18 (−0.2 %) |
| `interior_kitchen_window` | 1.73 % of pixels changed, max 1/255 | 4.73 % of pixels changed, max 1/255 |
| `qa_gothic_chandelier` | 0.11 % of pixels changed, max 1/255 | 0.66 % of pixels changed, max 1/255 |

The outdoor indirect light now drops to match the real albedo. The biggest drop is under the `entrance_2` canopy lamp
(`street_porch`), where the lamp-lit concrete and paving had been bouncing 0.9. This is also where the shading pass
saw new clipping. Shots 0 and 2 and `hero_closeup` barely change, because the outdoor bake only covers the 20 m
courtyard around `entrance_2` and lamp ranges. Everything else uses AO and sky.
- Files: `review/bake/albedo/{before,after}/*.png` (with `.log`), `hashes.json`, `stats.json`.
- Amplified differences: `diff_street_porch_indirect_x8.png`, `diff_entrance_approach_indirect_x8.png` and
  `diff_interior_kitchen_window_indirect_x128.png`. The kitchen one is dither-level 1/255 speckle on the
  pendant-lit ceiling and walls.

**Bake time and memory.**
- Memory is unchanged: 783,745 float4, 12.54 MB, for the same 157,613 selected vertices. The fix changes values,
  not the layout.
- Time is unchanged within noise: 2.096 s before and 2.100 s after. Each figure is the fastest of six runs, with the
  order alternated, on the same scene in one process, holding `GPU_BUSY`. The CPU was shared with other agents. An
  earlier fixed-order run showed a false 20 % gap: the second configuration always ran on a warmer, busier CPU.
  Alternating the order removed it.

**What invalidates the bake now:** changing an `albedo` (or the `tint` of a material without one), as well as
moved lights and moved geometry. Retexturing a material that has `albedo` no longer changes the bake.

**Follow-up for the street track.** Shading recommends giving `[material.snow]` `albedo = 0.45, 0.45, 0.47`. Once
that lands, the bake picks it up with no code change. The snow clamp then becomes a no-op.

## References

The research-light agent gathered these on 2026-12-17. Sources 1–3 are the links the bake track already cited above.
Sources 4–8 are new. Nothing below changed code or config.

1. **Epic Games, "Volumetric Lightmaps in Unreal Engine".**
   https://dev.epicgames.com/documentation/unreal-engine/volumetric-lightmaps-in-unreal-engine?lang=en-US. Probe
   grids interpolate across thin walls and leak light unless visibility is handled. Denser probes cost memory. The
   bake track used this for the probe row of the storage table. Confidence: high. It is the vendor's own documentation.
2. **CIBSE copy of EN 12464-1:2011, "Light and lighting – Lighting of work places", §4.2 (p. 24).**
   https://www.cibse.org/media/mxymm5no/en12464-2011.pdf#page=24. It gives useful reflectance ranges for interiors:
   ceilings 0.7–0.9 and major objects 0.2–0.7. As far as I recall, the same section also gives walls 0.5–0.8 and
   floors 0.2–0.4. Confidence: medium. The bake track's citation was kept. This session could not extract the PDF
   text, so the wall and floor figures come from memory of the standard. These are design recommendations, not
   measurements.
3. **NSIDC, "Ask a Scientist" answer on changing snow cover.** https://nsidc.org/learn/ask-scientist/snow-cover-changing.
   As the bake track cited it, clean, freshly fallen snow reflects up to about 90 % of sunlight. Confidence: medium.
   This session did not re-open the page. The figure agrees with source 6's 85 % for fresh snow.
4. **Kavan, Bargteil and Sloan, "Least Squares Vertex Baking", EGSR 2011 (Computer Graphics Forum 30(4)).**
   https://users.cs.utah.edu/~ladislav/kavan11least/kavan11least.html. Vertex baking (AO, PRT) needs far less memory
   than textures and is cheap to reconstruct, and it was used in a shipped production lighting tool. However, point
   sampling at the vertices, or averaging triangle samples, gives a worse fit than continuous least squares. A
   regularizer reduces gradient discontinuities and Mach banding. Confidence: high (project page).
5. **Unity, "Troubleshoot light leaks" (Adaptive Probe Volumes, Unity 6 manual).**
   https://docs.unity.com/en-us/engine/current/manual/lighting-overview/lighting/probevolumes/fixissues/troubleshoot-light-leaks.
   Probes on a regular grid ignore walls, so a surface can sample a probe it cannot see on the other side. The
   fixes are walls about as thick as the probe spacing, normal and view bias, leak reduction, interior and exterior
   rendering layers, and invalidating probes. The manual says these do not fix every leak. Confidence: high.
6. **Engineering ToolBox, "Light – Material Reflecting Factors".**
   https://www.engineeringtoolbox.com/light-material-reflecting-factor-d_1842.html. White paint 75–85 %, white paper
   70–80 %, light-yellow paint 60–70 %, light-green paint 45–55 %, light plaster 40–45 %, light polished oak 25–35 %,
   fresh snow 85 %, old snow 45 %. Confidence: medium. It is a compiled handbook table with no stated measurement
   method.
7. **DIALux support, "Reflection".** https://evo.support-en.dial.de/support/solutions/articles/9000078322-reflection-.
   Plaster 70–80 %, light wood 30–60 %, dark wood 10–15 %. Confidence: medium. It is the lighting-design tool's
   reference table, and its plaster value disagrees with source 6.
8. **J. Alstan Jakubiec, "Data-Driven Selection of Typical Opaque Material Reflectances for Lighting Simulation", LEUKOS 2022.**
   https://doi.org/10.1080/15502724.2022.2100788 (data: https://doi.org/10.5683/SP2/76Q6JY). It reports 1,288
   spectrophotometer measurements grouped by object, material and colour. Its point is that default reflectances in
   simulation standards vary and are not based on measured data. Confidence: high for the claim. I only read the
   abstract, not the per-surface medians. Those are the next thing to pull for the wallpaper question.

No measured table gave a figure for wallpaper. Light paint and white paper are the nearest proxies.

### Checked against the build

The albedos are the linear values in `data/scene.cfg` `[interior]` and `[material.*]`. They are compared as Rec.709
luminance, 0.2126R + 0.7152G + 0.0722B, against the photopic reflectances above.

- **Ceiling and doors (0.73), match:** inside plaster at 70–80 % (7), at the low end of the EN ceiling range of 0.7–0.9
  (2), and just under white paint at 75–85 % (6). This suits aged whitewash.
- **Default plaster tint (0.60), sources disagree:** it lies between light plaster at 40–45 % (6) and plaster at
  70–80 % (7). Neither source rules it out.
- **Wallpaper: kitchen 0.56, living 0.42. Plausible, with one soft mismatch.** The kitchen matches light-yellow and
  light-green paint (6). The living room sits below the EN wall recommendation of 0.5–0.8 (2), which is a design
  target, not a measurement, and inside light-green paint at 45–55 % (6). Also, the "0.34–0.52 wallpaper channels"
  in the storage section describes only the living room. The kitchen wallpaper channels run 0.45–0.58.
- **Floors (kitchen 0.21, living 0.24, default 0.26), match:** inside light wood at 30–60 % or just under it, above
  dark wood at 10–15 % (7), and just below light polished oak at 25–35 % (6). That fits a medium lacquered parquet,
  and the values are inside the EN floor range of 0.2–0.4 (2).
- **Dark furniture (`stenka` 0.10, sofa 0.19), match:** dark wood at 10–15 % (7). Both are inside the EN range for
  major objects, 0.2–0.7, or at its edge (2).
- **Snow clamp (0.79), match:** below fresh snow at 85 % (6) and the 90 % upper bound (3), and well above old snow at
  45 %. A rough check: the clamp suits fresh snow but is high for trampled courtyard snow.
- **Global clamp of 0.9 in `Diffuse`, match:** no measured white in sources 3, 6 or 7 goes above it.
- **Storage choice, match with a known limit (4).** The bake point-samples irradiance at each selected vertex, which
  is the simple method that source 4 shows fits worse than least squares. The report already admits smearing
  on large triangles. A least-squares solve over the same samples would be the published upgrade.
- **Light leaking, match for walls (1, 5).** The probe leak comes from interpolating across a wall from a probe the
  surface cannot see. Here each sample sits on its own wall face, 3 mm off the surface (`kBias`), and is traced
  against the real 80 mm partition. That removes the cause rather than biasing around it. Not checked: whether
  floor and ceiling triangles are split where a partition meets them. A floor vertex under a wall could still
  interpolate one room's light into the next along the skirting line.

## Ingenuity

- **Reuse:** `MeanMaterialAlbedo` is the one answer to "what colour is material M on average". The light bake bounces it, `tools/albedotest` checks the rendered texture × tint against it, and the physics sandbox can read the same value for dust and debris. `MeshRayCaster` already lets the AO bake and the light bake share one BVH traversal.
- **Shortcut:** the bounce uses each material's mean albedo, not the texture under the ray hit. That is right in the mean, but it breaks where a scan has large-scale colour patches, such as a rust streak on a concrete wall, which would tint its bounce locally. Per-vertex samples also smear steep gradients on large exterior triangles.
- **How did they:** `baketest` `TestMaterialAlbedo` proves a material with `albedo = 0.25` and tint 2.0 bounces byte-identical packed bytes to a 0.25 per-vertex override (mutation: 2 failures). Concrete bounce fell from 0.90 to 0.36, and `street_porch` indirect fell 13.5 %. Bake time was 2.096 s before and 2.100 s after, at 12.54 MB both times.

## Every hardware thread (2026-12-22, claude-2, branch `engine/bake-threads`)

The bake ran on half the hardware threads, at most 12, with no reason recorded; the ambient occlusion bake beside it uses all
of them. It now does too. Each row depends on its own vertex only, so the thread count cannot change the result.
Three alternating starts each on an i7-14700F (28 threads), entrance_approach: the bake 3.73 / 3.57 / 3.48 s to
2.65 / 2.52 / 2.59 s (median -1.0 s), BuildScene 8.89 / 9.76 / 9.59 s to 8.65 / 8.77 / 8.80 s (median -0.8 s). All six pictures
have the same hash. The instrumented profile of BuildScene (begun by codex) showed it was the largest single step.

## Sooty smudges on the living-room walls (2026-12-22, claude-1, branch `shading/walk-interior`)

Found on the Milestone 2 walk (`interior_living_stenka`): black, blotchy patches in the corner and beside the wall unit.
Direct light, indirect light and albedo rendered apart put them in this bake, not in the lamp's shadow. Two causes:

- **Buried vertices.** The wall's 25 cm grid runs on behind the furniture and into the next wall. A vertex in there has no light,
  and interpolation carried its 0 one cell out onto the visible wall. Its rays give it away: 92 to 100 % meet a back face
  first, against 0 % on the open wall. An indoor vertex with more than a quarter of such rays now takes the mean of the exposed
  vertices of its own surface it shares a triangle with (two rings, `FillBuried`).
  A strip whose every edge is buried (wall between a door frame and the corner) takes the light at the middle of its triangles.
- **Noise.** With that fixed a soft mottle was left. A 2048-ray bake of the same room (69 s) has none, so it was the 96 rays: one
  unlucky vertex is a smudge as wide as a hand. Indoor vertices of triangles over 0.01 m2 (about 7,000 of 271,000) now get
  `[bake] wide_rays = 512`. Mean difference from the 2048-ray picture, 16-pixel blocks of `interior_living_stenka`, in 8-bit
  steps: 3.31 before, 0.95 at 256 rays, 0.61 at 512, 0.45 at 1024.

`baketest` `TestWalls` holds all three: a cupboard pushed 2 cm into a wall, a strip between two posts, and the error against a
4096-ray bake (9.3 % to 1.5 %). Taking out the fill, the strip step or the extra rays fails its own check.
Cost, four alternating starts on 28 threads: the bake 2.54 / 2.54 / 2.57 / 2.57 s to 3.01 / 3.04 / 3.07 / 3.10 s (+0.5 s). GPU: within noise.
Not solved: the bake still has one bounce only, so a corner that sees no lamp-lit surface (left of the sofa, by the floor) is
darker than a real one; the 2048-ray picture shows the same patch.
