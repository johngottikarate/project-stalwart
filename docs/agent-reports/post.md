# Post track report (HDR bloom)

Status: done 2026-12-18 01:15 CT (account claude-1). Reference-style bloom blend (owner decision 1) built: MSVC /W4
0 warnings, DXC clean, tests 17/17. Captured and timed against the old blend on the same tree (below).

## Reference-style blend (2026-12-18)

The owner chose the reference look (`review/owner-2026-12-17/README.md`, "Owner decisions" 1): a faint, even glow
from a blurred copy of the whole picture instead of a strong glow from bright pixels only.

**What changed**

- `src/shared/post_bloom.h` (new, HLSL and C++): the one blend factor `POST_BLOOM_BLEND` (0.04), the level weights
  (0.55 quarter + 0.45 sixteenth, summing to one), the firefly weight, and `PostBloomComposite` (the lerp) and
  `PostBloomContribution` (what is blended in). `post.hlsl` reads `POST_BLOOM_BLEND` once into `k` and passes the
  same `k` to the composite and to `--debug-view bloom_only`, so the two can never disagree.
- `shaders/bloom.hlsl`: the bright pass (threshold 0.9, knee 0.6, `BrightPart`) is gone. The first downsample now
  averages the whole exposed HDR picture. The tent downsample is unchanged.
- `shaders/post.hlsl`: `c += 0.64 * bloom` with its luma roll-off (`BLOOM_STRENGTH`, `BLOOM_ROLLOFF`,
  `BLOOM_HEADROOM`) is replaced by `c = lerp(c, bloom, k)` in exposed linear HDR, before the tone map, as in the
  references. The cubic B-spline reconstruction (`SampleBloom`, four bilinear reads per level) is unchanged.
- Firefly weight: off (`POST_BLOOM_FIREFLY` 0). A simulation of the first downsample
  (`review/post/blend/firefly.py`, 64x64 image, background 0.05) showed that the old 0.25 weight keeps flat regions
  exact but removes 14 % of the light of a 1 px source, 70 % of a 4 px source and 35 % of a 16 px source at exposed
  luma 50 (at luma 5: under 2 % for 1-2 px, 12-15 % for 4-16 px). So it damps every small lamp, not just single-pixel fireflies, and the blend would
  stop conserving energy. Without it the downsample passes 1.000 of the energy for every source size. Fireflies need
  no damping at this strength: a firefly's glow is now 16x fainter than under the old 0.64x add, and the
  overlapping tent already keeps a moving source's energy constant across texel boundaries.
- `data/scene.cfg [post] bloom_blend = 0.04`: the tunable, documented. The engine reads it (contract request 1, done
  by the coordinator 2026-12-18) into `FrameConstants.bloomBlend`, clamped to 0..1, with `POST_BLOOM_BLEND` as the default.

**Debug views**

- `--debug-view no_bloom`: `k` = 0 in effect, the scene alone. Byte-identical to the old `no_bloom` on the same tree.
- `--debug-view bloom_only`: `k * bloom`, tone-mapped and encoded on black: exactly the light the lerp blends in.
  (The lerp also takes `k * scene` out of every pixel; that part is not shown.)
- `--debug-view off`: `lerp(scene, bloom, k)`.

### Reference-style blend: verification (2026-12-18, RTX 5070)

**posttest (CPU).** 68,656 checks passed in 3.309 ms in the full suite (18/18, zero /W4 build warnings). It checks the shared composite, tent and cubic B-spline
normalization, flat-field preservation, and impulse energy across sub-pixel phases on the exact 4:1 grid. The
33-to-8 axis counterexample gives 1.03125 for a unit edge impulse, so the exact-energy claim is limited to the
4:1 grid. The config check uses the real INI parser and mirrors the engine clamp and shared default because
`ReadEngineSettings` is linked into the app rather than the tools' core library.

