# Shading track report

Owner: shading. Files: `shaders/**` only. All HLSL is original. The design ideas come from
`../study/REPORT.md` (Time Machine, Dancing Ogre, Last Chance Gas, Human Head and the "three
mechanisms" section). I did not open `decomp/` or `files/`.

## Files

| File | Stages | Contents |
|---|---|---|
| `shaders/common.hlsli` | – | `g` (b0 FrameConstants), `dc` (b1 DrawConstants), samplers s0/s1/s2, fullscreen-triangle helper, view-ray reconstruction from `invViewProj` |
| `shaders/noise.hlsli` | – | integer hash, per-pixel IGN-style noise, value noise 1D/2D, fbm, cheap cellular distance |
| `shaders/sky_fog.hlsli` | – | equirect sky lookup (the contract convention), dusk grade, analytic exponential height fog, closed-form point-light in-scattering, `ApplyFog` |
| `shaders/lighting.hlsli` | – | GGX + Lambert, rotated-Poisson PCF sun shadow with receiver-plane depth bias, point lights, sky ambient (diffuse + specular, env-BRDF fit, horizon and specular occlusion) |
| `shaders/weathering.hlsli` | – | reveal-threshold facade aging (a–f), generic concrete grime, painted frames, snow, wetness and puddles |
| `shaders/interior.hlsli` | – | wavy glass reflection, interior-mapped flats and stairwells, curtains, TV flicker |
| `shaders/scene.hlsl` | VSMain + PSMain | vertex pulling, material and texture fetch, dispatch by `kind`/material, fog |
| `shaders/shadow.hlsl` | VSMain only | `mul(float4(pos,1), sunViewProj)`. The file never contains the pixel-entry name. |
| `shaders/sky.hlsl` | VSMain + PSMain | fullscreen triangle at z = w, sky, faint sun glow through the overcast, the same fog and lamp glow |
| `shaders/post.hlsl` | VSMain + PSMain | exposure, single-pass glare, filmic tonemap, cold grade, vignette, grain, sRGB encode |

## Techniques and the study lessons behind them

### Lighting (scene.hlsl through lighting.hlsli)
- **Unit convention:** `sunColor` and `light.color*intensity/d²` are treated as π-premultiplied irradiance, so a white Lambert surface facing the light reflects that radiance. The GGX term is scaled by π to match. Sky texels are radiance × `skyIntensity`. Output is linear HDR before exposure.
- **BRDF:** GGX D, an approximation of height-correlated Smith visibility, and Schlick Fresnel. The Lambert term is weighted by (1−F). Point-light highlights widen alpha by `LIGHT_SOURCE_RADIUS/(2d)` so lamps reflect as small discs, not pin-pricks.
- **Sun shadow (Last Chance Gas lesson: a wide filtered window reads as a broad light):** 16 Poisson-disc taps (precomputed by dart throwing) with `SampleCmpLevelZero`. The disc has a radius of `g.sunShadowSoftness` texels and is rotated per pixel by interleaved-gradient noise. Three biases fight acne:
  - a normal offset in shadow texels, scaled up on grazing receivers (texel size is derived from the ortho projection's x scale);
  - a receiver-plane depth gradient from `ddx`/`ddy` of the shadow coordinate, clamped per tap;
  - a small constant bias.

  Shadow coordinates are computed in uniform control flow at the top of the pixel shader. Outside the map the surface is lit, and the result fades near the map border.
- **Ambient (Dancing Ogre lesson: the baked per-vertex visibility scales ambient):**
  - Diffuse is the sky at mip `levels−5` toward N, blended to `groundColor` for the lower hemisphere.
  - Specular is the sky at a mip of `sqrt(rough)·(levels−4)` in the reflection direction, with an analytic split-sum env-BRDF fit, horizon occlusion and a gentle "urban horizon" damping, because near-horizontal reflections mostly see other buildings.
  - Occlusion is `Vertex.ao × arm.r`. Specular occlusion is derived from it as a function of NoV and roughness.
- **Point lights:** inverse square with a smooth `(1−(d²/r²)²)²` range window. `flickerChannel ≥ 0` multiplies by `g.flicker[ch]`.

### Weathering (Time Machine lesson: one clock against per-location reveal thresholds)
Every effect builds a threshold map from noise plus panel structure, then reveals with `smoothstep(thr, thr+w, g.age)`. Raising age therefore grows stains in correlated patches, and lowering it reverses them.
- **(a) Damp seams:** a band along panel edges, about 0.20 m wide at the bottom of the vertical joints, narrowing upward, 0.30 m along the bottom edge and 0.07 m along the top. The threshold rises with normalized edge distance plus fbm, so seams darken from the joint outward. It also lowers roughness slightly.
- **(b) Streaks below windows:**
  - Gaussian streaks hang under both lower window corners and widen as they fall. Sill run-off is a thinner, broken sheet under the whole sill.
  - Streak length per column (0.45–2.4 m) comes from noise, with vertically stretched fine noise for texture.
  - The streak from the window of the panel above continues into the top of each panel, assuming the same opening in the same column.
  - Corner streaks lean rust-brown and sill run-off leans grey dirt. Rust reveals later than dirt.
- **(c) Parapet runoff:** a dark band right under the coping plus columns of grime that reach 1–5.5 m down the top floors (see contract request 1).
- **(d) Rising damp:** a noisy tide line whose height grows with age, a faint salt line at its top, and splash speckles in the lowest 0.45 m (uses `extra.x`).
- **(e) Spalling:** blotchy fbm patches restricted to a band about 0.24 m from panel edges, opening as age rises. They show darker exposed aggregate (pebble noise), a hint of rebar rust in the deepest part, and roughness 1. The normal is bumped from finite differences of the patch mask (a recessed rim) and the pebbles.
- **(f) Loggias:** darker by `LOGGIA_DARKEN`, with extra grime noise.
- **Precast panels:** each panel gets its own texture crop (a per-seed uv offset) and a ±7% batch tint, plus a large-scale tonal drift, so the 1.59 m scan does not tile visibly and the slabs read as separately cast.
- **Generic grime:** non-facade concrete gets mild vertical streaks, blotches and ground damp.
- **Frames:** painted wood with the tint chosen by seed: faded white 50%, brown 32%, bare grey wood 18%. The scan's luminance is used only as wood grain. Peeling to bare wood is fbm against age.
- **Snow:** applies where the geometric normal faces up. Coverage is fbm, plus extra in corners (1−ao), plus a per-material bias (cleared asphalt −0.32, roof +0.22, verge +0.14). It never lands on `VF_NO_SNOW`, glass or emissive surfaces. The snow is old and grey-brown, rough, with a darker slushy rim, its own soft lumps, and no sparkle.
- **Wetness:** porous darkening and reduced roughness, stronger on up-facing surfaces. On asphalt and dirt, puddles appear where large-scale fbm plus texture cavity (1−arm.r) passes a threshold opened by `wetness`. Puddles are dark, roughness 0.025, F0 0.02 and flat, with a faint ripple, so they mirror the sky and the street lamps. A damp ring surrounds each puddle.
- **Sealant:** dark, with roughness pulled toward 0.12 by wetness.

### Glass and interior mapping (interior.hlsli)
- **Glass:**
  - *Superseded:* old drawn glass had a low-frequency waviness, stronger vertically, that perturbed the reflection normal and the interior ray. The owner disliked the wobble, and `interior.hlsli` now uses flat glass ("Flat glass" comment). See References (techniques).
  - Reflection goes through the same `ShadeLit` with a black dielectric surface, so it carries the Fresnel sky reflection, the sun and lamp highlights, and horizon and specular occlusion.
  - Output is `reflection + (1−F)·transmission·interior + faint dust`, written as opaque.
- **Room box:** about 3.2 × 2.7 × 4.5 m, jittered per seed, in the T/B/−N frame. It is centred on the window, and its floor sits `SILL_HEIGHT` 0.85 m below `windowRect.y`. Without a window rect it falls back to a uv grid. Each face has its own content:
  - Back wall: a door or a dark wall unit.
  - Side walls: faded wallpaper in one of four styles (stripes, lozenges, cellular sprigs, plain distemper) and five faded palettes, with a skirting board. 45% of flats also have a red Soviet wall carpet with border and medallion.
  - Floor: brown linoleum with a plank print.
  - Ceiling: off-white.

  Corners get fake ambient occlusion.
- **Lit flats** (`VF_GLASS_LIT`, or `VF_HERO` × `heroWindowOn`, which fades): a 2700K ceiling lamp with a downward shade, inverse-square light plus bounce, and a visible glowing shade (`LAMP_CORE`).
- **Dark flats:** only sky leak that falls off with depth. 12% have a TV: blue light driven by `g.flicker.z` and the flat's own noise, with the screen visible on the back wall.
- **Stairwell glass:** a landing with oil-paint lower walls (green or blue) under whitewash and a dark dividing line, the next flight and its handrail rising across the back wall, a tiled floor, and a visible fluorescent tube. Everything is scaled by `g.flicker.x`.
- **Curtains** (`VF_CURTAIN`): a plane 0.10 m behind the glass with sine folds.
  - Colour by seed: beige, faded maroon, mustard or faded green, drawn partly from both sides with a swaying edge. Otherwise net lace (white), covering the whole window with cellular holes.
  - Curtains are lit from behind by the room lamp, so a lit window glows through them, and faintly from the front by the sky.

### Emissive
`emissive × flicker` of the nearest point light within 2.5 m (its `flickerChannel`), or steady when no light is that close. This keeps lamp heads and tubes in step with their lights. The surface is also lit normally.

### Fog (sky_fog.hlsli, used by scene and sky)
- **Height fog:** density `fogDensity·exp(−fogHeightFalloff·y)`. The optical depth along a segment uses the closed form `ρ(a.y)·L·(1−e^{−k})/k` with `k = falloff·Δy`, falling back to a series for small k.
- **Fog colour:** `g.fogColor` tinted 35% toward the hue of the blurred horizon sky, plus a weak forward lobe toward the low sun.
- **Lamp halos:** each point light adds single scattering along the view ray, restricted to the light's range sphere. The integral of 1/(h²+(s−s0)²) is `(atan((a1−s0)/h) − atan((a0−s0)/h))/h`. It uses the local density at the light's height (floored by `FOG_LIGHT_MIN_DENS`), isotropic phase, camera-to-light transmittance and flicker. This draws halos around street lamps and lit entrances. It costs two atans per light per pixel.
- **Sky pass:** the sky ray uses the same fog over `SKY_FAR` = 1500 m. Rays near the horizon become pure fog colour, so the buildings melt into the sky.

### Post (Human Head lesson: HDR, then bloom, then resolve and colour-correct)
- **Glare:** without extra passes, two golden-angle spirals of bright-pass taps: 12 taps over 1% of screen height and 28 over 5%, with a Gaussian weight, a soft-knee threshold and a static per-pixel rotation.
- **Tonemap:** a rational ACES-style filmic fit.
- **Grade:** saturation 0.8, shadows toward blue-teal and highlights slightly warm (luminance-preserving), and a small teal black lift for a foggy floor.
- **Finish:** vignette `g.vignette`, then sRGB encode, then triangular grain `g.grainStrength` (strongest in the mids, re-seeded each `frameIndex`).

## Tunable constants (top of each file)
- `sky_fog.hlsli`: `DUSK_TINT`, `ZENITH_DARKEN`, `FOG_SKY_HUE`, `FOG_SUN_LOBE`, `FOG_LIGHT_SCATTER` (3.0), `FOG_LIGHT_MIN_DENS`, `SKY_FAR`.
- `lighting.hlsli`: `SHADOW_NORMAL_OFFSET`, `SHADOW_CONST_BIAS`, `SHADOW_MAX_SLOPE_CORR`, `LIGHT_SOURCE_RADIUS`, `URBAN_HORIZON_OCCL`.
- `weathering.hlsli`: `SEAM_DAMP_DARKEN`, `STREAK_STRENGTH`, `RUNOFF_STRENGTH`, `RUNOFF_REACH`, `RISING_DAMP_DARKEN`, `SPALL_DARKEN`, `LOGGIA_DARKEN`, `ROOF_Y_MAIN`/`ROOF_Y_FAR`/`FAR_BLOCK_SPLIT_Z`, `SNOW_DIRT`, `PUDDLE_COVER`.
- `interior.hlsli`: `ROOM_W/H/D`, `SILL_HEIGHT`, `ROOM_LAMP_I` (4.2), `LAMP_2700K`, `LAMP_CORE`, `UNLIT_LEAK`, `TV_CHANCE`, `TV_I`, `STAIR_TUBE_I`, `STAIR_TUBE_COL`, `GLASS_WAVE`, `GLASS_TRANSMIT`, `CURTAIN_Z`.
- `sky.hlsl`: `SKY_MIP`, `SUN_GLOW`, `SUN_GLOW_POW`.
- `post.hlsl`: `BLOOM_*`, `TONEMAP_SCALE`, `SATURATION` (0.8), `SHADOW_TINT`, `HIGHLIGHT_TINT`, `BLACK_LIFT`.

## Compile results
DXC 10.0.26100.0 with exactly the CMake flags (`-nologo -T vs_6_6|ps_6_6 -E VSMain|PSMain -HV 2021 -O3 -Zpr -I src/shared -I shaders`). All seven stages compile with **0 errors and 0 warnings**. Outputs are in `build-shading/`:
`scene.vs/ps`, `shadow.vs`, `sky.vs/ps`, `post.vs/ps` `.cso`.

**Not run in the engine:** `build-engine\stalwart.exe` did not exist while I worked. The shaders follow the engine sources I read without editing them:
- The engine's sky pipeline uses LESS_EQUAL with no depth write, which matches depth 1.0 from z = w.
- The sun projection is orthographic (`FitSunViewProj`), which the normal-offset texel estimate assumes.
- The HDR target is R16G16B16A16_FLOAT.
- The director's flicker channels are x tube, y sodium, z TV and w 1.

## Known issues / risks
- **Calibration has not been checked by eye.** Exposure balance (lamp `ROOM_LAMP_I`, `LAMP_CORE`, `FOG_LIGHT_SCATTER`, bloom) was set by arithmetic: facade radiance ≈ 0.07–0.2, lit room walls ≈ 0.6–1.5, exposure 1.6. Expect a tuning pass once real frames exist.
- **Glare speckle:** the glare uses sparse taps with a static per-pixel rotation. There is no temporal smoothing, so very small bright sources can show a faint speckled halo. Grain mostly hides it.
- **Roof height for parapet runoff** is hard-coded from `scene.cfg` (26.4 m main, 34.8 m far, split at z = 47.5). If the geometry track's roof heights differ, the runoff band will be off.
- **Streak continuation** from the panel above assumes the same `windowRect` in the same panel column.
- **Point lights cast no shadows,** so a light inside the building can light ground outside it if its range crosses the wall. Lights on the facade are fine.
- **Interior rooms** are independent per window: adjacent windows of one flat show different rooms. The room floor assumes a 0.85 m sill.
- **Glass without `windowRect`** falls back to a 3.2 m × 2.8 m uv grid for room placement.
- **Cost:** the point-light loop runs up to three times per pixel (lighting, fog glow, and the nearest-light search for emissive pixels only). That is fine for tens of lights. For hundreds it would need clustering.

## Contract requests
1. **Roof height per vertex.** A "metres below the roof" or roof-height attribute for facade vertices would replace the hard-coded `ROOF_Y_*` heuristic used by parapet runoff. Options: reuse a spare `DrawConstants` field if blocks are drawn separately, or add a float to `Vertex`.
2. **Optional:** a per-window "flat id" in `Vertex.seed` (the same for all panes of one flat) so neighbouring panes show one consistent room. The current per-window seed works.
3. **For the geometry track (no contract change):**
   - Set `panelPos`, `panelSize` and `windowRect` on glass vertices too, so the room aligns with the opening.
   - Set `extra.x` on facade vertices, for rising damp.
   - Give `T`/`B` the same orientation the facade uses, so glass `+B` is up and `−N` points into the room.

4. **scene.hlsl (specular / coordinator):** move the `ShadeBark(pin, s, V)` call from the top of `MaterialSpecular`
   (weathering.hlsli) to a line beside `ShadeFrame` in `scene.hlsl` once the fix agent is done there. Behaviour is
   identical; it only puts the call where the other material shaders are dispatched.
5. **Bake track (`light_bake.cpp` line ~143):** read `albedo` when a material has it, else `tint`. Derived tints are
   above 1 for textured materials (panel 1.50, 1.65, 2.31), and the bake clamps them to 0.9, so concrete now bounces
   0.9 instead of its real 0.39 (before this pass it bounced 0.66 against a real 0.16: still wrong, now less so).
6. **Scenery track (`scenery_trees.cpp`):** tell the shader each tree's species and each branch's radius, e.g. species
   in `seed` (birch below 0.5) and radius in `extra.x`. Then `ShadeBark` can give birch 0.40 and linden about 0.15,
   and dark red-brown birch twigs; today every tree uses the 0.30 compromise and fine twigs pick up the trunk pattern.
7. **Engine track (optional, stronger):** derive the tint at load time instead of in the data: after the asset loader
   builds the diffuse mips (box-filtered in linear light), the 1 x 1 mip is the scan's mean, so
   `tint = albedo / mip[last]` in `ParseMaterials` would make `tint` unnecessary in the file. `albedotest` keeps
   working either way.
8. **Coordinator:** add `tools/albedotest.cpp` and `test.albedotest` to the shading track in `docs/tracks.json`.

## Albedo pass (2026-12-17): materials brought into their measured range

Owner-approved ("Yes, queue it"). Task note `handoff/live/TASK-shading.md`; evidence in `review/shading/albedo/`.

**Mechanism: the config states what a material is; the tint is derived from the scan.** Each corrected
`[material.*]` in `data/scene.cfg` now carries `albedo = r, g, b` (the measured dry linear base colour) and
`albedo_range = lo, hi` (the cited luminance range, source in the comment above it). For a textured material
`tint = albedo / mean(diffuse scan)` per channel, in linear light. The per-channel division is what neutralises
the warm `concrete_wall_008` scan (its mean is (0.268, 0.237, 0.160), blue/red 0.60): the slab keeps the scan's
pores, formwork marks and variation, but its average is the grey that was asked for. `tools/albedotest.cpp`
(registered as `[test.albedotest]`) decodes every diffuse PNG through WIC (sRGB to linear, all 4.2 M pixels) and
fails if a declared albedo leaves its range or the sRGB 50-240 band, or if `mean x tint` drifts more than 2 % from
`albedo`. So a texture swap, a re-exported scan or a hand-edited tint can no longer change the scene's brightness
silently; the failure prints the tint to use. Checked by planting a swap (panel `tex = 1` to `0`): it fails with
"18.2 % off its albedo" and prints `tint = 1.265, 1.582, 2.060`. Its WIC means agree with the earlier stdlib
`review/shading/albedo/texmeans.py` (every 16th pixel) to 4 digits.

| Material | Before: lum (b/r) | After: lum (b/r) | Cited range | Source |
|---|---|---|---|---|
| panel | 0.159 (0.62) | **0.391** (0.92) | 0.35-0.55 | EPA 2012; Lagarde; Physically Based |
| concrete | 0.135 (0.62) | **0.361** (0.92) | 0.35-0.55 | same |
| paving | 0.119 (0.59) | **0.295** (0.93) | 0.20-0.40 | EPA 2012 (concrete pavement, darkened by traffic soiling) |
| asphalt | 0.085 (0.89) | **0.152** (0.94) | 0.12-0.20 | Lagarde (worn 0.12), EPA (aged 0.15-0.20) |
| roof (bitumen) | 0.021 (0.92) | **0.083** (0.94) | 0.04-0.12 | Lagarde (charcoal / fresh asphalt 0.04, worn 0.12) |
| dirt | 0.034 (0.64) | **0.147** (0.73) | 0.10-0.20 | Lagarde (bare soil 0.17) |
| bark | 0.034 (0.45), concrete scan | **0.301** (0.90), procedural | 0.22-0.55 | Juola et al. 2020 (silver birch) |

These are dry values before weathering, wetness, snow and the per-slab batch tint, which darken further on average,
as the real surfaces are. `review/shading/albedo/materials_before.json` holds the old numbers.

**Bark has its own pattern, not the concrete scan.** The repo has no bark scan and nothing was downloaded, so
`[material.bark]` is untextured (`tex = -1`) and `ShadeBark` in `shaders/weathering.hlsli` draws silver-birch bark
on the flat measured albedo: thin dark lenticel dashes across the stem (one chance in two per 6 x 2.2 cm cell,
4 mm tall) and ragged dark branch scars (22 x 30 cm cells). Both layers have a known mean (lenticels 0.9595 in
closed form; scars 0.9683 by a 600k-sample Monte Carlo of the shader's own formula, which also reproduces the
lenticel constant to 0.9595), the pattern is divided by it, and each layer fades to its mean once its feature is
under a pixel. So close up the stem is patterned and from any distance it averages exactly the configured albedo.
`ShadeBark` is called from the top of `MaterialSpecular` (same file) because `scene.hlsl` is not this track's file
and the fix agent was editing it; its proper home is a line beside `ShadeFrame` (contract request 4).
Close-ups: `review/shading/albedo/bark_close_{before,after}.png`, `bark_mid_{before,after}.png`.

**Captures.** 19 Milestone 1 captures (Director shots 0-4 at the HANDOFF times plus the 14 named views,
1600 x 900, warm-up 5) by `review/shading/albedo/capture.py`, each folder rendered by a frozen snapshot:
- `before/`: `snap_before/` (build-shading exe and shaders of 13:46, original data);
- `after_data_only/`: the same exe and shaders with the new data, which isolates the config change;
- `after/`: `snap_after/` (current build, with `ShadeBark`).
Contact sheet `review/shading/albedo/contact_sheet.png` (columns before | data only | after, rows in capture
order) and `contact_sheet.html` (labelled); per-view mean display luminance and clipped share in `stats.json`.
The `after` exe also carries other tracks' concurrent work: in `street_porch` the entrance canopy bulb is gone
in `after` but present in `after_data_only`, so that change is not from this pass (reported to the coordinator).

**Exposure, bloom and fog against the brighter albedo (not changed: post track).**
- *Exposure:* exterior views gained 10-45 % mean display luminance (shot 2 59.8 to 86.8, `hero_closeup` 81.8 to
  109.3, `qa_gothic_facade_halo` 68.9 to 88.4). The block now reads as pale grey concrete under the overcast dusk,
  which is right for the material but lighter than the "gothic winter evening" mood. Interiors are unchanged (none of
  these materials is indoors). Suggestion for the post track: about -0.3 to -0.5 EV on exterior exposure, or let the
  exposure meter the facade, if the owner wants the darker mood back; the albedo should stay where it is.
- *Blow-out:* nothing clips newly in 18 of 19 views (clipped share unchanged). The one exception is the concrete
  right under the `entrance_2` canopy lamp in `street_porch`: clipped 0.12 % to 0.47 %, near-white 1.1 % to 2.3 %
  (data-only capture), because the lamp is about a metre from a 0.37 surface. That is the lamp's intensity or the
  tonemap shoulder, not the albedo; I left it for the post track. The chandelier view clips 9.9 % before and after
  (indoors, unchanged).
- *Bloom:* the glare threshold sees brighter lamp-lit concrete, but no new bloom halo appears around lamp pools in the
  `qa_gothic_streetlamp` and `street_porch` captures.
- *Fog:* fog in-scattering is additive and unchanged while the surface term roughly doubles, so lamp halos and the
  far block stand out a little less against the facade than before (`qa_gothic_facade_halo`, shot 0). Still readable;
  if the post or fog track wants the old halo-to-wall contrast, that is an exposure or `FOG_LIGHT_SCATTER` decision.

**Street snow banks (recommendation for the street track; not edited).** `[material.snow]` tint 0.80, 0.82, 0.86 is
fresh snow. On screen it hardly matters, because `ShadeSnowKind` (street_mat.hlsli) replaces the bank colour with
its own clean-to-grit blend (0.60 to 0.26, mostly about 0.45). But the light bake reads the tint as the bounce
albedo (`light_bake.cpp`, clamped to 0.76-0.82 for snow), so banks bounce fresh-snow light. Recommended:
`tint = 0.45, 0.45, 0.47`, plus `albedo = 0.45, 0.45, 0.47` and `albedo_range = 0.20, 0.65` so `albedotest` covers
it (Hall & Martinec 1985 via Wikipedia: dirty 0.2, melting 0.4; the scene's own old snow is 0.27-0.65).

**GPU timing** (RTX 5070, 1600 x 900, `tools/review/perf.py`, 5 runs x 60 warm-up frames, median; JSON in
`review/shading/albedo/perf_*.json` and `perf2_*.json`). The data change costs nothing, as expected for constants:
`snap_before` vs `snap_mix` (same exe and shaders, new data) scene pass 1.928 / 1.904 ms (shot 0), 2.532 / 2.505
(street_overview), 1.074 / 1.107 (qa_hero_from_ground), 2.101 / 2.088 (chandelier): all within run-to-run noise.
`ShadeBark` against the same source compiled without it (`snap_nobark`, interleaved twice): shot 0 scene
1.935 / 1.978 and 1.947 / 2.010 ms, so about +0.05 ms where trees fill the frame; hero_closeup and street_overview
show no difference. Other agents' GPU work produced 6-9 ms outliers in some runs (one 6.3 ms hero_closeup median in
the first pass); those runs were repeated and are not used.

### Restart point (albedo pass)
Done; nothing half-finished. To reproduce: `cmd //c "tools\\build.cmd build-shading"`, `python -I tools/run_tests.py
build-shading` (17/17), `build-shading\albedotest.exe --suggest` (prints the derived tints). The snapshots in
`review/shading/albedo/snap_{before,mix,nobark,after}/` hold `bin/` (exe + shaders) and `data/`; their `assets`
links were removed for safety. To render with one again, recreate the link first:
`cmd /c mklink /J review\shading\albedo\snap_after\assets assets`, then
`python -I review/shading/albedo/capture.py --exe review/shading/albedo/snap_after/bin/stalwart.exe --out <dir>`,
and remove the link afterwards with `cmd /c rmdir` (never `rm -rf`, which follows a junction into the real assets).
Open items are contract requests 4-8 and the snow-bank recommendation for the street track.

## Snow redo (2026-12-19, claude-3, branch `shading/snow` on `street/snow-mound`)

The owner rejected phase A (e1d77b6: icosahedron clods, rectangular chips, drawn grit lines). This redo builds shape and
surface together. Only the Mound heightfield and its plough section are kept (`street/snow-mound`, street report §11).

**References (what each changed):**
- S-W1 to S-W8 as cited in the street report §11. In this pass: S-W1 and S-W3 for the section and the road-side greyness,
  S-W4 for the spray that falls off with distance from the road, and S-W6 for dirt that concentrates where snow ablates.
  From S-W6, grit now settles in the scan's own hollows instead of drawn lines.
- Wikipedia, "Albedo" (https://en.wikipedia.org/wiki/Albedo): snow is "as high as 0.9 for freshly fallen snow, to about
  0.4 for melting snow, and as low as 0.2 for dirty snow"; its table gives fresh snow 0.80 (Markvart; Perovich). This set
  the targets in `snow.hlsli`: ledge 0.72 (newer and cleaner), bank top 0.58 with a soot film of 5-25 % (mean about 0.5,
  two to three weeks old), worked road side 0.46, grit and slush 0.22. NSIDC's pages give no numbers. ScienceDirect
  answered 403.
- Poly Haven scans via api.polyhaven.com: snow_02 is fresh powder with sparse specks (texset 4, the undisturbed back);
  snow_03 is trampled and clumped with mud showing (texset 5, the worked face and the slush, at half contrast);
  asphalt_snow is a patchy dusting (texset 6). All three are 2 m tiles. The measured linear means are 0.3796, 0.3575 and
  0.2042, checked by `snowtest` against the files.
- Gustavson, "Simplex noise demystified" (2005): the coverage noise is 2D simplex on rotated lattices, so no edge
  direction is preferred (the blocky canopy patches came from axis-aligned value noise).

**What changed:**
- `shaders/snow.hlsli` (new) holds all snow shading; `weathering.hlsli` includes it, and `street_mat.hlsli`'s kind 0 body
  is gone.
  - **Banks:** snow_02 against snow_03 by HeightBlend, driven by the cut face, the road spray (`panelPos.x`) and noise.
    Grit is taken from the blended scan's low points, by spray and at the foot. A soot film by metre-scale noise,
    stronger on the top. Smooth shading everywhere except the lip, which lies on a grid line.
  - **Ground skirt:** `extra.y` carries a linear distance ramp from scenery. Slush (snow_03) is placed by HeightBlend
    against the ground's own height map (ARM.r on asphalt_02, which has no displacement map). A darker wet band
    (x0.62, rough 0.38) lies past it, with crumbs at snow_02's highest points.
  - **Ledges, canopy, ground cover:** simplex coverage plus AO, HeightBlend against the surface's height map, and thin
    cover turned into grey wet slush.
  - **Glints:** one facet per 2.5 mm cell from `TexHash`, at two pixel-footprint levels, in the coat layer. They are a
    pure function of world position, so a still camera gives the same frame every time and they twinkle only with
    view changes (two frames byte-identical, see Checked).
- `SnowWrap` (energy-conserving wrap, `max(0, NoL + w) / (1 + w)^2`) exists and is tested, but **it is not wired** (see
  contract request below).
- `tools/snowtest.cpp` (registered, CI) checks:
  - an edge-direction histogram of the coverage noise (largest 5-degree bin 1.07x, axis bins 0.98x). The axis
    value-noise mutation fails it;
  - skirt limits and monotonicity;
  - wrap energy (0.0000 % over);
  - glint area per footprint level (worst 0.46 %), determinism, sparsity;
  - the three scan means.

**Contract request (coordinator, `lighting.hlsli`/`scene.hlsl`):** a `Surface.wrap` term. LightBRDF's diffuse becomes
`SnowWrap(NoL, s.wrap)`, and the sun gate (`dot(Ngeo, sunDir) > 0`) relaxes by `wrap`. Snow sets `wrap = 0.25`, tinted
`(0.9, 0.95, 1.05)` on the shadow side. Without it the shadow side of a bank is as dark as concrete.

**Checked:**
- run_tests 22/22, streettest 107/107, layoutcheck pass.
- BuildScene +0.36 s vs main (median of 8 interleaved runs, 7.19 vs 6.83 s; budget +0.5).
- GPU: see `review/snow2/perfab.json` (budget +0.3 ms).
- Five render rounds (`review/snow2/*_r1..r5.png`). The sheet is `review/snow/sidebyside/index.html`.

**Giveaways that remain (nearest first):**
1. The cut face is a uniform dark blue-grey with blurred blotches, with no blade striations and no lighter packed snow.
2. The shadow side has no blue subsurface lift (wrap not wired).
3. snow_02's twig scribbles repeat as dark curls on the bank tops.
4. Grit is soft smudges, not distinct lumps, and there is no clod apron at the foot.
5. Ground and canopy cover breaks into large blotches with crisp outlines.
6. The bank back is still whiter and more even than weeks-old courtyard snow.
7. The gutter beside the bank has no slush in it.

**Task log:** 2026-12-19 claude-3 (shading): snow redo on `street/snow-mound` + `shading/snow`. Scans through
TexSetAlbedo/NormalMap/Arm/Height, `snow.hlsli`, `snowtest`, slush skirt, glints. 5 look rounds; giveaways listed above;
wrap needs the contract.

## Panel walls send-back, rounds 1-3 (2026-12-19, claude-3, taking over Codex's 6 commits)

Look gate passed in round 3 (claude-2, 3:38 PM CT). Sheets are in
`review/shading/sidebyside/panel-walls/claude-r1..r3/`: photo | render | main 69ef2e2, 8 views.

**Reference:** `review/shading/refphotos/ramenskoye_1-464.jpg` (Artyom Svetlov, CC BY 4.0,
https://commons.wikimedia.org/wiki/File:Ramenskoye_Mikhalevich_street_27_2024-12_1735656817.JPG). What it showed:
- the 1-464 face is a fine crushed-stone facing, beige-grey;
- each panel has its own tone;
- the joints are dirty, and there is dark runoff under the slabs and sills.

**Root cause of the polka dots:** set 8 (`preconcrete_wall_001`) is a scan of painted concrete. Its paint flakes were
the uniform pits, and they repeated on every panel. Set 8 now only calibrates the mean.

**What changed (`weathering.hlsli`):**
- **Face.** Set 9 `concrete_wall_006` is the cast skin, with its own pinholes and a few voids. Over it is a facing of
  asphalt_02 stones at 1.4 m (4-8 mm stones), luminance only, revealed by HeightBlend where the skin wore away: per
  panel, and more at the panel's foot. The facing is in the colour and in the normal, with the slopes added.
  - Each scan is divided by its own 1x1 mip, so the means are exact with no constants.
  - Both crops are offset per panel from its seed.
- **Tone.** A per-panel tone of 0.74-1.16 and a grey<->ochre shift, as constants after the fetch, so the patchwork
  is the same at every distance and mip level.
- **Soot film.** Not gated by the age reveal: 20-34 % by panel exposure, heavier toward the ground, plus a band
  below each horizontal joint, settling in the facing's hollows first.
- **Dirt and drips.** Dirt along the joints, and one drip per window whose place, width, length and strength come
  from the window's seed.
- **Porch metal.** The scan's paint is red oxide, so chroma cannot find rust. Rust is where the scan is dark AND the
  drip line, the fascia's lower edge or the post feet are exposed. Elsewhere the paint keeps main's blue/green.
- **Normals.** Every gradient-sampled scan normal goes through `TexSetNormalMapGrad` (texsets.hlsli, #66: the BC5 stereographic decode); the facade has no decode of its own.
- **Hook** (separate `[coordinator] hook` commit): the `[material.panel]` albedo target is 0.40/0.38/0.33.

**Measured:**
- GPU at 1600x900 against main 69ef2e2 (perfab, 3 interleaved runs, medians), all under the +0.3 ms budget:

  | View | Change (ms) |
  |---|---|
  | wall_2m | +0.105 |
  | wall_10m | +0.120 |
  | wall_30m | +0.103 |
  | street_overview | +0.022 |
  | entrance_approach | +0.066 |
  | wall_plinth | +0.044 |

  Data: `review/shading/sidebyside/panel-walls/timing-claude-r3-1600x900.json`.
- BuildScene: no geometry changes. geomtest gives 12.28-12.60 s vs main's 11.95-12.50 s (3 interleaved runs on a
  loaded machine); the difference is load.
- run_tests 23/23.

**Giveaways that remain (nearest first):**
1. At 30 m the face is lighter and greyer than the photo's sunlit grey-brown. Part of this is the photo's low sun
   against our overcast dusk.
2. The panel patchwork is subtle at 30 m.
3. One panel's crop shows set 9's single crack.
4. The window drips are soft-edged.
5. The rust on the porch post feet is not visible in the review frame.
6. Since the gate the scan normals decode through #66's BC5 path. wall_2m and wall_10m were re-rendered against round 3 (`claude-bc5/`).

**Task log:** 2026-12-19 claude-3 (shading): panel walls taken over from Codex (6 commits kept). Crushed-stone
facing from sets 9 + 3, per-panel tone, soot film with floor banding, joint dirt, seeded drips, porch rust from the
scan. Look gate passed in round 3 of 5. GPU at most +0.120 ms.

## Ingenuity

- **Reuse:** the `albedo` / `albedo_range` keys in `data/scene.cfg` are a measured, cited base colour per material that any system can read instead of a scan-relative tint: the light bake (`light_bake.cpp` reads `tint` as bounce albedo today, contract request 5), the coming physics sandbox (dust, debris colour), and `tools/albedotest` already reads them. One value, `g.age`, still drives all six weathering effects in `weathering.hlsli` through reveal thresholds, and the closed-form fog integral in `sky_fog.hlsli` serves both the scene and sky passes. In the wall follow-up, `PanelMap` carries sill and slab limits and `FacadeMetalSet` routes the same vertex data in the shader and in the focused CPU test. Snow (2026-12-19): the slush ring is one value, a linear distance ramp in the ground's `extra.y`. The shader shapes it per pixel, and the same HeightBlend against each surface's own height map serves banks, skirts, ledges and the canopy. Panel walls (claude-3): the road's asphalt scan is reused as the panels' crushed-stone facing (4-8 mm stones at 1.4 m, luminance only), and every scan calibrates itself from its own 1x1 mip, so no mean constant can drift when a scan is swapped. Windows (claude-3): one GOST 11214-86 section feeds the geometry (box, sashes, beads), the traced second pane in ShadeGlass (the 45 mm offset) and the real inner sash of every modelled room. The painted-wood scan gives the frame its colour, and its own chroma gives the peel mask and the crack mask. The painted-metal shader of the street track shades the new steel entrance doors. `review/windows/albedo_exact.py` measures any material over its own pixels, and the same peel_cdf.py pass that fits the peel's coverage curve also measures the crack mean. Ground snow (claude-3, 2026-12-21): one raster of the scene's own meshes from above serves the wind (heights for the Sx shelter index and the windward scour), the fall (canopies and crowns as cover) and the wear (the ground's own material says shovelled paving, ploughed asphalt or lawn), so no object registers itself. The baked depth feeds the ground's cover, its normal (the depth's slope), the plough bank's foot and the CPU (`SampleSnowGround`), and is a real depth in metres for footprints or POM later. The heating mains are also LayoutPaths. The cover itself is claude-1's `SnowDepthFromCauses` / `SnowCoverFromDepth`, so roof and ground agree by construction.
- **Shortcut:** avoided hand-tuning tints by eye per view, which breaks the moment a scan is swapped: the tint is now derived from the scan's measured linear mean and `albedotest` fails on any drift. Taken on purpose: one bark material for birch and linden alike (the shader cannot tell the species apart yet, contract request 6), a 60 degree field-of-view estimate for the bark's pixel footprint, and interior-mapped windows instead of geometry, which break at grazing angles up close. Unanchored noise streaks break where an opening has no ledge above it, and a stamped scan makes a second grid across the face. The new deposits run only below a physical source. Snow glints are a hashed facet per 2.5 mm cell, not a microfacet glint model. Where it breaks: under grazing light the sparkles are uniform in size, and the scan's own sparkle is not used. The wrap term is not wired, so a bank's shadow side is as dark as concrete. The facing is the road's stone used at a different scale, not a scan of a real 1-464 facing. Where it breaks: closer than about 0.5 m the stones keep asphalt's rounded, bitumen-dark shapes instead of crushed granite's angular chips. Windows: the second pane is traced analytically, not modelled, except in front of modelled rooms. Where it breaks: the traced inner sash is a flat-painted rectangle with no bead profile, so at grazing angles closer than about 1 m it lacks the beads' shadow lines. PVC uses only the low-frequency colour of a moulded-tank scan. Where it breaks: closer than about 0.3 m there is no extrusion striation at all, and the profile reads as smooth plastic. The glass reflects only the sky, not the block opposite, which is renderer-wide and handed to the coordinator. Ground snow: the wind is a 2.5D upwind-horizon index (Winstral Sx), not a flow solution. Where it breaks: it cannot see under an overhang or the jets around a block's corners, and a drift tail is a straight band downwind of the obstacle where a real one curls. The map is 0.25 m. Where it breaks: tyre ruts (two 0.2 m lines) cannot be drawn, so a bay or lane is packed as a whole; closer than about 2 m the plinth and heating-main edges are a bilinear ramp, and would move to an analytic per-pixel term if the look gate asks. The heating-main route is plausible (a trunk from the street, a branch to each block's mid-block thermal entry), not surveyed.
- **How did they:** the procedural birch bark keeps the configured albedo exactly at every distance, because each pattern layer has a known mean (lenticels 0.9595 in closed form, scars 0.9683 by a 600k-sample Monte Carlo of the shader's formula) and fades to it below a pixel; `albedotest` proves the data side (7 materials within 2 % of target, a planted texture swap fails at 18.2 %), and the bark costs +0.05 ms of scene pass in Director shot 0 (1.94 to 1.99 ms, two interleaved 5-run A/Bs of the same exe, 1600 x 900, RTX 5070) and nothing measurable elsewhere. `albedotest` also checks 1,393 neighbouring bays, both scan means, the 8% panel-tone range, the runoff bounds, and coverage of all four building metal scans. The snow ramp is linear beside a straight bank, so a 6 m ground triangle carries it exactly and only cells that need it are refined. This removed 70k ground triangles from the first version, and streettest §12 checks that no ramp lies past the reach. The painted-concrete scan (set 8) was found to be the cause of the polka dots, not the noise: its paint flakes repeat. The per-panel tone and soot are constants after the texture fetch, so the patchwork is identical from 2 m to 30 m and through every mip level, as the look gate requires (rounds 1-3; at most +0.120 ms). Windows: the peel threshold cuts a coarse-mip island field. Averaging that field before the threshold changes how much is bare (-8 % at 30 m), so far away the bare fraction blends to the scan's measured coverage curve C(t), the exact area mean of the near threshold (`peel_cdf.py`). The crack mask got the same treatment, blending to its measured mean `FrameCrackMean(t)` (-15 % fixed). To prove it, `albedo_exact.py` renders the view's debug albedo with the material forced to 0, 0.25, 0.5, 0.75 and 1. Each pixel's five outputs are its own response curve through exposure, tonemap, grade, vignette and grain, and the real output is inverted through it. A partly covered pixel shows f(c*k + (1-c)*other), so the matching level is the material's albedo whatever the coverage, and footprint cannot move it. Raw results on 9bd2646: wood 0.3989 / 0.4002 / 0.4046 and PVC 0.5546 / 0.5560 / 0.5617 at 2 / 10 / 30 m. My first screen-box measure had run through the post chain and blamed vignette-driven drift on the shading. Ground snow: a 2D map of snow depth over a whole district is how snow hydrology does it (Winstral, Elder & Davis 2002: Sx from a DEM, then redistribution), and the same index runs here on a height field rasterised from the scene's own triangles, with each obstacle weighted by its 3x3 solid fraction squared, so a lamp post keeps 1 % of its height and a car all of it. The raster runs in parallel row bands that each walk the triangles in the serial order, so the bake is identical whatever the thread count (streettest §10 compares two builds' maps). Bake 0.24-0.31 s alone on 1.0 M triangles.

## References

Added afterwards by the research-scene agent (2026-12-17). The materials were tuned without cited
sources; these are the references they were checked against. Findings are not fixes: the shading track or
the coordinator decides.

**How the build's albedo was measured.** A material's base colour is `texture × tint` (`scene.hlsl` line 123).
I decoded each PolyHaven diffuse map with a stdlib script, converted sRGB to linear and averaged every 4th
pixel, then multiplied by the `[material.*]` tint. Means, linear RGB: `concrete_wall_008` (0.268, 0.237, 0.160),
`asphalt_02` (0.117, 0.114, 0.102), `rusty_metal_02` (0.414, 0.289, 0.137). These are dry values before the
weathering, wetness and per-pixel variation multipliers, which only darken further on average.

| Source | What it told us | Confidence |
|---|---|---|
| US EPA, *Reducing Urban Heat Islands: Compendium of Strategies — Cool Pavements* (2012), section 1.2 and figure 4: https://19january2017snapshot.epa.gov/sites/production/files/2014-06/documents/coolpavescompendium.pdf | Conventional asphalt and concrete pavements reflect 5-40 % of sunlight. Asphalt starts near 5 % and lightens to 15-20 % as the binder oxidises and aggregate is exposed (about 20 % after seven years). Concrete starts near 35-40 % and darkens with traffic soiling. | High: a government compendium built on LBNL measurements. Solar reflectance includes near-infrared, so visible albedo differs a little. |
| Sébastien Lagarde, "Feeding a physically based shading model" (2011): https://seblagarde.wordpress.com/2011/08/17/feeding-a-physical-based-lighting-mode/ | Linear albedo table: fresh asphalt 0.04, worn asphalt 0.12, bare soil 0.17, new concrete 0.55, fresh snow 0.80-0.90, charcoal 0.04. Diffuse should stay within sRGB 50-240 (about 0.03-0.87 linear). Glass F0 0.04; dielectrics 0.02-0.05. | High: a standard real-time rendering reference (its table comes from published albedo measurements). |
| Physically Based material database (Anton Palmqvist): https://api.physicallybased.info/materials | Concrete base colour 0.51 linear, roughness 0.5. Snow 0.85, IOR 1.31. Glass IOR 1.52. Iron (bare metal under rust) specular colour (0.61, 0.54, 0.42). | Medium-high: curated, each entry cites its measurements. |
| English Wikipedia, "Albedo", snow section and sample table: https://en.wikipedia.org/wiki/Albedo | Snow albedo runs from about 0.9 when fresh to about 0.4 when melting and as low as 0.2 when dirty (Hall & Martinec 1985). | Medium: secondary, cites the primary source. |
| Juola, Hovi & Rautiainen, *Silva Fennica* article 10331 (2020), multiangular hyperspectral measurements of stem bark of silver birch, Scots pine and Norway spruce: https://www.silvafennica.fi/article/10331 | Measured stem bark: silver birch mean reflectance 0.22-0.55 over 415-925 nm, distinctly higher than Scots pine and Norway spruce (down to 0.07 in the visible). | High: peer-reviewed measurements. |
| Russian Wikipedia, series P-44: https://ru.wikipedia.org/wiki/П-44 | Ceiling height 2.64 m in a 2.8 m-storey panel block (used for the interior-mapping room box). | Medium. |

### References (techniques, 2026-12-18 gate 3 pass)

The "study lessons" in "Techniques" above named NVIDIA demos but cited nothing. These are the sources behind each technique, each with what it told me and the code it informed. Searched on 2026-12-18 (account claude-3); nothing was downloaded. Where I could not find a source, I say so instead of padding.

| Technique (code) | Source | What it told me | Confidence |
|---|---|---|---|
| Weathering: one age clock against per-location reveal thresholds (`Reveal(thr, w)` = `smoothstep(thr, thr + w, g.age)`, `weathering.hlsli`) | NVIDIA, *GDC 2003 demos* notes on the GeForce FX "Time Machine" truck: https://users.cs.northwestern.edu/~ago820/cs395/Slides/GDC2003_demos_NOTES.pdf and NVIDIA's demo page https://www.nvidia.com/en-gb/geforce/community/demos | Aging is a multi-layer material whose layers blend by a function of time and space: a "reveal" texture decides where rust appears first as the clock advances, and lookup tables replaced hand-painted transition frames. Stalwart does the same with procedural threshold maps (noise plus panel structure) in place of a painted reveal texture, so stains grow in correlated patches and reverse when age falls. | Medium-high: NVIDIA's own slides; the performance figures are theirs. |
| Streaks below windows, sill run-off, parapet runoff (`weathering.hlsli` (b), (c), `STREAK_STRENGTH`) | Dorsey, Pedersen and Hanrahan, *Flow and Changes in Appearance*, SIGGRAPH 1996: https://graphics.stanford.edu/papers/flow (PDF https://graphics.cs.yale.edu/sites/default/files/dorsey_flow.pdf) | Facade stains follow the water: sills and lintels funnel rain to both sides of a window, so dirt washes and deposits in streaks from the lower corners, and copings shed a band of runoff. That is why the streaks hang from the two lower corners and widen as they fall, and the parapet band sits right under the coping. Stalwart does not simulate the particles. The streak shapes are a closed-form stand-in for the paper's flow, which breaks on any facade feature the shader does not know about (a balcony slab, a sign). | High for the observation; the paper's simulation is not reproduced. |
| Rising damp tide line and salt band (`weathering.hlsli` (d): `tide` 0.2 to 0.95 m with age, `salt` just above it) | NSW Heritage Office, *Salt attack and rising damp* guide: https://www.environment.nsw.gov.au/sites/default/files/salt-attack-and-rising-damp-guide.pdf; *Rising Damp*, Building Conservation: https://buildingconservation.com/articles/risingdamp/risingdamp.htm | Rising damp usually stops 0.5 to 1.5 m above ground, set by pore size and evaporation, and the salts left where the water evaporates form a pale band at the top of the damp zone. The shader's tide tops out at 0.95 m, inside that range, with the salt line on top. For precast concrete panels standing on a plinth the real tide would be lower than for brick; I found no panel-specific figure. | Medium-high: heritage practice guides. |
| Wetness: porous darkening plus a smoother, more specular surface (`weathering.hlsli` wetness, puddles) | Jensen, Legakis and Dorsey, *Rendering of Wet Materials*, EGWR 1999: https://groups.csail.mit.edu/graphics/pubs/wet_materials_egwr99.pdf; Lagarde, *Water drop 3b – physically based wet surfaces*: https://seblagarde.wordpress.com/2013/04/14/water-drop-3b-physically-based-wet-surfaces/ | Two causes: water absorbed below the surface darkens rough porous materials (light is trapped by internal reflection), and a water film on top smooths them and adds a specular layer. A standing puddle is flat water, F0 about 0.02. Hence darkening plus lower roughness on porous surfaces, and flat puddles at roughness 0.025 and F0 0.02. | High: peer-reviewed model plus a shipped-game write-up. |
| Window glass (`interior.hlsli`, now flat) | Wikipedia, *Fourcault process*: https://en.wikipedia.org/wiki/Fourcault_process; Pilkington, *Flat drawn process*: https://www.pilkington.com/en/gbl/about-us/pilkington-history/flat-drawn-process | Mid-century window glass was drawn vertically (Fourcault, Pittsburgh), and process instabilities left waves, so period panes do distort reflections. The original waviness was right for the period. The owner preferred flat glass, so the build is flat on purpose and is less accurate than the reference here. | High for the process history. |
| Rooms behind windows (`interior.hlsli` room box, ray against walls at regular intervals) | van Dongen, *Interior Mapping: A New Technique for Rendering Realistic Buildings*, CGI 2008, as described by the author: https://joostdevblog.blogspot.com/2018/09/interior-mapping-real-rooms-without.html; UDK, *Interior mapping*: https://docs.unrealengine.com/udk/Three/DevelopmentKitGemsInteriorMapping.html | A pixel shader casts the view ray into a virtual room whose walls, floor and ceiling sit at regular intervals, so it finds the hit with a few divisions and no geometry. Stalwart uses the same box intersection, with the box centred on each window's own rectangle (`windowRect`) instead of a global grid, so rooms line up with the panel's openings. It breaks where the box meets a real interior (the hero flats use geometry for that reason). I did not read the 2008 paper itself, only the author's description. | Medium-high. |
| Baked visibility scaling ambient (Ambient: `Vertex.ao × arm.r`) | Pharr and Green, *Ambient Occlusion*, GPU Gems ch. 17: https://developer.nvidia.com/gpugems/gpugems/part-iii-materials/chapter-17-ambient-occlusion; on the NVIDIA Ogre demo's use of AO: https://gamedeveloper.com/programming/hardware-accelerating-art-production | Precomputed occlusion multiplies the ambient term and adds definition to shadowed, flat-lit areas; the Ogre demo paired it with a key directional light and a shadow map, which is the scene's structure too. | High for the technique; the demo link comes from a trade article. |
| Post order: HDR, then bloom, then tone map and grade ("Human Head lesson") | NVIDIA "Human Head" demo (GeForce 8800), d'Eon and Luebke, GPU Gems 3 ch. 14: https://developer.nvidia.com/gpugems/GPUGems3/gpugems3_ch14.html | The chapter covers skin (sum-of-Gaussians subsurface scattering), not the post chain. **No source found** for the lesson as named. The post order itself is cited in `post.md` (Jimenez 2014, Narkowicz ACES). | Low for this lesson. |
| Wide soft sun-shadow filter ("Last Chance Gas lesson") | NVIDIA demo page (released 1 April 2003, GeForce FX): https://www.nvidia.com/en-gb/geforce/community/demos | The demo is a desert gas station at sunrise and sunset. **No source found** that it shows wide filtered shadows. The Poisson-disc filter with per-pixel rotation stands on its own and is not backed by this demo. | Low. |
| Emissive in step with the nearest light's flicker channel | **No source found.** This is a project convention so that lamp heads and tubes flicker with their lights. | — |

Fog in "Techniques" is cited in `fog.md` (Pegoraro and Parker, Kulla and Fajardo), and the albedo values in the table above.

### Checked against the build
- **Glass matches.** Rough 0.06 and a black dielectric reflection fit glass F0 0.04 (Lagarde) and IOR 1.52 (Physically Based).
- **Old snow in the weathering pass matches.** `ApplySnow` blends clean (0.62-0.65) and dirty (0.27-0.33) snow, mostly around 0.45: inside the 0.2-0.4 dirty/melting to 0.9 fresh range, right for old courtyard snow.
- **Mismatch: panel concrete is about half as bright as real concrete, and too yellow.** `[material.panel]` gives (0.177, 0.159, 0.109), luminance about 0.16, blue/red 0.62. Real concrete is about 0.35-0.40 when new (EPA), 0.51-0.55 for new concrete in rendering tables, and soiled concrete stays above about 0.2. Real concrete is near grey; the warm cast comes from the `concrete_wall_008` scan, which the grey tint does not neutralise. Seam damp, streaks and loggia darkening then darken it further. `[material.concrete]` (0.135) and `[material.paving]` (0.12) have the same problem.
- **Mismatch: asphalt is too dark for old asphalt.** `[material.asphalt]` is about 0.086 dry. Decades-old courtyard asphalt should be about 0.12 (worn, Lagarde) to 0.15-0.20 (aged, EPA). Wetness is applied on top in the shader, so the dry base should be the aged value.
- **Mismatch: bark is 5-10 times too dark for birch.** `[material.bark]` multiplies the concrete scan by (0.16, 0.14, 0.12), about 0.034, and trees use no per-object albedo override. Half the courtyard trees are birches (`scenery_trees.cpp`), whose bark measures 0.22-0.55. Even dark pine and spruce bark is about 0.07. Bark also borrows the concrete texture (`tex = 1`).
- **Mismatch: roof and dirt are below physical range.** `[material.roof]` is about 0.021, under charcoal (0.04) and under Lagarde's 0.03 floor. `[material.dirt]` is about 0.034 against 0.17 for bare soil (damp soil is darker, but not five times).
- **Mismatch: street snow banks are fresh-snow white.** `[material.snow]` tint 0.80-0.86 is fresh snow, while the weathering snow beside it is old and grey-brown (0.27-0.65). Ploughed banks in late winter are usually the dirtiest snow in the scene.
- **Mismatch: statue bronze is metallic and unweathered.** `[material.statue]` metal 0.7 with `statue.hlsli` still empty. Old outdoor bronze is covered by a non-metallic brown-black and green patina (see the scenery report's References).
- **Mismatch (minor): interior room box.** `ROOM_W/H/D` about 3.2 x 2.7 x 4.5 m. The ceiling of a 2.8 m-storey panel block is about 2.64 m (P-44; 2.5 m in 1-464), and the room is wider than the 3.0 m bay it sits behind.
- **Inconsistency in this report:** the text mentions a 1.59 m precast scan, but `[material.panel]` uses texture set 1 (`concrete_wall_008`, tile 2.71 m). Set 0 (`precast_concrete_wall`) is not used by any material.
- **Status after the albedo pass (2026-12-17, shading track):** panel, concrete, paving, asphalt, roof, dirt and bark are fixed and covered by `albedotest` (see "## Albedo pass"); street snow banks have a recommendation for the street track; statue, rust and sealant are unchanged.
- **Not verified:** rust (`rusty_metal_02` × tint, about (0.21, 0.14, 0.06)) and sealant (0.05). I found no measured source for weathered rust or bitumen mastic albedo.

## 2. Milestone 2 precast panel walls (Codex)

Base `82f843e` (#55). The panel test and material are in the shading change. The separate coordinator hook wires
`ShadePanelScan` into the `VF_FACADE + MAT_PANEL` texture path before the existing normal and specular AA work.

### References and decisions

- The Russian reconstruction recommendations describe 1-464 transverse walls on 2.6 m and 3.2 m centres. That brackets Stalwart's 3.0 m bay. The storey height remains 2.8 m, as authored. [Reconstruction recommendations, 1-464](https://files.stroyinf.ru/Data2/1/4294845/4294845934.pdf#page=9)
- Plessein and Rozanov list ceramic tiles, crushed stone and coloured textured layers as factory finishes. The NBS delegation also saw small ceramic tiles and washed aggregate, with rough butt joints on some aggregate examples. Plain cast faces are one finish choice for this block. Tiled P-44 facades are a later visual comparator. [Plessein and Rozanov](https://www.irbnet.de/daten/iconda/CIB15565.pdf#page=1) · [NBS delegation report](https://nvlpubs.nist.gov/nistpubs/Legacy/RPT/nbsreport10184.pdf#page=169)
- The 1-464 joint section describes resilient packing and bituminous mastic, with cement-lime mortar used inside the assembly. Stalwart keeps its authored 25 mm joint and recessed geometry. The shader gives the exposed mastic a matte dark tone. The source does not establish a universal 25 mm width or measured colour. [1-464 joint construction](https://inf-remont.ru/design_buildings/dbui27)
- Dorsey, Pedersen and Hanrahan describe sills steering rain to lower window corners and coping shedding runoff. The approach in this change uses the real opening rectangle and configured roof heights to bound flow below those sources. Lower joints dampen first. A loggia's broad opening records its upper soffit, which supplies a short runoff path at the sides. [Flow and Changes in Appearance](https://graphics.stanford.edu/papers/flow) · [National Precast joint guidance](https://nationalprecast.com.au/wp-content/uploads/2015/10/Joints-in-precast.pdf#page=2)
- The precast conservation guide identifies corroding anchors and reinforcement as sources of rust and cracking, and water carrying dissolved salts as the source of efflorescence. The rising-damp guide places salt at the evaporation front. Existing scan chips carry recess detail. The wall mask supplies a modest pale tide band. Explicit rust runs and repairs need locations for the actual steel and repairs from geometry. [Precast conservation guide](https://www.ura.gov.sg/-/media/Corporate/Guidelines/Conservation/Best-Practices/Volume-3-Facades.pdf#page=89) · [Salt attack and rising damp guide](https://www.environment.nsw.gov.au/sites/default/files/salt-attack-and-rising-damp-guide.pdf)

### Implementation and CPU checks

- The panel seed selects 9 (cast concrete with pores and pits) or 8 (older cracked finish) and supplies the upright crop. Regular 3 × 2.8 m bay neighbours alternate mirror parity by position, so adjacent bays cannot use both the same set and mirror. Special-sized panels use the seeded upright frame. Their arbitrary touching edges are outside the nominal grid proof.
- Both sets use colour, normal, ARM and height at the original 2.71 m tile, about 1.32 mm per source texel. Scan means are centred on the original tint calibration. A restrained source contrast keeps the cracked set from reading like a different painted material. Set 7 contains ribbed cladding and false joints for this model, so only a low-amplitude height sample enters the existing joint and runoff masks. Sets 0 and 7 as full face scans would introduce a second joint grid.
- The facade no longer uses Fbm blotches or noise-generated rust and spalls. `HeightBlend` puts driven deposits into the scan's low spots. The existing age and wetness drive accumulation, dampening and the salt band. Geometry provides actual openings and panel seams, and the existing two-building roof heights supply the parapet anchor. General cast concrete away from facade-tagged surfaces still uses its existing path.
- The asset-backed `albedotest --asset-root` pass measured 0.3907 linear luminance for both sets 8 and 9 after calibration. The shared CPU/HLSL functions check 1,393 generated window and loggia neighbour pairs and reject runoff at or above the source and beyond reach.

### Reference slots and look observations

The contact sheet under `review/shading/sidebyside/panel-walls/` reserves photo slots for the coordinator. Reference photo pages for those slots are below.

| Reference photo | Closest available comparison |
| --- | --- |
| [Ramenskoye, Mikhalevich 27, 1-464 derivative](https://commons.wikimedia.org/wiki/File:Ramenskoye_Mikhalevich_street_27_2024-12_1735656817.JPG) | Facade at 2 m and 10 m. The 2 m crop is the surface diagnostic. The 10 m oblique frame is closer to a building photo. |
| [Moscow, II-18 on Krasnokholmskaya Embankment](https://commons.wikimedia.org/wiki/File:Moscow_-_2026_-_Krasnokolmskaya_Embankment.jpg) | `entrance_approach`, for an approach view with a deep reveal. |
| [Moscow, P-44 on Kantemitovskaya Street](https://commons.wikimedia.org/wiki/File:Moscow_Kantemitovskaya_street_2021-09.jpg) | `street_overview` and `qa_gothic_facade_halo`, for larger facade rhythm. |

The sheet is `review/shading/sidebyside/panel-walls/index.html`. It uses the final round-3 render, matched main
render and an empty reference slot for each view. The builder's assessment is **no** for all six full frames.
The coordinator still needs to add the references and judge them independently.

| View | Nearest remaining giveaway |
| --- | --- |
| Facade at 2 m | Deep, ruler-straight joint and angular sill and bracket silhouettes. The milder normals read as cast grain, but large scan marks still look embossed in places. |
| `qa_gothic_canopy_top` | Squared snow patches, sharp canopy edges and the old scan on the stair-tower face. |
| Facade at 10 m | The panel marks and tint stay coherent across bays, but the regular dark cut-outs, straight joint lines and the separate flatter plinth strip still give the wall away. |
| `entrance_approach` | Repeated blank windows and an unusually concentrated orange pool over the entrance. |
| `qa_gothic_facade_halo` | Synthetic window rhythm and fog lighting. The wall reads as a single material without an extra photographed joint grid. |
| `street_overview` | Sparse horizon and repetitive site dressing. The fine aggregate is too small to judge from this angle. |

Three rounds. Round 1 showed too much apparent relief around the open loggia and sill at 2 m. Round 2 reduces
the contrast of both scans and lowers their tangent normal amplitudes. Round 3 fades the primary height toward
mid-height between 12 m and 20 m and samples the secondary height only at close deposits. Compared with round 2,
this changes at most one 8-bit channel code at 2 m and five anywhere in the six views. The remaining joint, sill and bracket
giveaways depend on shape and fixture data. The dedicated plinth strip is an untagged `MAT_CONCRETE` mesh and
still takes its existing low-height damp. The new tide band runs on facade-tagged surfaces that reach the
ground, including the entrance tower. Any future replacement of the dedicated plinth, or localized rust,
needs a plinth or steel-anchor signal from geometry.

### Verification

The C++20 and DXC build completed without warnings. `run_tests: 21/21 passed`. The separate asset-backed
`albedotest` run read all seven configured materials as well as both wall scan candidates and found 0 failures.

The final shader and staged render binaries are byte-identical. The shading-only scene shader also compiles with
its mid-height fallback before the separate coordinator hook. `check_pr: OK` for the shading files.
`check_pr_test: pass (0 failing checks)`.

Three interleaved main/walls pairs per camera at 1600×900 on the RTX 5070, 120 warm-up frames and scene time 10.5 s.
The table compares the medians of GPU pass totals in milliseconds. All views meet the +0.300 ms budget.

| View | Main GPU | Walls GPU | Delta |
| --- | ---: | ---: | ---: |
| `wall_2m` | 1.490 | 1.443 | -0.047 |
| `wall_10m` | 1.720 | 1.654 | -0.066 |
| `street_overview` | 2.447 | 2.548 | +0.101 |
| `entrance_approach` | 1.755 | 1.707 | -0.048 |
| `qa_gothic_facade_halo` | 1.955 | 1.924 | -0.031 |
| `qa_gothic_canopy_top` | 1.654 | 1.729 | +0.075 |

Largest increase +0.101 ms. Raw samples are in `review/shading/sidebyside/panel-walls/timing-round-3-1600x900.json`.

Task log for the coordinator

- 2026-12-19 4:21 AM CT · codex · shading · precast panel scans and source-driven weathering, 21/21 tests and six GPU review views in budget · `docs/agent-reports/shading.md` §2

### Ingenuity

- **Reuse.** `ScanUvFrame` and `ScanNormal` use the existing panel seed and tangent frame for the face scans and mastic. `albedotest` compiles the selector, panel tone and runoff support from the same file as the shader.
- **Shortcut.** Rotated concrete scans would turn their existing streaks sideways, while a single broad noise mask would repeat the clean bands across window bays. Vertical drains keep their geometric sources, and the mastic fissures use scan height.
- **How did they.** The fixed-time 10 m and 30 m captures show where the sill tracks begin. `albedotest` checks 1,393 neighbouring bays, the scan means, the exposed-panel tier and the runoff bounds.


## Coordinator review follow-up — walls and joints

Round 4 put visible dark lanes below window corners, along the sill, beneath the upper loggia slab and below the parapet. The strongest lanes use a 0.55 albedo loss before age and coverage. Parapet runoff uses 0.40. The lanes widen and fade downward from their source. The existing panel geometry bounds their reach. `HeightBlend` lets a deposit fill scan pores at close range and converge to the same overall mask at street distance. The broad Fbm bands remain gone from the facade path.

Round 5 reserves set 8 for the highest-exposure 14% of the seeded panel distribution and uses set 9 elsewhere. The seed is a proxy for each panel's exposure and repair history. The scene age increases the spread around the measured mean without switching scans during a shot. Scan RGB supplies luminance variation and the calibrated panel tint supplies the measured grey. Lower normal amplitude keeps the aggregate from dominating the close-up. Exterior facade joints use low-albedo mastic with scan-driven fissures and roughness and intermittent repair compound. The mastic hook uses the existing material ID, vertical face, elevation and indoor flag. The explicit joint flag requested below would replace the elevation test.

### Photo slots and visual review

The `review/shading/sidebyside/panel-walls/round-5/` sheets put the available Ramenskoye photo beside the update and main (`82f843e`). The 2 m and 10 m slots use crops. `sheet_mastic_2m.png` enlarges the joint. The photo is a daylight winter reference, so use it for surface, joint and runoff structure. The companion winter views below replace the earlier II-18 and P-44 choices for this review. The coordinator can fetch them. The camera-to-wall distances of the companion views are unverified. They are candidates for framing or crops and should be checked against the requested 2–15 m range. All are by Artyom Svetlov.

- Mikhalevich 27, 1979 1-464. Existing runoff reference, CC BY 4.0. [Winter facade](https://commons.wikimedia.org/wiki/File:Ramenskoye_Mikhalevich_street_27_2024-12_1735656817.JPG)
- Same building, neighbouring December 2024 angles. Candidates for the window corner, sill and joint crops. [Angle 1](https://commons.wikimedia.org/wiki/File:Ramenskoye_Mikhalevich_street_27_2024-12_1735656825.JPG) and [angle 2](https://commons.wikimedia.org/wiki/File:Ramenskoye_Mikhalevich_street_27_2024-12_1735656832.JPG)
- Gurieva 26, a nine-storey 1977 1-464. Use for wider panel-to-panel tone and stacked slab comparisons. [Winter view](https://commons.wikimedia.org/wiki/File:Ramenskoye_Gurieva_street_26_2024-12_1735656853.JPG) and [building record](https://commons.wikimedia.org/wiki/Category:Gurieva_street_26,_Ramenskoye)

### Remaining scope and contract requests

- Mark the plinth strip, parapet, external sills, balcony/loggia slab edges and soffits, the entrance canopy and the stair-tower shell as distinct exterior cast-concrete parts. Sills already inherit a facade context, but the shape-specific material pass still needs a part role, especially where generic concrete also denotes curbs, indoor surfaces and roof structures. Supply the local lower edge and drainage lip when they differ from the receiving panel's sill, window corners or roof elevation. Provide exact joint and per-block parapet anchors to replace the shader's result inferred from elevation and orientation.
- Expose metal part roles for drainpipes, balcony rails and fronts, with local down-axis and distances to lower edges, joints and fixings. `GlazedLoggia` uses `MAT_RUST_METAL` and `VF_LOGGIA` on enclosure frames, while roofs, doors and street props also share metal IDs. The requested scan sets 10–13 and rust at bottoms, joints and fixings still need the building-metal pass and its own look and timing gate. Keep the frames, sashes, doors, glass and roof with the QA inventory.

### Round 5 giveaways, nearest first

| View | What still gives the render away |
| --- | --- |
| `wall_2m` | The cast face is grey and the joint is dark, but the joint silhouette remains a straight machined slot. Fine scan grain around its edges is less irregular than the real patchwork, and the projecting box is still shiny. |
| `qa_gothic_canopy_top` | The canopy top and edge still read as a uniform cast slab, with a sharper transition than the photo's worn projecting slab faces. |
| `wall_10m` | Downward sill lanes are easy to locate, but the paired corner tracks repeat from window to window. The wet faces of projecting slabs and joints in the reference have more irregular repairs and longer continuous trails. |
| `entrance_approach` | The lit plinth and canopy remain visually distinct from the improved panel work. The plinth is still too even and the rust-coloured fronts have more regular patterning than the reference. |
| `wall_30m` | The sill lanes and varied panel greys remain discernible in the native capture. Gap widths and the recurring near-vertical tracks are more regular than stains over several courses of real panels. |
| `qa_gothic_facade_halo` | The lamp-lit section exposes the repeated geometry and hard seam lines. The photo is daylight, so it provides no check of the halo itself. |
| `street_overview` | Panel tone reads at this scale, especially on the exposed gable. The large uniform block shape and repeated bands of enclosure materials remain visible. |

The comparison shows the wall regression has improved. The remaining tells above still distinguish these renders from a photo. The coordinator owns the look-gate decision.

### Follow-up verification

- Rebased onto `origin/main` at `82f843e`. The existing two commits were already based there.
- `tools\build.cmd build-walls` compiled the shader and C++ test without warnings. The built scene pixel shader matches the byte hash of the staged round 5 shader.
- `python -I tools/run_tests.py build-walls` ended with `run_tests: 21/21 passed`.
- The separate asset-backed `albedotest.exe --asset-root ../../stalwart` run checked all seven material means and finished with zero failures. Both calibrated panel scan means were 0.3907. It checked 1,393 generated window/loggia neighbour pairs and the new selection, tone and runoff cases.
- `python -I tools/ci/check_pr_test.py` ended with `check_pr_test: pass (0 failing checks)`.
- `check_pr: OK` against `origin/main` with both coordinator hooks omitted in an alternate-index snapshot. The new hook alone has no ownership failure. The coordinator check asks for a `HANDOFF.md` update, which the coordinator owns.

Round 5 paired GPU timing on the RTX 5070 at 1600×900. Medians from two pairs per view,
after 120 warm-up frames at fixed scene time 10.5 s. Values are GPU pass totals in milliseconds.

| View | Main | Walls and joints | Delta |
| --- | ---: | ---: | ---: |
| `wall_2m` | 1.434 | 1.438 | +0.004 |
| `wall_10m` | 1.710 | 1.676 | -0.034 |
| `wall_30m` | 2.175 | 2.112 | -0.063 |
| `entrance_approach` | 1.715 | 1.756 | +0.041 |
| `qa_gothic_canopy_top` | 1.755 | 1.702 | -0.053 |
| `qa_gothic_facade_halo` | 1.935 | 1.853 | -0.083 |
| `street_overview` | 2.481 | 2.493 | +0.012 |

Largest median increase +0.041 ms against the +0.300 ms budget. Raw data is in
`review/shading/sidebyside/panel-walls/timing-round-5-1600x900.json`.

Restart from `shading/panel-walls` after the two local follow-up commits. The coordinator can
review the round 5 sheets and supply the geometry tags listed above before the remaining
concrete and metal can be checked against their own references.

Task log for the coordinator

- 2026-12-19 4:43 AM CT · codex · shading · round 5 panel runoff, greys and joint mastic, 21/21 tests and +0.041 ms max median GPU delta · `docs/agent-reports/shading.md` coordinator review follow-up

## Round 6–8 send-back — aggregate and runoff

Rebased the four original wall commits onto `cad166b`, then `e548c68` and `7b001c6` when the GPU lock and queue landed. Those baselines have identical renderer sources, shaders and data. The captures use the executable built from `cad166b`. Round 6 uses set 7 (`concrete_panels`) and round 7 uses set 8 (`preconcrete_wall_001`) with the same cameras, weather, source masks and base panel luminance. Both use their scanned colour variation, roughness and tangent normals. The fixed seed moves panel luminance by up to 8% around its clean mean. The warm/cool variation is bounded to ±2% of the red and blue channels. Scan colour is converted to scalar grain before the measured tint is applied.

The new deposit mask begins just beneath a real joint or edge and decays to zero over 0.53–1.49 m. Sill ends, the sill lip, the top horizontal panel joint, loggia slab corners, the parapet and the plinth ledge each contribute only below the corresponding source. Near the camera, scan height directs the sediment into pores. Concrete on the selected building surfaces shares the scan, with its own measured mean. The untagged plinth and parapet use the configured block dimensions encoded in the shader. Continuous bands use overlapping seeded crops, and loggia concrete uses the panel origin carried by the generator.

### References for this pass

- Artyom Svetlov's 1979 Ramenskoye 1-464 block is the review target for aggregate, panel greys and concentrated dark streaks directly below slab edges and corners. The available winter photograph is daylight, so it guides the surface structure and relative tone. [Ramenskoye winter facade](https://commons.wikimedia.org/wiki/File:Ramenskoye_Mikhalevich_street_27_2024-12_1735656817.JPG)
- Poly Haven describes set 7 as stamped concrete with corrugation and visible seams. Its close crop is a candidate for aggregate strength, but a stamped rib or an extra photographed joint is a mismatch with the original panel. [Concrete Panels](https://polyhaven.com/a/concrete_panels)
- Poly Haven describes set 8 as painted, cracked and chipped plaster/concrete. Its exposed patches are a candidate for grain, but its paint and cracks can give the material away. [Preconcrete Wall 001](https://polyhaven.com/a/preconcrete_wall_001)

The reopened metal scope uses the four already registered scans. Chipped paint on pipes and porch posts uses set 10. Profiled balcony sheets use sets 11 and 13, and the vent grilles and post footings use set 12. The scan varies colour, the normal and material response. The lower ends and flashing edges concentrate orange-brown corrosion. The selector uses the authored floor height, block outline, loggia recess depth and porch paint overrides to protect the unrelated users of the metal IDs. Any change to those dimensions requires an update or geometry role tags. No separate balcony rail mesh appears in this inventory.

- Set 10 supplies flaked paint and dark corrosion. Its corrugation makes it an imperfect stand-in for a smooth pipe, so its tangent-normal strength is reduced on the pipe and posts. [Rusty Painted Metal](https://polyhaven.com/a/rusty_painted_metal)
- Sets 11 and 13 distinguish worn painted ribs from corroded profiled sheet. The mesh already provides the rib silhouette. [Painted Metal Shutter](https://polyhaven.com/a/painted_metal_shutter) and [Rusty Corrugated Iron](https://polyhaven.com/a/rusty_corrugated_iron)
- Set 12 contains worn, pitted diamond plate. Its raised tread is limited to small fittings. [Metal Plate](https://polyhaven.com/a/metal_plate)

### Round observations

- **Round 6 · set 7 candidate.** At 2 m the scanned ribs and rectangular outlines are prominent on the wall, sill and recess. The 10 m render still shows those stamped divisions across the real panels and plinth. They create a second scale of joints absent from the Ramenskoye facade, so set 7 was dropped as the main face. The dark marks directly under the sill ends and parapet require a scan without those competing lines.

- **Round 7 · set 8 candidate.** At 2 m its patches and fine relief replace the extraneous rectangular joints, but long deep cracks still read as paint. At 10 m the grey panels vary in tone and the strongest stains sit at the upper joints, sill ends and loggia slab corners. The new streaks remain more regularly spaced along the plinth than in the reference. Selected set 8 from the matched 2 m and 10 m pairs because it avoids the moulded ribs and extra joint grid.

- **Round 8 · selected set 8.** The centred grain curve compresses the deepest painted fissures while keeping relief over the intervening grain. Gradients follow the sampled crop through the overlap on continuous bands. Collection differs between low points along the same ledge. Metal parts use the existing scans and mastic remains on its exterior joint route. The offline full-image mean after the grain curve is 1.0053, about 0.5% above the calibrated base before stain or panel tone.

The close and middle views still show the source scan's painted texture, especially the wandering cracks and isolated chipped patches. The reference has more closely packed exposed stone. Request a grey exposed-aggregate precast scan at a known scale with diffuse, normal, ARM and height maps, without photographed joints. A new set entry is coordinator work. Conclude this face-scan pass at round 8.

### Verification for this pass

- Shader and tool build completed with zero warnings. `python -I tools/run_tests.py build-walls` ended `run_tests: 21/21 passed`. The ownership-only snapshot against `origin/main` ended `check_pr: OK` after excluding the coordinator's scene hooks. `python -I tools/ci/check_pr_test.py` ended `check_pr_test: pass (0 failing checks)`.
- The asset-backed `albedotest` checked all seven measured surfaces and both scan means, plus 1,393 generated facade neighbours, the 8% tone bounds and the runoff support. The very-early and midpoint samples check that the loss peaks immediately below the source and falls toward the end.
- `FacadeMetalSet` is the same code in the shader and the CPU test. The generated scene routed 14,874 vertices to set 10, 2,188 to set 11, 192 to set 12 and 9,162 to set 13, including 3,840 pipe vertices. The door, roof and loggia frame test points are excluded. Alloy and fitting identity still require geometry tags.
- Photo, after and main sheets are in `review/shading/sidebyside/panel-walls/round-6` through `round-8`. Main is the `cad166b` renderer build, unchanged by the queue changes through the requested base `7b001c6`. The car-model merge `b771231` landed during timing. The comparison and CPU suite cover the requested pre-car base. The shared GPU queue ran round 6's remaining plinth pair, all of round 7 and all of round 8. Round 8 adds porch metal and inner-parapet close-ups to the six required views.

### Round 8 giveaways, nearest first

| View | Difference visible in the comparison |
| --- | --- |
| `wall_plinth` | Short dark tracks start at the ledge. The band still shows the scan's plaster fissures and the vent reads as solid diamond plate. The photo slot shows the upper façade. |
| `wall_2m` | The sill-end stain is distinctly darker beneath the lip, but the mastic edge is straight and the face still has sparse chips and a network of long cracks. Ramenskoye has denser exposed stone and rougher repairs. |
| `wall_porch_metal` | The blue edge and green posts carry scanned relief. The blue edge has broad bands from the source spray/chip scan, and the painted section still looks more regular than weathered sheet. The photo lacks a comparable porch underside. |
| `wall_inner_parapet` | The shaded wall reveals a change in coarse grain, but the light is too low to verify inner-face stain strength. The photo shows the exterior roofline. |
| `wall_10m` | Streaks now start at sill ends, joints and loggia slab corners and fade downward. Their beginnings still repeat more often than the reference, especially along the plinth, and some of the cladding is a uniform dark red at this distance. |
| `entrance_approach` | Plinth and porch edges read as separate surfaces. Cladding colour still groups into regularly sized rectangles and the floor joints are straighter than the photo's repairs. |
| `wall_30m` | The contrast below sill ends and along the lower joints is visible at native capture scale. Repairs are more individual in the reference, and some upper levels read as a regular grid. |
| `street_overview` | The façade grid dominates the wash at this distance. Relative metal colour and panel tone are visible, while aggregate and individual rust spots are below this view's scale. |

The existing panel data does not encode part IDs for the plinth, inner parapet or individual metal fittings. The scan selection uses the current block footprints and porch dimensions. Add part IDs before changing those dimensions or assigning alloy-specific looks. The pipe route has CPU coverage. A modelled pipe close-up, the inner parapet in matched lighting and the coordinator's photo-match judgment remain open.

### Round 8 paired GPU timing

GPU pass totals in milliseconds at 1600×900 on the RTX 5070. Baseline and candidate
were interleaved at fixed scene time 10.5 s after 120 warm-up frames per capture.
The table gives the median of 2 captures per variant. Target +0.300 ms or less.

| View | Main | Round 8 | Delta |
| --- | ---: | ---: | ---: |
| `wall_2m` | 1.442 | 1.465 | +0.023 |
| `wall_10m` | 1.680 | 1.663 | -0.017 |
| `wall_30m` | 2.116 | 2.123 | +0.007 |
| `street_overview` | 2.389 | 2.537 | +0.148 |
| `entrance_approach` | 1.736 | 1.709 | -0.026 |
| `wall_plinth` | 1.493 | 1.474 | -0.019 |

Largest median delta +0.148 ms. Raw data is in
`review/shading/sidebyside/panel-walls/timing-round-8-1600x900.json`.

Restart from the local shading and coordinator-hook commits on `shading/panel-walls`.
Round 8 is the last face scan comparison. The sheet set and the aggregate scan request
above are ready for coordinator review.

Task log for the coordinator

- 2026-12-19 2:34 PM CT · codex · shading · round 8 aggregate candidate, short causal runoff and scanned building metal · 21/21 tests · max +0.148 ms GPU at 1600×900 · `docs/agent-reports/shading.md`

## Windows (phase 2a, 2026-12-19, claude-3, branch `shading/windows`, landed by claude-2 at 9bd2646)

Inventory rows 11 (frame, mullion), 12 (sash, fortochka), 13/33 (glass), 14 (boarded pane), 16 (PVC). Doors (21, 34)
and stairwell windows (32) continue on the branch as a fresh problem.

### References (credits)

- GOST 11214-86, wooden windows and balcony doors with double glazing, drawing 12 (sections A1/Б1):
  https://files.stroyinf.ru/Data1/3/3482/index.htm. Box 94 mm deep with a 55 mm face, two 42 mm sashes, a 12 mm rebate,
  beads about 15 x 10 mm, panes about 45 mm apart. Notes in `review/walls3/windows_refs.md`.
- Paint wear: File:Zniszczone okno domu przy ulicy 11 Listopada 24 w Tykocinie.jpg, Krzysztof Popławski, CC BY 4.0
  (Tykocin, Poland; a log house, used for paint wear only, not the building type; downloaded with the owner's yes).
  It shows peel caused by run-off: the bottom rail, the sill bead and the lower corners are stripped, the head keeps a
  crazed grey film, and dirt is packed into the rebates.
- Building context: Winter 1-464, File:Ramenskoye Mikhalevich street 27 2024-12, Artyom Svetlov, CC BY 4.0 (distance views).
- White PVC albedo: Akbari, Berhe, Levinson et al., LBNL, "Aging and weathering of cool roofing membranes", Table 1:
  white PVC 0.80 new, 0.55 median after 5-8 years (range 0.32-0.71), 0.71 rinsed,
  https://escholarship.org/content/qt3qb8j3k7/qt3qb8j3k7.pdf. Target 0.62 (`[material.pvc_frame]`).
- Weathered plywood: Ulay 2023, BioResources 18(3) 5325 (Scots pine L* 79 -> 61 after 9 months outdoors), and
  doi 10.1080/20426445.2019.1569299 (greying with mould). Target 0.24 (`[material.plywood]`). Set 16 is fresh plywood
  (b/r 0.26), so the tint greys it.
- PVC close reference: none held. Searches of Commons (English, German, Czech; Vinyl window frames, Windows in Saint
  Petersburg) found no exterior close view of a PVC refit on a panel block. PVC stays "converging, pending reference".

### What changed

- Geometry: paired-sash GOST joinery (box, stepped sashes, beads, fortochka), with faces that can never be seen culled.
  Real inner sash and pane in front of every modelled room. JoinerySeed picks the paint (86 % white, 9 % brown, 5 %
  stripped). PVC refits are decided in block_gen (`FacadeSlot::pvc`), with no wooden box behind them:
  - 75 % one fixed pane plus one tilt-turn sash, which laps 8 mm and stands 12 mm proud;
  - a 6 mm EPDM gasket (geometry);
  - a frame run 1 cm into the reveal;
  - a steel drip sill with a drip edge.
  facade_life's `kSkipBack` bug (it dropped the outward face of 19 boxes, main included) is fixed.
- Shading: frames on set 14. Peel islands come from the scan's chroma (paint -0.04, wood 0.33) at mip 6, and real
  exposure sets the amount (run-off, up-facing faces, shelter under the head and in the reveal, repaint age). The film
  is crazed with the scan's own crack texels and dirt is packed in by baked AO. Far away, the bare and crack fractions
  blend to their measured means. PVC uses set 15's low-frequency colour only, plus UV yellowing and grey AO grime.
  Snow settles on the drip sill.
- Glass (interior track, `[interior]` commits): the inner sash and second pane are traced with true parallax. Set-21
  grime gives a margin at the beads, the reflection is dimmed by at most 12 % and blurred, and scatter is strongest at
  grazing angles. The inner pane's dust shifts against the outer pane's grime.
- Contract hooks (`[coordinator] hook:`): MAT_PVC_FRAME 27, MAT_PLYWOOD 28, MAT_COUNT 29, and the scene.hlsl dispatch.

### Measurements

- Raw albedo over each material's own pixels (`review/windows/albedo_exact.py`, one window head-on, 9bd2646):

  | material   | 2 m    | 10 m   | 30 m   |
  |------------|--------|--------|--------|
  | wood frame | 0.3989 | 0.4002 | 0.4046 |
  | PVC        | 0.5546 | 0.5560 | 0.5617 |

  Both are within 1.4 %. PVC sits inside the cited 0.50-0.75 and on the LBNL 5-8-year median of 0.55.
- GPU at 1600x900 vs main 926ce21 (perfab, 5 interleaved runs, round 3):

  | view              | ms     |
  |-------------------|--------|
  | win_up            | +0.095 |
  | win_right         | +0.030 |
  | wall_10m          | +0.080 |
  | wall_30m          | +0.068 |
  | street_overview   | +0.069 |
  | entrance_approach | +0.000 |

  Budget +0.3 ms. The coordinator re-times the rebased build before landing.
- BuildScene: generate + AO within +0.18 s of main in 3 interleaved runs (totals are noisy on this machine). Blocks
  +72.6k vertices (+11 %) after culling.
- run_tests 24/24. albedotest: 9 materials, 0 failures.

### Giveaways left

- PVC: pending a close reference photo (owner). The gasket grime is faint at 0.9 m; check it against the photo.
- Glass reflects only the sky, not the opposite block (renderer-wide; the coordinator's task, perhaps PPR on facades).
- Doors (rows 21, 34) and stairwell windows (32): next, on `shading/windows`.

### Restart point (windows)

Landed at 9bd2646. Door work continues in `../stalwart-windows` on `shading/windows` (EntranceDoor in block_gen, round
d1 rendered at `review/shading/sidebyside/windows/claude-d1/`). Task note: `handoff/live/TASK-shading-windows.md`.

## Entrance doors and small facade parts (rows 21/34 and five parts), claude-1, 2026-12-21, branch `shading/windows`

### References
- Entrance door: File:Moscow Geroyev Panfilovtsev str 29k2 House Entrance 2026-04-21 7735.jpg, Mike1979 Russia, CC BY-SA 3.0
  (`review/shading/refphotos/moscow_i-515_entrance_door.jpg`). The brown leaf is whole; the paint is gone only along the
  folded edges, round the lock and at the hinges, down to dark metal.
- Dishes: makers' sheets. Inverto 60 cm: zinc-phosphated steel, polyester powder coat, RAL 7035 light grey or RAL 7016
  anthracite, https://inverto.tv/dish/311/60-cm-steel-ku-off-set-dish-antenna-with-easy-fit-arm. Triax TDS: galvanised
  steel, polyester powder coat, same two colours, https://www.alltrade.co.uk/public/product/tds-pro-satellite-dish-leaflet-web.pdf.
  So: a coat on steel, neither wood paint nor PVC. Read as search extracts, not as full pages.
- Cables: Prysmian, "Effects of weathering on PVC cables", https://uk.prysmian.com/media/news/effects-of-weathering-on-pvc-cables:
  PVC sheaths lose colour in the sun without other damage. The paler upper side is my reading of that, not a measurement.
- Air conditioners: rust starts at fasteners, brackets and scratched coat, https://filterbuy.com/resources/air-conditioners/rust-on-ac-unit
  (search extract). **No photo of a dish or an air conditioner is held**; two Commons candidates wait for the owner's yes.
- Intercom layout, soil and straw colours: my estimates, no reference.

### What changed
- **Factory finishes** on MAT_PAINTED_METAL (`FINISH_*` in shader_shared.h, a negative panelSize.y): coated steel dulls and
  rusts from set 10's own dark texels where the geometry marks exposure (rims, seams, screws, lower edges); plastic only
  fades. Used by dishes, LNBs, air conditioners, their pipes and hoses, all facade cables, intercom and lamp bracket.
- **Doors:** the sheets are cut 35 mm in from their edges, so panelPos.y carries the distance to the rim; knocks sit on
  the rim, the kick band and the handle, over dark primer (was pale grey blotches over the whole leaf). All four stair
  entrances of the main block are built by the same `EntranceDoor`.
- **Air conditioners:** a real louvre opening with nine slats, a fan guard of rings, spokes and hub, a collar that closes
  the gap behind the fan disc, two screws with rust runs. The old spokes lay behind the disc and were never visible.
- **Dishes:** 40 segments instead of 16. **Flower boxes:** set 19 soil, straw stems. **Intercom:** keys, display, speaker.

### Budgets (target | measured), main 9cc7712 against 3bb3cc5
- GPU 1600x900, main + 0.3 ms (steadyab, 3 rounds): entrance_approach +0.032 (noise 0.147), street_porch +0.045 (0.121),
  street_entry +0.059 (0.063), street_overview +0.075 (0.098). All within noise; all four are positive.
- Door albedo, 2 % across distance: luminance 0.0278 / 0.0278 / 0.0282 at 2 / 10 / 30 m, +1.4 %. The inversion steps by
  0.25, too coarse for a paint this dark: the comparison between distances holds, the absolute value does not (the paint
  is set to 0.044).
- BuildScene, main + 0.5 s: 8398 -> 8431 ms, +0.03 s (medians of 5 and 4 runs). Seven earlier runs of the set were dropped: my own
  albedo renders ran beside them.
- run_tests 27/27; build 0 warnings. No new test covers the finishes yet.

### Giveaways left (round d5, the fifth; `review/shading/sidebyside/windows/claude-d5/`)
1. Dish and air conditioner have not been judged against a photo.
2. The dish face is very clean and even; the LNB is a plain box.
3. The rust on the casing's left edge fades in spikes that all start at the same height.
4. The soil could not be judged: snow fills the box in view (albedo debug, `claude-d5/check/`).
5. The door is cleaner than the photo's: no stickers, no scorch marks, no dents.
6. Flower stems keep the birch bark's dark dashes.

### After the verdict on d5: the lamp disc on the doors (claude-1, 2026-12-21)
The coordinator passed the parts, the door's shape and its chips; one blocker, a round disc with a ruled edge under the lamp.
- **Cause:** `ApplyWetness` gave the door a rain film of 6.75 % coverage and mixed the film's roughness in by coverage from
  the 0.05 default, so it came out at 0.061 (0.22 meant). That lobe is a flat disc that falls to a fifth in half a degree.
- **Fix:** a door under a canopy gets no rain film, because no rain reaches it (`panelPos.y`, the rain shelter, which only the
  door writes). Door paint roughness 0.55 -> 0.45, weathered enamel.
- **Proof:** `claude-d5b/` door_close, door_1, intercom_close: a soft highlight without an edge. run_tests 27/27. The timings and
  albedo figures above are from before this change and were not repeated.
- The mixing by coverage itself is wrong for every wet surface: branch `specular/film-blend`.

### Restart point (doors)
Lands after ground snow and laundry: rebase, tests, then balcony door 21, stairwell windows 32, canopy tops.

## Ingenuity (doors and facade parts)
- **Reuse:** the rusty_painted_metal scan and HeightBlend that rust the cars now rust every coated part of the facade, and
  one vertex field, the marked exposure, says where. Cutting the door sheet gives the shader its rim distance for free.
- **Shortcut:** plastic, the door's chips and the intercom keys are flat colour and noise, not scans. It breaks closer than
  about 0.5 m, where a real cable shows print and a real key its engraving. The intercom's keys carry no digits.
- **How did they:** powder coat is a thin skin over zinc, so it fails at cut edges and holes, not in the middle of a face.
  The marks sit there because the factory cut, folded and drilled there.

## Balcony doors and dry undersides (row 21), claude-1, 2026-12-21, branch `shading/balcony-door`

### References
- GOST 11214-86, wooden windows and balcony doors, https://meganorm.ru/Data1/3/3482/index.htm (text read, drawings not seen): door
  BS 22-7,5 has panes of 1300 x 545 mm (appendix 4); the lower half of the outer leaf is wooden cladding set into the leaf's
  rebates and held by beads (cl. 2.14); handles sit 1000 mm above the threshold (appendix 3, note 4, written for outer leaves).
- Box, leaf and bead sections: drawing 12 of the same standard, as for the windows above.
- Paint wear: wooden_window_peeling_paint.jpg (credits above). No photo of an old balcony door is held.
- **Estimated**, because only the drawings give them: threshold 50 mm, bottom rail 110, middle rail 70, six boards, 8 mm V joints.

### What changed
- Geometry: the door reuses the window's leaf (`GlazedLeaf`, now one function for both) in a box of its own: pane about 1.28 x 0.52 m
  visible (was 1.07 x 0.63), six boards with V joints behind beads, threshold, pull handle. The threshold closes a 4 cm strip of
  missing floor in front of the old door.
- Fault on main, fixed: from the living room one looked through the door's lower half onto the loggia floor. The modelled flat's door
  now has its inner leaf, and the room's lamp no longer lights the outer beads through it.
- Paint: `JoinerySeed`, so a flat's door and window were painted together. Wear by shoes at the foot and hands at the handle, dirt in
  the joints, another stretch of grain on every board, no weather and no snow on the side toward the room.
- The far block's doors carry one sheet; their joints are drawn by `ShadeFrame` only.
- `RainReach` (own commit, specular): a face turned down takes no rain. The soft lamp glow under the canopy keeps no trace of a film.
  Undersides also lose the darkening of wet pores.

### Budgets (target | measured), main 248cfaf
- GPU 1600x900, main + 0.3 ms (steadyab, 3 rounds): street_entry +0.029 (noise 0.177), street_overview +0.017 (0.276),
  entrance_approach +0.014 (0.042), qa_gothic_hero_pair +0.011 (0.076), bd_open +0.031 (0.016). Only the last is above its noise.
- BuildScene, main + 0.5 s: 9.60 -> 9.83 s, +0.23 s (medians of 5 interleaved pairs).
- Triangles: +42,754.
- Joint dirt: the filter keeps its mean share, 7.63 %, for pixels of 0.5 to 100 mm (script). The whole door's albedo over distance was
  not measured; `ShadeFrame` itself held 1.4 % on the windows.
- run_tests 28/28, build 0 warnings. spectest covers `RainReach`; no test covers the door's geometry. WARP compile time not measured.

### Look (rounds 1 to 4 of 5, `review/shading/sidebyside/windows/claude-b1` .. `b4`, main in `review/windows/b4/main_*.png`)
Giveaways left:
1. The loggias are so dark at this hour that the lower half can hardly be judged in light; the boards were judged in the albedo view.
2. The handle is a square bow with no rosette, and no hinge or latch shows.

### The modelled rooms' windows, seen from the room (after the look passed, asked for by the coordinator)
The kitchen's and the living room's windows had no frame faces toward the room, so from inside one saw floating lines. The box and
the inner sash now have them (`SIDE_IN`, `MarkRoomSide`: no weather, no snow), +80 triangles.
- Before | after | difference: `review/windows/b5/sheet_*.png`. Channels changed by more than 8: win_room 8.13 %, bd_room 4.45,
  qa_hero_inside 3.36, interior_living 0.74.
- From outside the frame is unchanged, but the picture is not identical: hero_closeup 0.40 %, hero_left 0.45, qa_gothic_hero_pair 0.02,
  bd_full 0.00. The change is on the curtains' edges behind the glass, which now take light from the frame's inner side in the bake.

### Restart point (balcony door)
Door and undersides passed the look at round 4. Lands after trees, washing and panels. Next: stairwell windows 32, canopy tops.

## Ingenuity (balcony doors)
- **Reuse:** `GlazedLeaf` builds windows, fortochkas and doors, so one bead profile serves all three. `JoinerySeed` and `ShadeFrame`
  give the door the window's paint without a new material or scan.
- **Shortcut:** the joints' dirt is computed from six equal boards, not read from the geometry. It breaks if the board count in the
  mesh and `BALCONY_DOOR_BOARDS` ever differ, which is why both read the same constant. The handle breaks closer than about 0.5 m.
- **How did they:** joiners made the balcony door as a tall window sash with a boarded foot, from the same machine profiles. Building it
  that way gave the right stile width by itself: the 545 mm pane of the standard fits the window's 48 mm stile within 1 mm.

## Stairwell windows (row 32), claude-1, 2026-12-21, branch `shading/stair-windows` (stacked on `shading/balcony-door`)

### References
- tomsk_panel_khrushchyovka.jpg (credits above), enlarged: the column over the entrance canopy has dark frames where many flats have white,
  two plain sashes and a centre mullion, no crossbar and no clear fortochka, snow on the sills. **Doubt:** those windows sit level
  with the flats', ours half a floor off; the column is taken for the stairwell only because it stands over the entrance.
- GOST 11214-86 (above): box, sash and bead sections. Whether stairwells had paired sashes was not found; ours stay paired, as before.
- **Estimated:** the division (from one distant photo) and the brown.

### What changed
- Box, mullion and two beaded sashes instead of a cross of 60 mm bars; one brown for a whole stairwell. No beads on the far block.
- The traced inner sash is brown too (`INNER_SASH_STAIRS`). The glass keeps the stairwell's own seed, so its wall paint is unchanged.
- The odd boarded pane now closes a whole sash (12 % of sashes), not a quarter of the window.

### Budgets (target | measured), before = 930192b
- Triangles, no more than before: 684,437 -> 684,421 in the blocks.
- GPU 1600x900, + 0.3 ms (steadyab, 3 rounds): street_overview +0.077 (noise 0.295), street_entry +0.131 (0.173), sw_walk +0.032 (0.150),
  sw_close +0.038 (0.048). All within noise, but all four positive, so a small cost is not ruled out.
- BuildScene not timed. run_tests 28/28, build 0 warnings. No test covers this geometry.

### Look (rounds s1 to s3 of 5, `review/shading/sidebyside/windows/claude-s1` .. `s3`, before in `review/windows/s0`)
Giveaways left:
1. White specks on the mullion's side, on main too (fewer show now). Probable cause, not tested: `LightBRDF` tests only the normal-mapped
   normal against the lamp, so a face turned away from the stair light still sparkles. The fix belongs in lighting.hlsli.
2. No hinges or latch.

### Restart point (stairwell windows)
Waits for the look verdict; rebase on main once the balcony door is merged. Next: canopy tops.

## Ingenuity (stairwell windows)
- **Reuse:** the window's profiles, beads, paint and traced inner sash; `Beads` is now shared by windows, doors and stairwells.
- **Shortcut:** the inner sash is traced in the glass, not built, and the far block has no beads. The first breaks at the frame's edge
  from very steep angles, the second if one walks up to the far block.
- **How did they:** joiners cut one set of profiles for the whole house, and the housing office painted the stairs from one tin. Building
  it that way gave real sashes for 16 triangles fewer than the plain cross.
## Snow on sills, loggia rails and entrance canopies, claude-1, 2026-12-22, branch `shading/sill-snow`

### References
- tomsk_panel_khrushchyovka.jpg (credits above), enlarged (`review/windows/tomsk_stair_crop.png`): snow on nearly every sill, a mound
  thickest in the middle, blunt right at the sill's edge, thinner toward the jambs; a much thicker load on the canopy. Scaled against a
  window of about 1.4 m the caps read as roughly 10 to 15 cm (estimate, one distant photo); the task asked for 3 to 8 cm.
- The wind and the four causes: `roof_shared.h` (sources there).
- **Estimated:** the constants in `LedgeSnowDepth` and the crown's limit of 0.8 of the ledge's depth.

### What changed
- `BuildLedgeCap` (block_roof): one rounded cap of real geometry for a sill, a rail (round on both sides) and a canopy; 16 triangles on the
  far block's sills and rails, about 80 on the main block's sills.
- `LedgeSnowDepth`: the roof's causes on a ledge. The depths it gives are under round c5. A rail under its slab gets only the slanting fall.
- The facade pass places the caps last, on what the residents left free: none under a flower box or on a glazed or used rail; half a sill
  swept where a sash was opened or washing hangs.
- `streettest` skips the caps (`panelSize` > 0) when it looks for street banks.

### Round c5 (coordinator's decision: deeper, and uneven between neighbours)
- About one flat in three is tight and its sill cold; most leak a little, some a lot; a lit room thins the snow further. The spread between
  neighbours comes from that. A sill in its opening catches drift from the wind (`nook`), an open rail does not.
- Crowns by formula, in the middle of a sill, windward: 13.3 cm cold low down, 10.5 near the roof, 8.4 over an ordinary flat, 3.1 over a lit room;
  in the lee 2.2 cold and 1.1 over an ordinary flat.
- Sill caps are domed, slumped against the sash and bulge up to 1.4 cm past the drip edge with an underside. Canopy edges wander about 5 cm
  and have lost one or two bites. The test found the first version of the lip facing the wrong way before any render.

### Budgets (target | measured), round c5 against coordinator/land-snow-a 65b2b56
- Triangles: + 40,000 | +28,420 opaque (1,579,904 -> 1,608,324); 556 caps on sills and rails, 106 broken.
- GPU 1600x900 (steadyab, 5 rounds): street_overview +0.040 ms (4.937 in all; noise 0.389), street_entry +0.051 (0.112), sill_yard
  +0.037 (0.258): all within noise.
- BuildScene, 3 runs each: 9.72, 9.57, 9.89 s with caps; 9.66, 9.62 s and one cold first run (16.83 s) without: no measurable change.
- run_tests 28/28, 0 warnings. rooftest: no cap floats, pierces the sash plane or passes its allowed edge; a swept span is bare; depth
  follows the causes; each with a mutation that must fail. It tests caps on ledges of the scene's sizes, not every cap in the built scene.

### Look (5 of 5 rounds, `review/shading/sidebyside/windows/claude-c1` .. `c5`; beside the photo: `review/windows/c5/sheet_yard.png`)
Giveaways left:
1. From the yard the caps are still thinner than the photo's mounds, though neighbours now differ.
2. Where a sill was swept, the cap ends in a clean slope, and a small wedge can be left at the jamb (`sill_close`).
3. The canopies' snow repeats the scan's dark twig marks.

### Restart point (sill snow)
Waits for the coordinator to land c4 or c5; no further round.

## Ingenuity (sill snow)
- **Reuse:** the roof's causes and wind now also set the snow on every ledge, and one builder makes sills, rails and canopies. The washing
  lines of the facade pass decide which sills were swept.
- **Shortcut:** the caps are fixed when the scene is built, from `[weather] snow`. It breaks if the snow amount ever changes at run time: the
  shader's snow would follow and the caps would not. The far block's 16-triangle caps look angular if one walks up to them.
- **How did they:** nobody made these; the wind loads the windward sills, the wall shades the lee ones, a leaky window melts its own, and
  whoever opens a sash sweeps half. Each of those is a cause in the code; only how leaky a window is, and which flats aired, is drawn at random.

## Phase 2b: walked floors (steps, landings, loggias), claude-1, 2026-12-19

Roofs are not started yet. This section covers the walked floors.

### References
- `review/shading/refphotos/moscow_i-515_entrance_door.jpg`, https://commons.wikimedia.org/wiki/File:Moscow_Geroyev_Panfilovtsev_str_29k2_House_Entrance_2026-04-21_7735.jpg
  (CC BY-SA 3.0, Mike1979 Russia). Precast steps of a 1967 I-515/5 block. What it showed:
  - steel angles cast into the middle nosings, painted yellow and rusted, with the concrete spalled behind and below them;
  - bare nosings at the foot and at the landing;
  - cheek walls painted to match the plinth;
  - a round pipe handrail on posts set into one cheek;
  - grey treads with grit in the corners.
- EPA, *Reducing Urban Heat Islands: Cool Pavements* (2012): fresh concrete has albedo 0.35-0.40, aged concrete 0.20-0.30.
  This is the cited range for `[material.tread]` (0.20-0.40). The tread scan's linear mean is 0.094, so it is tinted about 3x.
- SNiP 2.08.01-89: handrail height 0.9 m.

### What changed
- **Shading:** `shaders/roof_floor.hlsli`.
  - `ShadeTreadScan` samples set 18 `concrete_floor_worn_001` and set 2 rust on the angles.
  - `TreadWear` derives polish, a tracked film, and grit from set 19, all from the one footfall field.
  - `TreadSteel` gives yellow paint over rust, worn to bare steel by footfall on the top and by knocks at the ends.
- **Hooks:** `MAT_TREAD` 29, `[material.tread]`, and in `ApplySnow` `want *= TreadSnowKeep(...)`, which thins the snow
  on the walked line.

### Verification
- **run_tests:** 26/26, including the new rooftest (geometry track). albedotest has 0 failures with the asset root, and the
  tread lies within the cited range.
- **GPU** at 1600x900, perfab, 5 interleaved runs, r6 against main 38b3e61:

  | View | Delta |
  | --- | ---: |
  | `rf_steps_3` | +0.139 ms |
  | `rf_nosing_3` | +0.052 ms |
  | `qa_gothic_canopy_top` | +0.015 ms |
  | `entrance_approach` | +0.030 ms |
  | `street_overview` | +0.134 ms |

  The budget is +0.3 ms. The data is in `review/shading/sidebyside/roofs/r7/perf_r6.json`.
- **Not measured yet:** tread mean albedo at 2/10/30 m.
- **Look gate:** 7 rounds; sheets in `review/shading/sidebyside/roofs/r1`..`r7`. I went past the 5-round stop: r4-r6 were
  three failed fixes of one giveaway, the angle's scan. Set 10's rust streaks are longer than the 5 cm leg and read as a
  barcode in every orientation; set 2 fixed it in r7.

### Round 8 (the coordinator's five giveaways)
1. **Bare steel:** abraded steel is now bright grey (0.56) and rough (0.62), not a near-black mirror of the ground. Rust
   stays in the scan's pits.
2. **Handrail:** a 12-sided pipe on 10-sided posts. It is now `MAT_TREAD` kind 3 (`TreadRail`) with u along the pipe: one
   ochre film over rust, rubbed to polished steel on top where hands slide, most near the foot. `ShadePaintedMetal`'s
   world-space chips had made bands round the thin pipe; that file is the street track's and was not changed.
3. **Snow on the walked line:** `TreadSnowKeep` now saturates at footfall 0.3, and `ApplySnow` greys what is left
   (slush ≥ 1 - keep). The line is trodden grey or bare. Snow stays toward the step ends, and as patches about 0.6 m off
   the axis, where footfall is about 0.1.
4. **Cheek walls:** `VF_FACADE` puts them on the plinth's own scan and peeling paint (`BuildingCastConcrete`).
5. **Tread mean albedo, exact through the post chain:**
   - Method: `review/windows/albedo_exact.py`, with five builds forcing the tread concrete to 0, .25, .5, .75 and 1.
   - Views: `tread_d2`, `tread_d10` and `tread_d30`, the entrance_3 landing at 70° down.
   - Result (luminance): 0.2729 at 2 m, 0.2739 at 10 m, 0.2737 at 30 m. The spread is 0.4 % (budget 2 %), within the
     cited 0.20-0.40.
   - Renders: `review/shading/sidebyside/roofs/r8/albedo/`.

Sheets: `review/shading/sidebyside/roofs/r8/`.

**Cheek walls, final (r8c).** The cheeks carry `VF_FACADE` with the band marker. `ShadePanelScan` now decides
"band" through `IsFacadeBand` (shader_shared.h), the predicate geomtest also uses. The cheeks take the plinth's band
path: its scan and peeling paint. Confirming render: `review/shading/sidebyside/roofs/r8c/sheet_rf_steps_3.png`. That
is one render, not a new round.

GPU: the round-8 5-run perfab was disturbed (3-5 ms spread on one view), so r6's +0.139 ms maximum stands until the
pre-landing re-time on a quiet machine.

### Restart point
The steps are reported to the coordinator after round 8. Next is the roof: measure the bare fraction from above in snow
first, then set 17 on MAT_ROOF and the membrane, parapet, drain, exit and vent geometry.

## Phase 2b: roof snow from its causes (claude-1, 2026-12-19)

### References
- `spb_roofs_from_above_winter.jpg` (St Petersburg, February 2022, CC BY-SA 4.0, Nikolai Bulykin). The building type is
  not verified, but this is about snow on a flat roof. A luminance crop of the near flat roof gives bare 33.5 %,
  transition 15.5 %, snow 51.1 %: the target comes from this photo, not a guess. What it shows: drifts along the
  parapets and behind the roof boxes, the open field scoured to grey strips, and no hard edges.
- Moscow wind: a sodar record 2004-2014 (Russ. Meteorol. Hydrol. 2015, doi 10.3103/S1068373915100015) shows a stable
  south-westerly mode, with easterly flow only in Siberian-high spells. `SCENE_WIND_TO` in `roof_shared.h` is the
  scene's one wind.
- Drift geometry: SP 20.13330.2016 annex B and ASCE 7 7.7-7.8 (drift width w = 4 hd).

### What changed
- **Shared functions** (`roof_shared.h`): `SnowDepthFromCauses(shelter, exposure, melt, wear)` and
  `SnowCoverFromDepth(depth, grain)`.
- **Baking** (`block_roof.cpp`): the roof bakes its causes per 0.5 m vertex: parapet lee and windward drift,
  machine-room and stack lee, and melt rings round the warm vent stacks.
- **Snow shader** (`ApplySnow`): it reads the baked depth instead of the cover noise. Ledges at roof height (caps,
  lids) get a scoured crust, thin snow greys, and the roof's height blend is softer, so edges feather.

### Rounds (bare / transition, from above, albedo crop; reference 33.5 / 15.5 %)
| Round | Change | Bare | Transition |
| --- | --- | ---: | ---: |
| main | cover noise | 57.0 % | 2.3 % |
| roof1 | causes | 0.1 % | 1.5 % |
| roof2 | shorter drifts | 8.2 % | 2.2 % |
| roof3 | stronger scour, thin grey | 10.3 % | 2.2 % |
| roof4 | 1.2-5 cm hides | 15.4 % | 2.4 % |
| roof5 | soft blend, scour 5x | 12.3 % | 3.1 % |

| roof6 | set 17 + shape (scour band, stack drift, 0.5-1 m melt rings, walked lines) | 12.9 % | 4.3 % |

**Target corrected after round 5 (claude-2):** the cropped near roof in the spb photo is a pitched standing-seam metal
roof, where snow slides off between the seams. The flat roofs in the same photo are almost wholly white. The target for
a flat bitumen roof in late winter is 5-15 % bare: a feathered scour band at the upwind parapet, small melt rings at the
warm stacks, and the walked line to the exit. Round 6 meets it at 12.9 %. A known miss: the band's edge shows the
0.5 m bake grid as steps from above. A finer grid or a per-pixel cause evaluation would fix it.

**Set 17 on MAT_ROOF:** tarred_gravel at a 2.2 m tile. The scan's own mean is (0.053, 0.046, 0.038), dark and warm
from the binder stain. It is tinted to a neutral 0.10, inside a 0.05-0.15 range that runs from the asphalt binder
(fresh 0.04, worn 0.12, Lagarde) to a light mineral dressing. albedotest: 0 failures.

Before round 6: the bare fraction converged, but at about half the reference, and the transition stays low. Part of the reason: the
reference's bare roof is light metal sheet, so its luminance classes don't map onto our near-black bitumen. The
tarred-gravel scan (step 2) changes the bare albedo. Renders are in `review/shading/sidebyside/roofs/roof1`..`roof5`.

## Ingenuity (phase 2b, walked floors)
- **Reuse:** one footfall field (`src/shared/roof_shared.h`, compiled as both C++ and HLSL) drives:
  - the geometry: dish depth, chip size, spall depth;
  - the shading: polish, the tracked film, grit, angle paint wear;
  - the snow: `TreadSnowKeep`.

  Every walked surface (block porches, the street porch, loggia floors) reads it through the panel attributes, so the
  wear sits where people actually walk.
- **Shortcut:** the bare-steel colour and the paint colour are constants, not scans, and the rust scan's occlusion
  stands in for a height map that set 2 does not ship. This breaks within about 30 cm of a nosing: the paint edge
  follows rust pits rather than a measured film thickness.
- **Reuse (roof snow):** "cover from causes" is one function pair with the causes as inputs. The roof bakes shelter,
  exposure and melt from its parapets, rooms and stacks. The ground snow, which still uses the camouflage noise
  (claude-3's), can call the same functions with the building's lee, the walked paths and the trees. Drift depth is a
  physical depth in metres, so it can later raise drift geometry or POM too.
- **How did they:** the reference photo was read closely: angles only on the middle nosings, spalling behind the leg
  caused by rust jacking, paint gone where feet land. The chip and spall geometry is built from those causes, not from
  noise alone. rooftest checks that wear peaks on the walked line, and a uniform bevel fails it.

Task log for the coordinator

- 2026-12-19 7:55 PM CT · claude-1 · shading + geometry · walked floors r7: MAT_TREAD, footfall-driven nosings, painted angles, snow keep · 26/26 tests · max +0.139 ms GPU at 1600x900 (r6), BuildScene +0.37 s, tread albedo spread 0.4 % at 2/10/30 m · `docs/agent-reports/shading.md`

## Ground snow from its causes (2026-12-21, claude-3, branch `shading/ground-snow`, lands in a coordinator PR)

The contract was approved by claude-2 at 2:43 AM CT (inbox). The old ground cover was `SnowNoise(xz * 0.8) * 0.62 + (1 - ao) * 0.55 +
bias`, and it is gone for the ground: every `VF_GROUND` pixel now reads its depth from a map baked from named causes.

### References
- On disk `review/shading/refphotos/spb_roofs_from_above_winter.jpg` (St Petersburg, February 2022, CC BY-SA 4.0): the yards are
  a near-continuous white with the lawns untouched. In the parking area the curved tyre lanes are packed grey with white
  between them, and the ground under the cars is bare. No blotches at any scale. This is the reference for the "from above"
  sheet and for the cars.
- Winstral, Elder & Davis 2002, "Spatial snow modeling of wind-redistributed snow using terrain-based parameters",
  J. Hydrometeorology 3:524: the Sx upwind-shelter index (the steepest upwind obstruction within a search distance, over a
  window around the wind). Sx > 0 deposits and Sx < 0 scours. It is used here as written, on a height field of the scene.
- O'Rourke, "Snow drifts at roof steps", STRUCTURE Aug 2021
  (https://www.structuremag.org/wp-content/uploads/2021/07/282108-C-StructuralLoads-Orourke.pdf): a trapped (horseshoe) vortex keeps
  the base of a windward face bare, and the drift peaks about one step height upwind. That gives the windward-foot scour strip.
- Tabler 2003, "Controlling Blowing and Drifting Snow with Snow Fences and Road Design"
  (https://www.esf.edu/willow/documents/Tabler2003-ControllingBlowingandDriftingSnow.pdf): equilibrium drifts of 12 H upwind and
  30 H lee, for 50 % porous fences only. Solid blocks in a yard are limited by snow supply, so the search is capped at a 25 m
  fetch and faded out. That cap is my choice, stated here.
- Turku Energia, "Report a fault in the district heating network"
  (https://www.turkuenergia.fi/en/heating-interruptions/report-a-fault-in-the-district-heating-network): a bare patch in
  otherwise snow-covered ground marks a district-heating line, whose water is hot enough to melt it. The Belarus
  energy-inspection memo (glusk.gov.by, energo-info7) adds steaming and water at the surface over underground mains. I have
  no photo of a teplotrassa melt line yet; a Commons search list goes to the coordinator.
- SNiP 2.04.07-86 (Teplovye seti): channel-laid mains under a yard with at least 0.5 m of cover (the `[path.heating_main]`
  limits).

### What changed
- Hooks (`e4bcaad`): `SLOT_SNOW_GROUND` 27, `VF_GROUND` 8192u, `FrameConstants.snowMapX0/Z0/CellsPerM` in the former pad floats,
  `SceneGeometry::SnowGround`, `SnowDepthUnderCover`, and `Renderer::UploadSnowGround`: one function with one call at the end
  of `UploadScene`. The engine files touched are `renderer.cpp` and `renderer.h` only.
- Bake (`4d620af`, `src/geometry/street_snow.*`): a raster of the opaque, outdoor meshes from above at 0.25 m over the ground
  extent (796 x 1170). It gives Sx along `SCENE_WIND_TO` (five rays over +-12 deg, 25 m, faded), the windward-foot scour, plinth
  melt, heating mains, wear (shovelled paving 0.85, ploughed asphalt 0.75, walk paths, worn walkways, one desire line per
  entrance where the paved way is a fifth longer), cars and cover. The causes pass through `SnowDepthFromCauses` and then
  `SnowDepthUnderCover`, and are packed as RGBA8 with box mips (4.74 MB).
- Shader (`41eec93`, `SnowGround` in `snow.hlsli`): depth = r x 3 x `SNOW_FALL_DEPTH_M` x snow amount. Cover comes from
  `SnowCoverFromDepth` with the ground scan's hollows (1 - height) as the grain, so thin snow lies in the hollows first. Wear
  blends to packed snow_03, melt to wet slush, and wind brightens a drift and crusts scoured snow. The normal is tilted by the
  depth's slope. The bank's foot reads the same depth.

### Verification
- run_tests 26/26. streettest §13: lee/windward per block, wind 1.00/0.44 and 1.00/0.35, depth 2.71/0.29 and 0.91/0.70. Windward
  foot wind 0.28. Cars: 5 bare, 2 moved. Three heating mains are bare. §10: two builds bake identical maps. Every §13 rule
  has a mutation. snowtest §6-7: cover monotone, a 1.9 cm narrowest ramp, hollows first, mains bare, a trodden line keeps
  snow, plus a grep check that SnowGround has no noise and no AO. Each has a mutation. 20/20.
- Bake time alone (geomtest/streettest log): 0.24-0.31 s, of which raster 0.10, wind 0.06-0.11, combine 0.01.

### Rounds 5 and 6 (2026-12-21)
- **Heating main (r5).** The r4 note about a non-ground surface at x = 0 was wrong. A probe of the mesh shows only `VF_GROUND`
  asphalt there and the map holds melt 0.95: the band was the main itself, shaded too evenly. Now meltwater stands in the
  asphalt's hollows as a flat film, the thaw is wider, and snow_03's relief breaks the rim into islands.
- **A desire line that reads from the yard (r5).** The older lines cross `yard_walk` side-on at 16 m and shrink to about 3 px.
  The bake now finds the garage row in its raster and runs one line to it from the end of an entrance's paved spur, bent
  round what stands on the ground (21.5 m, 0.9 m wide, packed snow). It is a `desire_line` LayoutPath, so layoutcheck proves
  it clear. The route is inferred from the layout; no photo of this yard type shows such a line yet.
- **The 2 m tile (r6).** Both scans lose what repeats with the tile (`SnowScanDropTile`, claude-1) and so do their heights.
  `review/shading/ground-snow/autocorr.py`, luminance autocorrelation at 2 m minus the mean at 1.6 and 2.4 m, x / z: r5 +0.413 /
  +0.343, r6 +0.030 / +0.004, main +0.002 / +0.009.
- **BuildScene**, 5 interleaved pairs: median 9.506 s main, 9.898 s branch (+0.39 s, budget 0.5). Pair deltas +4.93 (the first,
  an outlier), +0.29, +0.48, +0.39, +0.43 s.
- **GPU**: r6 against main, 7 interleaved runs, 1600x900: **the 0.3 ms budget is not proven.** The card changed clock state between
  runs (the shadow pass is the same work in both builds and reads 0.22-1.42 ms), so the raw medians mean nothing: street_entry
  +0.112, street_overview -1.376, street_sidewalk +1.539 ms. Only runs with equal shadow times compare: street_entry +0.122 ms
  (3 and 4 runs), street_overview +0.029 (1 and 3 runs), street_sidewalk had no such pair. One steadyab run after the rebase
  decides it (street_entry, street_sidewalk, street_overview, yard_walk).
- **Known misses.** Lee drifts have no volume (brightness and normal only). The moved cars' packed rectangles sit on ploughed
  asphalt and barely show. r6 smooths snow_03's trampled marks on shovelled paving, and snow_02's narrow cracks stay as faint
  relief within a few metres. The heating rim still uses the raw scan height, so its islands repeat every 2 m along the line.
- **Task log line:** 2026-12-21, claude-3, ground snow from its causes: baked depth map, heating mains, desire lines, no 2 m tile.

## Wall panels: four crops, wandering seams, foot wear on every storey (claude-2, then claude-3, 2026-12-21, branch `shading/panel-repeat`)

**Fault 1, a repeat inside one panel.** The concrete skin scan is 2.2 m square and a panel 3.0 x 2.8 m, so the panel in the hero view carried the same bolt holes and crack left and right of its window. The first fix (claude-2) laid two crops in a checkerboard. It had two faults of its own: its level seam ran at mid-height on every panel and cut vertical cracks off on one line (`panel-repeat/foot_wall2m.png` (883,337), `foot_high10m.png` (1056,518) and (1161,512)), and one scan size sideways and up landed on the same crop again. An earlier version of this section said a crack ends at a ridge there; at those places it did not.

**Now** two seams cut a panel into four quarters, each its own crop (`PanelHalves`, `PanelSeam`, `weathering.hlsli`).
- Each panel has its own seam heights and the seams wander, so cracks end at different heights. The wander is whole waves per 2.2 m: a step of one scan size sideways then never changes both halves at once.
- The crops cross by a fade over 24 cm, weighted by relief, so a crack thins out.
- A panel's bare wall is larger than one scan, so some of it has to repeat. The shifts were searched on a 10 cm grid with the openings cut out. Bare wall that repeats on a window panel: one crop 3.12 m2, checkerboard 1.94-1.97, now 1.34 with straight seams and at most 1.47 over 256 seeds. The floor is 1.16.

**Fault 2, wear at the foot of the ground floor only.** Splash and frost wear a panel most at its foot. The code measured that foot from the street, so no upper storey had it. It now uses the height inside the panel. Judged by claude-3: mean brightness at the foot of storey 2 falls gradually to 0.985-0.99, ground floor unchanged, no band at the storey lines.

**Verification.** `albedotest` (`TestPanelCrops`, 256 seeds): seams stay where one scan size always crosses them, repeat every scan size, differ between panels; no crop shows twice one scan size apart, diagonals included; repeated wall at most 1.7 m2. Four planted faults (a level shift, a wave that does not close, too wide a range, one height for all) each fail it. run_tests 28/28. Pictures: `review/shading/panel-join/`, `old_` (main a6d8b5d) and `new_` from one exe, only this shader differs. Fault 1's new joins were built by claude-3 and wait for claude-2's look.

**GPU cost**, RTX 5070, 1600x900, steadyab, 6 rounds, against main: hero_closeup +0.122 ms (noise 0.069, budget 0.15), entrance_approach +0.025 (noise 0.188, so not told apart from zero). A first version with four inlined fetches and hashed noise cost +0.160 and +0.258; one loop and three sines per seam replaced it.

**Limits.** 1.3-1.5 m2 of a window panel still repeats, and 3.6 m2 of a blank one: only a larger scan ends that. Where a crack crosses a seam it still ends there, faded. Only walls on the cast-panel path have this (`set == TEXSET_PRECONCRETE && !band` in `ShadePanelScan`); bands such as the plinth keep one crop.

- **Task log line:** 2026-12-21, claude-2 and claude-3, wall panels: four crops with wandering seams, foot wear on every storey, +0.12 ms hero_closeup.

### Ingenuity (wall panels)

- **Reuse:** `PanelSeam` and `PanelHalves` are compiled by the shader and by the test, so the test checks the layout that is drawn.
- **Shortcut:** crops of one scan instead of a larger scan. It breaks on a blank panel, where 3.6 m2 repeats at a shifted place, and a sharp eye can find the same bolt hole twice.
- **How did they:** texture bombing and hex tiling blend random crops everywhere and pay in every pixel. A panel has known edges and a known window, so the shifts can be searched once and most pixels read one crop.

## Snow finish, group A: yard and street (claude-3, 2026-12-21 and 22, branch `shading/snow-finish`; spans shading and street files, lands in a coordinator PR)

- **The faceted mound in yard_walk** was not a snow heap but an earth mound (`BuildMound`, 12 sectors, flat facets), and only what lay within 0.3 m of the ground took the baked snow. Mounds are smooth swells now, wholly under the one sheet; `IsGroundVertex` takes earth up to 0.56 m. Desire lines go round them (layoutcheck failed until they did).
- **The black line round the playground** was the side of its 3 cm raised earth patch. Ground steps carry their height (`kGroundStepFace`), and snow deeper than the step buries them. A first guess, the skirts between ground classes, was wrong for this line; they carry the mark too.
- **Trodden lines** showed bare soil because the map counts wear as snow removed. Feet compact it: 70-150 kg/m3 new, 370-560 compacted ([review of compressed snow mechanics](https://vtechworks.lib.vt.edu/bitstream/10919/113811/1/Manuscript_Review%20of%20Compressed%20Snow%20Mechanics_final-1.pdf), read through a search summary, not in full). On earth the shader keeps 0.4 of the depth, a figure picked between those densities, not measured. The trampled scan's relief breaks the edge. No photo of a trodden line in such a yard was found: the look is unreferenced so far.
- **Where the lines run:** each entrance's line takes the shortest way over the snow raster (`WalkRoute`, street_snow.cpp) that keeps 0.55 m from posts, trees, mounds and snow stores; it steps over what is lower than 0.25 m (kerbs, slab edges). The lines are layout paths now, so layoutcheck proves them clear, all but the last 1.8 m at each end (porch, goal). The first version lost every line at the porch steps and all 28 tests passed; streettest now wants at least three.
- **Boot prints** (`SnowPrints`): 28 x 10 cm, along the line. The direction is where log(wear) bends most, which for bell-shaped wear is the same from the line's middle to its edge; the plain second derivative turned the edge prints outward. Nine reads of the snow map, only on trodden earth and only where a pixel covers under 5 cm. They turn left or right at random, not in a true stride.
- **Kerbs:** a 0.15 m stone is narrower than the map's 0.25 m texel and took the wear of the paving beside it. Its top is marked (`kKerbTop`) and puts most of that snow back, a little differently per stone.
- **The heaps at the drive mouth** were 1.6 m domes. They are ridges off the blade's end now (`Pile::low`): 0.36 and 0.42 m high, 4 m long, ends running out, grit on the flanks. A third heap stood on an existing bank and is gone. The turning-area heaps have a slumped foot. Every bank on deep snow has later snow drifted against its foot.
- **Checks:** streettest: no triangle of earth is only partly under the ground's snow (mutation: the 0.3 m limit); foot lines exist and are worn along their length. snowtest: both marks are the same number in shader and scene; ApplySnow returns the ground's snow before its own noise.
- **Pictures:** `review/shading/snow-finish/`, a1_old_ (main 248cfaf) to c4_.
- **Cost against main 3941a76** (RTX 5070, 1600x900, steadyab): street_overview +0.03 ms over 14 rounds (median of the round-by-round differences +0.05; limit 0.1), street_entry +0.12 (slower in every round), street_sidewalk, qa_gothic_canopy_top and yard_desire_line within 0.02 over 6 rounds. The tool's worst-case noise (0.07 to 0.41 ms) is larger than every one of these, so it calls them "within noise". BuildScene 8.78 to 8.88 s in one run (limit +0.5 s); 9,500 triangles fewer; scene.ps.cso 252,016 bytes (main 249,304, limit 275,000).
- **Limits:** no photo of a trodden line or a spilled ridge in such a yard was found, so both looks are unreferenced. The ends of a line are not proved clear.
- **Task log line:** 2026-12-22, claude-3, snow finish group A: trodden lines with boot prints that go round posts, snow on kerb tops, low ridges for heaps, mounds and ground steps under one sheet.

### Ingenuity (snow finish, group A)

- **Reuse:** the raster that bakes the ground's snow also finds the way for `WalkRoute`, and the same lines feed the wear map, the boot prints and layoutcheck.
- **Shortcut:** the prints are random cells turned along the line, not steps. It breaks from close up, where no left-right stride can be followed, and at sharp bends, where the prints fan out.
- **How did they:** games often stamp footprints as decals or into a deformation texture as characters walk. Nobody walks here, so the direction comes out of the wear map that exists already.

## Snow finish, group B: cars, roofs, flat tops (claude-3, 2026-12-22, branch `shading/snow-finish-b`; spans shading, scenery and street files, lands in a coordinator PR)

- **Flat tops** (garage and kiosk roofs, benches, plinth steps, the carousel's deck) used a noise threshold, which read as camouflage. In `ApplySnow` every flat top in the open now carries the fall by depth, as the block's roof does (`flatTop`): 0.75 to 1.15 of the fall at the metre scale, none under cover (baked sky view). It lies nearly level over a sag: each garage roof sags on its own, and the slope that flips at every party wall drew stripes. One rule, no list of props. The carousel's snow is a real slab with a rounded rim.
- **Cars:** `SnowFromField` gives a car that stood through the fall 6 to 10 cm instead of 3 to 9, uneven at the hand's scale; slivers beside the pillars are gone and the rim no longer follows the 6 cm grid in steps. Same triangle counts (the largest car 29,902, limit 30,000). `SnowOnCar` shades it from the snow scan instead of nine octaves of noise.
- **Turning-area heaps** are low ridges like those at the drive mouth. The dome code (`Pile::corner`) is gone. The hard vertical line on one heap went with it; its cause was not found (a render with the sun moved came after the change and shows no line either).
- **Boot prints** have a sole's outline: blunt ends, a waist, a narrower heel. No extra reads.
- **Checks:** run_tests 28/28; layoutcheck keeps the refuse truck's turn clear of the new ridges. No test looks at the shape of the car snow or the flat-top rule: both were judged from pictures only.
- **Pictures:** `review/shading/snow-finish/`, d0_ (before), d2_ (after).
- **Cost against coordinator/land-snow-a** (RTX 5070, 1600x900, steadyab): over 6 rounds street_overview +0.07 ms (noise 0.39), street_entry -0.13 (0.29), street_parking -0.11 (0.15), yard_from_above -0.13 (0.21), yard_walk -0.14 (0.14). Only yard_walk is outside the noise. BuildScene 9.19 to 8.61 s in one run, so no cost seen; 328 triangles more; scene.ps.cso 253,304 bytes (252,248 before, limit 275,000).
- **Limits:** snow on roofs, benches and plinth steps has no thickness at the edge. Bins, tyres and swans are left to street/bins-swans. No reference photo was found by search; the look is unreferenced.
- **Task log line:** 2026-12-22, claude-3, snow finish group B: car snow as an uneven slab, one depth rule for every flat top, low ridges in the turning area.

### Ingenuity (snow finish, group B)

- **Reuse:** the block roof's depth rule (`SnowCoverFromDepth`) now covers every flat top, and the car's own height field gives its snow.
- **Shortcut:** `flatTop` is shading only. It breaks at an edge seen from the side, where a garage roof shows white paint and no thickness.
- **How did they:** many games paint snow on by the normal's direction and a noise mask, which is what stood here before; depth gives one amount that agrees from ground to roof.

## Black specks in the snow (claude-3, 2026-12-22, branch `shading/canopy-specks`)

- **Seen:** single black pixels scattered over the snow on the entrance_2 canopy, viewed at a low angle.
- **Cause:** the ice glints. `SnowGlints` gives a pixel a mirror coat with a tilted facet. A facet turned nearly edge-on to the eye reflects everything (Fresnel), so the coat hid the snow under it and mirrored the dark wall. Shown by switching the glints off: the specks go. Not the cap's triangles, its ao, z-fighting or a NaN.
- **Fix:** a facet covers the pixel by its projected area, dot(facet, V) / dot(N, V), at most 1. All snow with glints gets it.
- **Counts** (pixels at least 15 levels darker / brighter than the same frame without glints, before to after): canopy from 1 m above 2,432 to 191 / 164 to 161; canopy at a low angle 767 to 169 / 25 to 19; loggia rail 60 to 1 / 6 to 6; yard_walk 81 to 0 / 32 to 31; street_parking 150 to 12 / 57 to 31.
- **Limits:** the 169 left at the lowest angle are faint and show only enlarged. street_parking loses about half its few bright glints. GPU cost not timed: one normalize and two dots a glint pixel; scene.ps.cso 261,964 to 262,956 bytes. No test covers it.
- **Pictures:** `review/shading/canopy-specks/`: base_ (before), off_ (no glints), fix_ (after).
- **Task log line:** 2026-12-22, claude-3, black specks in the snow: glint facets seen edge-on no longer hide the snow.

## Snow after the final walk (claude-3, 2026-12-22, branch `shading/walk-snow`; street, scenery and shading files, lands in a coordinator PR)

- **Street banks:** one low ridge (0.3 to 0.5 m planned) instead of a row of domes: a long flat slope to the lawn, the crest at 0.7 of the width, a cut face to the road, broken slabs on the crest and the road side, ends running out over 2 to 3 m. The crest dips but reaches the ground only at a crossing. Spray and grit stay on the road side. The shovel-cut end, which looked like a sawn pipe, is gone from the code.
- **The slabs and the mesh:** their steep sides drove the curvature-spaced grid to 1.23 million triangles. The grid now follows the shape without slabs and samples them every 0.145 m across and up to 0.22 m along; a vertex whose normal points past one of its faces takes the mean of its faces.
- **Corner heaps at the drive mouth:** removed (claude-2). Their blue-grey side with a drawn outline was the low sun, not the colour: it stands 9 degrees high, so a steeper slope facing away loses it at once (`dbg_sun.png`, the scene without lamps).
- **Flower beds:** the paving's shovelling reached the beds through the 0.25 m map, and trodden earth gets boot prints. The beds' earth carries a mark (`kBedEarth`) and keeps its own snow. snowtest checks that shader and scene agree on the mark.
- **The bright path in w_kiosk** is the low sun mirrored by the snow, not a lamp: the camera looks toward its azimuth. The snow's f0 at 0.018 (ice) instead of 0.04 made no visible difference and was dropped.
- **Test:** streettest fails a bank whose crest 0.3 m from an end is over half its height. The old shape was not run against it.
- **Measured:** run_tests 28/28; against 9d0fadc over 8 rounds: street_overview +0.008 ms (noise 0.585), street_entry -0.005 (0.139), street_sidewalk +0.019 (0.260). 1,640,092 triangles against 1,637,100; BuildScene 9.44 s against 9.41 s in one run each.
- **Limits:** at the shipped grid the slabs are soft lumps, not sharp blocks (`w3_x_bankend.png` shows them at 1.2 million triangles). No loose lumps lie beside the bank. No reference photo was used; the shape follows claude-2's description.
- **Pictures:** `review/shading/walk-snow/`: w7_ is the final state, w1_ to w6_ the steps, `review/walk/` before.
- **Task log line:** 2026-12-22, claude-3, street banks as one low ploughed ridge, corner heaps removed, no boot prints in the flower beds.
## Window glare (claude-1, 2026-12-22, branch `shading/walk-interior`; lands in a coordinator PR)

White glare on panes (`street_porch`, ground-floor windows, the loggia pane in `qa_hero_grazing`) was the sun: `[sun]` stands
behind overcast and is the light of a whole bright cloud region gathered into a 0.27 degree disc. Panes mirrored the disc itself
and the grime spread it, while the sky picture they also mirror already holds that light. The sun highlight is gone from
`ShadeGlass` and `ShadeTransparent`; lamps, the mirrored sky and the sun's light on pane dust stay. Breaks if the scene
ever gets a clear sky with a visible sun: the panes would then miss its glint. GPU: within noise. Coordinator: PASS.
