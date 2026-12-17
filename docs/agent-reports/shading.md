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
  - Old drawn glass has a low-frequency waviness that is stronger vertically. It perturbs both the reflection normal and the interior ray.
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

## Ingenuity

- **Reuse:** one value, `g.age`, drives all six weathering effects in `weathering.hlsli` through per-location reveal thresholds. Raising it grows stains in correlated patches, and lowering it reverses them exactly, so any system that moves `age` (the Director's age clock, the `[`/`]` keys, a future rewindable weather clock) re-weathers the whole estate consistently. The closed-form height-fog optical depth and lamp-halo integral in `sky_fog.hlsli` serve both the scene and sky passes.
- **Shortcut:** ordinary windows show interior-mapped rooms (`interior.hlsli`), not geometry. That is the owner's "drawings on windows": it breaks up close and at grazing angles. The hero flat therefore became real geometry (`VF_REAL_INTERIOR`), and the other hundreds of windows stay mapped, on purpose, for the frame budget. Point lights are unshadowed, except the one lamp slot, so a light whose range crosses a wall can light the ground outside.
- **How did they:** lamp halos in fog are exact single scattering, `(atan((a1−s0)/h) − atan((a0−s0)/h))/h` per light inside its range sphere, with no ray marching. With 26 lights the whole scene pass, halos and the three point-light loops included, measured 0.84 ms at 1280×720 on the RTX 5070 (HANDOFF baseline).