**Method.** The same tree in two builds: `build-post` (this change) and `build-post-base` (the same exe and shaders,
with the a8fa2d0 `bloom.ps`/`post.ps`; their bytes equal `build-review`'s, so it is today's look). It is made by
`review/post/blend/sync_base.sh`. `build-review` itself was not used for the final A/B: the specular agent's live
`lighting.hlsli` edits changed the scene pass, so its chandelier and living-room frames differ even with bloom off.
`--debug-view no_bloom` is byte-identical between the two builds in every view below, so every difference is
the bloom. Each view was captured at `--time 10.5`, warmup 5, 1600x900, plus the chandelier at 3840x2160. Brightness is
mean display luma (Rec.709 weights on 8-bit sRGB, 0-255). "Clipped" is the owner review's measure (any channel at or above
250), which is what the review called "fully white". "White" is all three channels at or above 250. Script:
`review/post/blend/blend_caps.py`; numbers: `review/post/blend/stats.json`.

| View | old: brightness / clipped / white | new | no bloom (both) | bloom_only old -> new |
|---|---|---|---|---|
| qa_gothic_chandelier | 131.90 / 9.57 % / 0.09 % | 131.11 / 9.03 % / 0.06 % | 130.97 / 9.02 % / 0.06 % | 34.41 -> 25.85 |
| qa_gothic_chandelier 3840x2160 | 131.64 / 9.58 % / 0.09 % | 131.00 / 9.04 % / 0.06 % | 130.95 / 9.04 % / 0.06 % | 33.65 -> 25.70 |
| qa_gothic_streetlamp | 105.32 / 0.14 % / 0.09 % | 105.37 / 0.19 % / 0.10 % | 104.77 / 0.13 % / 0.09 % | 1.99 -> 6.71 |
| interior_living | 73.58 / 1.80 % / 0.01 % | 73.43 / 1.68 % / 0.01 % | 73.34 / 1.68 % / 0.01 % | 6.14 -> 7.00 |
| street_overview | 68.52 / 0 / 0 | 68.58 / 0 / 0 | 68.48 / 0 / 0 | 0.11 -> 2.28 |

- **Chandelier ceiling wash: about 90 % gone.** On the ceiling band (rows 0-300 at 1600x900), the old bloom lifted the
  mean by 2.1 levels over no bloom (211.8 vs 209.7, warmer: blue 175 vs 171). The new blend lifts it by 0.2 (209.9).
  The bloom's own share of clipped pixels fell from 0.55 points to 0.01. **But the ceiling stays burnt out:** about
  9.0 % of the frame clips with no bloom at all. That is the scene's light and exposure, not post (contract request 4).
- **Small sources keep their shape.** At 4K (`review/post/blend/chandelier_4k_crop_before_after.png`) the three bulbs
  and shades lose the warm halo and read as glass and filament again. The streetlamp lens no longer spreads a wash
  over its housing. The streetlamp clips slightly more (0.14 -> 0.19 %): the old luma roll-off dimmed the halo right
  at the lens, and the lerp does not.
- **The glow is now even.** `bloom_only` is the whole picture at 4 %: it got darker where the old glow was strong
  (chandelier, 34 -> 26) and brighter where the old threshold cut everything (street overview 0.11 -> 2.28).
  Overall brightness moves by at most 0.8 levels, because the blend moves light instead of adding it.
- **Determinism:** a repeat of the 1600x900 chandelier capture is byte-identical (sha256 b6cd734d...). It also equals
  the capture from the first, interrupted run 20 minutes earlier.
- **Energy:** the level weights sum to 1 (0.55 + 0.45), the downsample tent and the cubic B-spline sum to 1 (2026-12-17 checks),
  and with the firefly weight off a simulated first downsample keeps 1.000 of the energy for 1-16 px sources
  (`review/post/blend/firefly.py`). The lerp therefore keeps the HDR mean. The display mean still rises slightly
  (+0.1 to +0.6), because the tone map is concave: light moved from clipped pixels into darker ones shows more.
