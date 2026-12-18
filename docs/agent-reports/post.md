# Post track report (HDR bloom)

Status: bloom implementation and isolated build complete. First integrated captures reviewed.

## Issue and scope

The full-resolution post pass widened the bloom by gathering 41 samples from the quarter and sixteenth
textures at separated spiral positions. A small bright source could show up repeatedly at those positions.
This explains why a shape with smooth scene lighting could acquire blocky copies in the post image. The fog
scattering and final exposure and grade are separate.

## Filter and debug output

Photon study §5.1 identifies a useful principle: attenuate the source before shrinking it, then reconstruct
smoothly at more than one scale. Stalwart keeps both existing bloom targets and uses its own filtering.
`bloom.hlsl` downsamples with an overlapping, separable tent on a normalized grid. The bright pass retains the
same exposure reference, threshold, soft knee and firefly weighting. `post.hlsl` combines continuous cubic
B-spline reconstructions of both bloom levels. It uses positive weights and folds adjacent taps into hardware
bilinear reads, with four reads per level. Distant fog remains separately controlled by the scene and sky.

Use the same camera and scene time with each of these modes:

- `--debug-view off` gives the full composition.
- `--debug-view no_bloom` uses the usual exposure, grade and fixed-time grain without the bloom composite.
- `--debug-view bloom_only` displays the HDR contribution after display encoding on a black background.
  Grade, vignette, scene colour and grain are excluded from this diagnostic.

## Verification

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

## Restart point

Capture the same living-room fixture and exterior streetlamp with all three debug settings. Inspect the bloom-only
image for smooth falloff, confirm fixture detail stays visible in the full composition, and measure both downsamples
and the post pass on the coordinator's build. Repeat a bloom-only capture at fixed time to check determinism.

## References

Research added after the filter landed (research-light agent, 2026-12-17). Each entry gives the source, what it told
us, and how sure we are. The links are paraphrased; nothing below changed the shaders.

1. **Jorge Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014 Advances course.**
   https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/ and the course page
   https://advances.realtimerendering.com/s2014/index.html. Bloom built from a pyramid of 2× downsamples with a
   13-tap filter and progressive tent-filtered upsamples, aimed at temporal stability: a bright pixel must not
   flicker as it crosses texel boundaries. Confidence: high that the talk exists and covers this. The 407 MB deck was
   not opened, so the filter details come from source 2.
2. **LearnOpenGL, "Physically Based Bloom" (2022), a walk-through of Jimenez's method.**
   https://learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom. The downsample weights sum to one, so it calls the
   filter energy preserving. The Karis average is applied only to the first downsample, per 2×2 group, as
   1/(1+luma). There is no brightness threshold, because lens and eye scatter affects all light. The bloom is
   combined by a lerp with a strong bias towards the scene (about 0.04, sensible range about 0.03–0.15), not by
   addition. Confidence: high for what the article says. It is a secondary account of the talk.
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

### Checked against the build

Numeric checks used `python -I` on the code in `shaders/bloom.hlsl` and `shaders/post.hlsl` as of 2026-12-17.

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
  physically based form, though.
- **Threshold: mismatch (sources 2, 4).** A bright pass (threshold 0.9 after exposure, knee 0.6) gates bloom. The
  references apply scattering to all light, and real eye glare has no threshold. The knee keeps the onset soft.
- **Karis weighting: partial match (sources 2–3).** `bloom.hlsl` weights each of the nine taps of the first pass by
  1/(1 + 0.25·luma) after the bright pass. The references use full strength, 1/(1+luma), on 2×2 groups of the first
  downsample only. The ¼ strength removes fewer fireflies but loses less bloom energy. Luma is taken from linear
  exposed colour, not sRGB-encoded colour as in source 2. That makes the weight slightly stronger on bright taps.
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

- **Reuse:** `SampleBloom` reconstructs both existing textures using the same filter and is shared by the filmic pass and bloom-only diagnostic.
- **Shortcut:** The spiral broke on small bright sources by showing multiple shifted copies, so the new filter reconstructs a continuous halo from adjacent texels.
- **How did they:** On the coordinator's RTX 5070 (facade camera, 3840x2160), the post pass fell from 0.658 ms to 0.249 ms because the filter reads 8 bloom samples per pixel instead of 41. The 1/4 + 1/16 bloom downsamples rose from 0.065 ms to 0.186 ms. Both bloom textures already existed, and no render pass was added.