- First pass with the firefly weight at 0.25 kept for comparison: `review/post/blend/after_firefly025/`
  (`stats_build_review_vs_firefly025.json`, against `build-review`).

**GPU timing**, 3840x2160, `qa_gothic_chandelier`, `--time 10.5`, 300-frame averages, before/after interleaved with
the order swapped each run, 6 runs with the first discarded, so the median is of 5. Before each pair, no other GPU
process ran and utilisation was 0 % over 3 samples. Raw data: `review/post/blend/timing.json`.

| Pass (GPU ms) | old blend | new blend |
|---|---|---|
| bloom 1/4 | 0.179 | 0.049 |
| bloom 1/16 | 0.012 | 0.004 |
| post | 0.240 | 0.237 |
| **bloom + post** | **0.431** | **0.290** |
| scene (unchanged code) | 8.749 | 8.745 |
| all passes | 9.587 | 9.451 |

The run-to-run spread was within 0.002 ms on every bloom pass. Why the 1/4 pass is 3.6x faster is a medium-confidence
reading: the first pass no longer computes a luma, soft knee and division per tap, so it is now nine bilinear reads
and a weighted sum, and it is no longer bound by that dependent arithmetic.

**Second close angle** (culture audit 2026-12-18): QA rendered the chandelier bulbs and their bloom and halo from `qa_gothic_chandelier_side`, the eye moved about 1.53 m sideways with the same target and 50° FOV, on the `13f2a22` build: `review/qa/chandelier-second-angle/` (full, emissive and fog-only frames for both angles; `quality-review.md` "Chandelier bulbs and halo from the second close angle"). The globes stay distinct from both angles. Bright cores clip in both, so the blend's "small sources keep their shape" holds from the side too, without removing the clipping.

### Gaps

- The blurred copy is narrower than the references' (2 levels against 5-6): see contract request 3.
- **Point-source energy needs an exact 4:1 grid (pre-existing since #16; found 2026-12-18 by the coordinator from
  posttest's 33-to-8 case).** At 1600x900 the 1/16 level is 225 -> 56 rows (stride 4.018), and a source one quarter-texel
  tall gets 0.26x to 2.0x of its energy depending on its row, so a small lamp moving vertically could pulse in that
  level. 3840x2160 is exact (540 -> 135). The 4 % blend and the 0.45 level weight make it faint, and it averages out
  for sources a few texels tall. Follow-up: size each bloom level to an exact quarter (pad the target) and extend
  posttest to interior pixels at the real sizes.
- ~~`[post] bloom_blend` not read by the engine~~: done (contract request 1). Proof: with `bloom_blend = 0` in a scratch
  copy of the config the frame equals `--debug-view no_bloom` byte for byte (`review/coordinator/integration/hashes.json`).
- With the firefly weight off, a sub-pixel specular sparkle is not damped. None was seen in these still frames, and
  motion was not reviewed.
- ~~No focused test tool~~: `tools/posttest.cpp` exists since 2026-12-18 (contract request 2, see Verification).

## Earlier work: the filter (2026-12-17)

### Issue and scope

The full-resolution post pass widened the bloom by gathering 41 samples from the quarter and sixteenth
textures at separated spiral positions. A small bright source could show up repeatedly at those positions.
This explains why a shape with smooth scene lighting could acquire blocky copies in the post image. The fog
scattering and final exposure and grade are separate.

### Filter and debug output

Photon study §5.1 identifies a useful principle: attenuate the source before shrinking it, then reconstruct
smoothly at more than one scale. Stalwart keeps both existing bloom targets and uses its own filtering.
`bloom.hlsl` downsamples with an overlapping, separable tent on a normalized grid. At the time the bright pass kept its
threshold, soft knee and firefly weighting (all removed on 2026-12-18, above). `post.hlsl` combines continuous cubic
B-spline reconstructions of both bloom levels. It uses positive weights and folds adjacent taps into hardware
bilinear reads, with four reads per level. Distant fog remains separately controlled by the scene and sky.

Use the same camera and scene time with each of these modes:

- `--debug-view off` gives the full composition.
- `--debug-view no_bloom` uses the usual exposure, grade and fixed-time grain without the bloom composite.
- `--debug-view bloom_only` displays the HDR contribution after display encoding on a black background.
  Grade, vignette, scene colour and grain are excluded from this diagnostic (since 2026-12-18: `k * bloom`).

### Verification (filter, 2026-12-17)

- `cmd /d /c "tools\build.cmd build-post stalwart"` passed, including DXC compilation of both shader stages.
- A numeric check covered eight downsampling extents (including odd sizes at each scale) and confirmed that every
  source texel contributes and adjacent footprints overlap. At 1,001 subtexel positions the cubic weights were nonnegative and summed to one,
  and the fused bilinear form matched direct four-tap sampling within 1e-12.
- The coordinator captured the chandelier and streetlamp at 1280×720 on an RTX 5070 at t = 10.5 s in
  `review/gothic/bloom-stage`. Bloom-only shows continuous falloff around both fixtures. The streetlamp cone
  also appears in no-bloom. The first composite retains the shape of the three chandelier bulbs, while the
  streetlamp lens spreads enough bloom to soften its housing outline. The slight staircase on the
  chandelier arm edges appears in no-bloom as well.
- Post-pass GPU times were 0.072/0.073 ms for chandelier/streetlamp in the frozen baseline and 0.029/0.025 ms in
  the first integrated capture. The 1/4 pass measured 0.095/0.029 ms and the 1/16 pass 0.003/0.003 ms in that
  capture. The scene and lighting also changed between builds, so these times describe the captured frames.

## Contract requests (2026-12-18)

1. **Done 2026-12-18 (coordinator). Engine + coordinator: make `[post] bloom_blend` live.** In `src/engine/frame_setup.cpp`, read
   `cfg.Num("post", "bloom_blend", POST_BLOOM_BLEND)` (include `src/shared/post_bloom.h` for the default) and write it to
   `FrameConstants`; in `src/shared/shader_shared.h`, rename the spare `debugPad0` to `bloomBlend` (same offset, no
   layout change). The post track then changes one line in `post.hlsl` (`const float k = g.bloomBlend;`); the
   composite and `bloom_only` already share that `k`. Until then the key is documented but not read.
2. **Done 2026-12-18 (codex, checked by the coordinator). Coordinator / qa: `tools/posttest.cpp`** was named in `docs/tracks.json` but did not exist. `post_bloom.h` now
   has C++ forms of the composite for one: k = 0 is the identity, the level weights sum to one, and a flat image
   passes the composite unchanged. The firefly simulation (`review/post/blend/firefly.py`) could move into it.
3. **Engine: wider blur (optional, owner's call).** The references blur through 5-6 levels (LearnOpenGL: five mips
   down to 1/32); Stalwart has two (1/4 and 1/16, `renderer.cpp` `bloom_[2]`). So the blurred copy is narrower: in
   `bloom_only` the window grid is still visible, and the glow stays within roughly 30-60 px of a source at 1600x900
   instead of a frame-wide haze. A 1/64 level (one more target and one more `bloom.hlsl` pass, a few microseconds)
   would get closer. The post track would add its weight in `post_bloom.h`.
4. **For the owner / shading:** the burnt-out chandelier ceiling is mostly the scene, not the bloom. See the
   verification numbers: `no_bloom` alone clips about 9 % of the frame. Bloom can only remove its own share.

## Restart point

The blend task is done. To re-measure from scratch: `cmd //c "tools\\build.cmd build-post"`, then
`sh review/post/blend/sync_base.sh`, then `python -I review/post/blend/blend_caps.py . caps before=build-post-base,after=build-post`
and `... timing before=build-post-base,after=build-post` (both wait for a game, `GPU_BUSY` and, for timing, an idle GPU).
Next for this track: (contract request 1 landed; `post.hlsl` reads `g.bloomBlend`) review `bloom_only` in motion
for shimmer before deciding whether `POST_BLOOM_FIREFLY` should come back.

## References

Entries 1-7: research-light agent, 2026-12-17, after the filter landed. Entries 1-2 were re-read and 8-9 added by the
post track on 2026-12-18 (account claude-1) for the blend change. Each entry gives the source, what it told us, and
how sure we are. Quotes are short; the rest is paraphrased. No files were downloaded.

1. **Jorge Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014 Advances course.**
   https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/ and the course page
   https://advances.realtimerendering.com/s2014/index.html. Bloom built from a pyramid of 2× downsamples with a
   13-tap filter and progressive tent-filtered upsamples, aimed at temporal stability: a bright pixel must not
   flicker as it crosses texel boundaries. Confidence: high that the talk exists and covers this. The 407 MB deck was
   not opened, so the filter details come from source 2.
   *Re-read 2026-12-18, the author's own replies under the post (15 Dec 2014):* with PBR the dynamic range is high, so
   "you don't need to threshold", and "The blurred bloom layer is set to a low value (say 0.04)", so only very bright
   pixels bloom noticeably. The first downsample (mip 0 to 1) uses the 1/(1+luma) weight, renormalized. He also says
   bloom is applied before exposure, which is equivalent to after it for a linear blend. The page does not say in
   words whether 0.04 is a lerp or an add. Confidence: high (primary, the author); the blend form comes from sources 2 and 9.
2. **LearnOpenGL, "Physically Based Bloom" (2022), a walk-through of Jimenez's method.**
   https://learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom. The downsample weights sum to one, so it calls the
   filter energy preserving. The Karis average is applied only to the first downsample, per 2×2 group, as
   1/(1+luma). There is no brightness threshold, because lens and eye scatter affects all light. The bloom is
   combined by a lerp with a strong bias towards the scene (about 0.04, sensible range about 0.03–0.15), not by
   addition. Confidence: high for what the article says. It is a secondary account of the talk.
   *Re-read 2026-12-18:* the final step is written `mix(FullRes, A', bloomStrength)` in HDR before tone mapping, with
   `bloomStrength = 0.04f` in the sample code and "(0.03, 0.15)" as the range that works well; no threshold because
   bloom in the real world "is actually applied to everything"; five mips. It does not discuss whether the mix
   conserves energy. Stalwart follows this form: `lerp(scene, bloom, 0.04)` in exposed HDR, before `Tonemap`.
   Confidence: high.
3. **Brian Karis, "Tone mapping" (Graphic Rants, 2013).** https://graphicrants.blogspot.com/2013/12/tone-mapping.html.
   Origin of the weight 1/(1+luma) for averaging under-sampled HDR data, so a single very bright sample cannot
   dominate. It is the same as tone mapping, averaging, then inverting the tone map. It deliberately reduces the
   contribution of bright samples, so it is not energy preserving. Confidence: high.
4. **Spencer, Shirley, Zimmerman and Greenberg, "Physically-Based Glare Effects for Digital Images", SIGGRAPH 1995.**
   https://en-cg-web.coecis.cornell.edu/pubs/1995/SSZG95.html (PDF timed out; summary cross-checked with
   https://graphics.stanford.edu/courses/cs348b-competition/cs348b-03/glare/). Glare comes from scattering
   inside the eye: a flare/corona and a lenticular halo when the pupil is dilated. It is modelled as a normalized
   point-spread function that is strongly peaked at the source and falls off fast with angle, adding no light
   overall. It is stronger at night, and a perceptual test found it makes light sources look brighter. Confidence:
   medium-high. The abstract and a course summary were read; the paper's own PSF equations were not.
5. **Krzysztof Narkowicz, "ACES Filmic Tone Mapping Curve" (2016-01-06).**
   https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/. The rational fit with coefficients
   2.51/0.03/2.43/0.59/0.14 is pre-exposed. Input 1.0 maps to about 0.8, and the original ACES level needs ×0.6
   first. It fits RRT+ODT for Rec.709 and is applied per channel, so the author warns that highlights become
   oversaturated. Confidence: high.
6. **Jensen, Premože, Shirley, Thompson, Ferwerda and Stark, "Night Rendering", Univ. of Utah tech report UUCS-00-016 (2000).**
   https://users.cs.utah.edu/docs/techreports/2000/pdf/UUCS-00-016.pdf. Films, animation and realist painters
   blue-shift night scenes. The authors argue it is a real perceptual effect from rod intrusion in mesopic vision,
   not only a convention. The average chromaticity of the dark regions of ten night paintings lies towards the blue
   side of the white point (0.33, 0.33). The shift is scaled by a rod-saturation factor on a log-luminance ramp from
   about 0.01 to about 4 cd/m², with no shift for photopic pixels and a partial shift for mesopic ones. Confidence:
   high (text extracted from the PDF). The exact target chromaticity numbers did not survive text extraction.
7. **Wikipedia, "Mesopic vision".** https://en.wikipedia.org/wiki/Mesopic_vision. Mesopic vision covers roughly
   0.01–3 cd/m². Most street-lit night scenes fall in it. Colours desaturate, and peak sensitivity moves from 555 nm
   towards 507 nm (Purkinje shift), so reds darken relative to blues. Confidence: medium. It is a general summary.
   Thompson, Shirley and Ferwerda, "A Spatial Post-Processing Algorithm for Images of Night Scenes" (J. Graphics
   Tools 7(1), 2002; https://doi.org/10.1080/10867651.2002.10487550) list the same set of night cues: low
   brightness and contrast, desaturation and a blue shift. They add noise and loss of acuity. Only the abstract was read.
8. **Unity, HDRP manual, "Bloom" (v17.0).**
   https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.0/manual/Post-Processing-Bloom.html.
   States that HDRP bloom is energy conserving and that a Threshold above 0 "will break the energy conservation
   rule". An independent production engine that, like Jimenez, drops the threshold for physically based bloom.
   Confidence: high for what the manual says.
9. **Unity Graphics repository, HDRP `UberPost.compute` (master, read 2026-12-18).**
   https://github.com/Unity-Technologies/Graphics (Packages/com.unity.render-pipelines.high-definition/Runtime/PostProcessing/Shaders/UberPost.compute).
   The composite is a lerp: colour moves towards (colour minus its thresholded part plus the tinted bloom) by
   `BloomIntensity`; with threshold 0 that is `lerp(color, bloom, intensity)`, the same form as source 2. Lens dirt is
   added on top separately. Read only to confirm the blend form; no code was copied. Confidence: high (primary source).

Not used: NVIDIA material and decompiled code (house rule). The Call of Duty slides themselves (407 MB) were not opened.

### Checked against the build

Numeric checks used `python -I` on the code in `shaders/bloom.hlsl` and `shaders/post.hlsl` as of 2026-12-17.
The composite, threshold and Karis rows were mismatches then; each now says what the 2026-12-18 blend changed.

- **Downsample conserves energy: match (sources 1–2).** In 1D, the 3-tap 1-2-1 tent of bilinear reads at ±1.75
  texels gives every source texel a total weight of exactly 1 (×1/16 per destination texel) when the source width
  is a multiple of 4. That covers 1280, 720, 3840, 2160, 1920, 320, 180 and so on. When it is not, as at 1080p height
  (270 → 67 at the 1/16 level), single-texel weights ripple from 0.26 to 2.0 across the frame. Once the input has
  passed the first downsample, the ripple is ±0.2 %, so it is not visible.
- **Reconstruction conserves energy: match.** The cubic B-spline weights in `SampleBloom` are positive and sum to
  one, as the report's own 1,001-position test found.
- **Composite: mismatch (source 2).** `c += bloom` adds 0.64 × (0.55·quarter + 0.45·sixteenth) on top of the full
  scene instead of a lerp that takes the halo's energy from the scene. The soft roll-off above bloom luma 0.10
  then compresses bright halos. The whole chain therefore adds light near sources and does not conserve energy.
  Source 4 does say glare should make lamps look brighter, so this may be an intended look. It is not the
  physically based form, though. **2026-12-18: now a match.** `lerp(scene, bloom, 0.04)` with level weights summing
  to one and no roll-off; it moves light, it adds none.
- **Threshold: mismatch (sources 2, 4).** A bright pass (threshold 0.9 after exposure, knee 0.6) gates bloom. The
  references apply scattering to all light, and real eye glare has no threshold. The knee keeps the onset soft.
  **2026-12-18: now a match.** The bright pass is removed; the whole picture is blurred (sources 1, 2, 8).
- **Karis weighting: partial match (sources 2–3).** `bloom.hlsl` weights each of the nine taps of the first pass by
  1/(1 + 0.25·luma) after the bright pass. The references use full strength, 1/(1+luma), on 2×2 groups of the first
  downsample only. The ¼ strength removes fewer fireflies but loses less bloom energy. Luma is taken from linear
  exposed colour, not sRGB-encoded colour as in source 2. That makes the weight slightly stronger on bright taps.
  **2026-12-18: deliberately not used** (`POST_BLOOM_FIREFLY` 0). Simulated, the weight takes up to 70 % of a small
  lamp's light out of its glow, which the energy-conserving blend should not do. Re-enable it only if sub-pixel
  speculars shimmer in motion.
- **Glare shape: partial match (source 4).** Two Gaussian-like scales at 1/4 and 1/16 approximate a peaked core and a
  wide skirt. They do not have the long tail of the eye's PSF, the lenticular halo or the flare lines. Strength does
  not change with adaptation, although the paper finds glare much stronger at night.
- **Tone map: match with a caveat (source 5).** `Tonemap` uses Narkowicz's coefficients with `TONEMAP_SCALE` 0.85,
  between the pre-exposed fit (1.0) and the original ACES level (0.6). Because it works per channel in Rec.709, warm
  lamp highlights may oversaturate, as its author warns.
- **Blue shift: plausible in direction, not calibrated (sources 6–7).** `NIGHT_TINT` (0.77, 1.02, 1.34) is linear
  Rec.709 at CIE xy ≈ (0.278, 0.298), south-west of white. That is the same quadrant as the painting data in source 6.
  A maximum blend of 28 % behaves like a partial, mesopic shift, which suits a street-lit scene. Warm lamp-lit pixels
  are excluded, which agrees with them being brighter, closer to photopic surfaces. Mismatches: the gate uses
  tone-mapped display luma (0.035–0.30) and `g.skyIntensity`, not scene luminance in cd/m². The blend is
  luminance-matched, so it does not darken reds relative to blues as the Purkinje shift does.

## Ingenuity

- **Reuse:** `src/shared/post_bloom.h` is the one place the blend lives, for HLSL and C++: `POST_BLOOM_BLEND` feeds the composite and `bloom_only` through one `k`, the engine can take it as the `[post] bloom_blend` default, and `tools/posttest.cpp` tests `PostBloomComposite` directly (registered in `tools/tests.cfg`). The fog and halo work should know that bloom now conserves energy, so lamp halos must come from fog, not from bloom strength.
- **Shortcut:** Avoided the obvious shortcut of keeping the threshold and just lowering the 0.64 strength, which only fits the lamp-heavy views and still adds light. The reference Karis firefly weight was also left off on purpose, because a simulation showed it removes 14-70 % of small lamps' light; where this breaks: a sub-pixel specular sparkle in motion is no longer damped, so if one shimmers, raise `POST_BLOOM_FIREFLY`.
- **How did they:** The glow became fainter and cheaper at once. In the measured A/B, bloom + post at 3840x2160 fell from 0.431 ms to 0.290 ms, and the bloom's lift over the chandelier ceiling from 2.1 to 0.2 display levels. With `no_bloom` byte-identical between the builds, every one of those changes is the bloom alone, and a repeat capture is byte-identical.
