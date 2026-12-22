# Specular and fixture materials

## Restart point

**Cloth (2026-12-21): look passed at r3, on `specular/cloth`, not pushed.** Triangles and `BuildScene` are in
budget; the GPU cost is not proven, see "Cloth: washing, lines, rugs, refuse", "Rounds and checks".

**Mirrored puddles, specular half (2026-12-18):** committed locally on `specular/ppr-tags` (`../stalwart-ppr-tags`), not
pushed. It is waiting for the coordinator's 21-view byte-identical render. The section "Mirrored puddles: HDR alpha tags"
below has the DXIL diff and the checks. The engine's resolve uses `StillWaterSky(V)` from `weathering.hlsli`.

**CPU reflection regression:** `tools/spectest.cpp` is registered in `tools/tests.cfg`. Run
`python -I tools/run_tests.py build-spectest spectest` after building with `tools\build.cmd build-spectest`.
The 60 checks cover unset and unit transmission, both shaded fixtures, the GGX base, coat and cloth
sheen, the emitter cap, the legacy radius and full diffuse irradiance. The numeric cases use the
shared light helpers. Separate source checks verify composition and caller wiring in `lighting.hlsli`.
Five edited copies of that file failed as expected when they dropped lobe or cap transmission, scaled
diffuse, or bypassed transmission at either point-light call site. This is CPU radiometry and source
coverage. It does not execute the shader or verify appearance. The /W4 build emitted zero warnings
and the registered CPU suite passed 19/19 in the isolated worktree. The albedo test reported six
texture comparisons skipped because that worktree has no downloaded asset cache.

**Brass arms / reflections at the radiance you see (2026-12-18, owner decision 3): built, measured.** The change is
in `shaders/lighting.hlsli` only (shared tree, uncommitted, built in `build-spec`). See "Reflections at the radiance
you see" below. Open:
1. **Contract request: done (coordinator, 2026-12-18 01:30 CT).** `LightSeenTransmit` is in `src/shared/light_desc.h`
   (with `lighttest` checks), the local prototype `LightSeenShare` is gone and its three uses call `LightSeenTransmit`.
   No pixel change: the specular view of light 22 matches this report's after frame (`review/coordinator/integration/`).
2. 4K timing: done (+0.018 ms, `review/specular/brass/timing.json`).
3. Optional follow-up for the owner: the shade's own glow as a second, larger reflection lobe (kitchen bell). See "Gaps".

To check the captures again: `python -I review/specular/brass/brass.py --steps shots,metrics,panels` (GPU, about
8 minutes), or `--steps metrics,panels` (CPU only, on the PNGs already rendered).

**Soft bulbs (2026-12-17): done.** `BulbEnvelopeProfile` in `shaders/scene.hlsl` is in the shared tree and built in `build-spec`. To check it again, run `python -I review/specular/bulbs/profile_check.py` (the energy proof) and `python -I review/specular/bulbs/bulbs.py --tag after --steps shots,timing` under `handoff/live/GPU_BUSY`. The tuning constants are `BULB_BROAD_N`, `BULB_CORE_N` and `BULB_CORE_SHARE` at the top of the block, and `profile_check.py` mirrors them.

The material and chandelier shader changes are in the shared working tree. Build with `cmd /c tools\build.cmd build-spec`. The coordinator owns integration and GPU captures. The QA track owns the camera and probe definitions, VRAM measurements and resize checks. Use the frozen `build-before` and the same fixed camera, time and exposure on both sides. Inspect the chandelier in the normal, direct, specular and emissive views, then switch `living=0` to check that HERO remains active. Review wet paving and fabric from a second angle.

## References

- Karis models an area source with a representative point on its sphere and adjusts GGX normalization for the subtended angle. The renderer uses the emitter radius in its direct lobe and leaves diffuse on the center direction. [Real Shading in Unreal Engine 4, pp. 15–16](https://de45xmedrsdbp.cloudfront.net/Resources/files/2013SiggraphPresentationsNotes-26915738.pdf#page=15)
- Conty Estevez and Kulla model the grazing sheen characteristic of fibers. The cloth path uses a broad sheen, with stronger response on the carpet than printed cotton. [Production Friendly Microfacet Sheen BRDF](https://fpsunflower.github.io/ckulla/data/s2017_pbs_imageworks_sheen.pdf)
- Etched (frosted) glass transmits light in a lobe around the refracted direction, and GGX fits its measured long tail. The bulb profile treats the frosted envelope as such a lobe around the ray from the filament. [Walter et al., Microfacet Models for Refraction through Rough Surfaces, EGSR 2007](https://www.cs.cornell.edu/~srm/publications/EGSR07-btdf.html)
- Frosting is there to spread the filament's hot spot, not to remove it. ENERGY STAR's goniophotometer analysis found a 60 W frosted A-lamp still too uneven in intensity to meet the LED uniformity rule. [ENERGY STAR, Omnidirectional incandescent analysis](https://cmadmin.energystar.gov/sites/default/files/specs//Omnidirectional%20Incandescent%20Analysis.pdf)
- Astronomers model the same effect on a star as limb darkening, a radiance profile in mu = cos(view, normal). A fitted law has to be constrained to conserve the star's flux. The bulb's lobes are normalised in the same way, so the disc keeps its intensity. [Howarth, On stellar limb darkening and exoplanetary transits (2011)](https://arxiv.org/pdf/1106.4659)
- Frostbite describes emissive surfaces in luminance as "the visible part" of a light, separate from the light's own units. Stalwart goes one step further: the visible part is derived from the light (`LightEmitterRadiance`), so the two can't drift apart. [Lagarde and de Rousiers, Moving Frostbite to PBR 3.0 (2014)](https://blog.selfshadow.com/publications/s2014-shading-course/frostbite/s2014_pbs_frostbite_slides.pdf)
- **What a reflection of an emitter carries (2026-12-18, owner decision 3).** Radiance "remains constant along rays through empty space" (PBR 4ed, Radiometry). A mirror lobe therefore shows the radiance of the surface that lies in the mirror direction, times Fresnel. It does not show the light's intensity spread over the bulb. The visible surface of a shaded lamp is its bulb seen through the shade, plus the shade's own glow. Confidence high: this is textbook radiometry. [Physically Based Rendering 4ed, Radiometry](https://www.pbr-book.org/4ed/Radiometry,_Spectra,_and_Color/Radiometry)
- Karis's sphere light (cited above) gives the reflection of a sphere of radiance L_e. The representative point picks the brightest point of the disc, and the (alpha/alpha')^2 factor keeps the lobe's energy equal to that of a sphere of that radius and radiance. So the lobe's input should be the sphere's radiance as seen, which is what `LightEmitterRadiance` defines. I did not re-read the notes this session: the fetched PDF could not be decoded here. The page reference comes from the earlier reading. Confidence medium-high.
- Lagarde and de Rousiers (Frostbite, cited above) keep the emissive "visible part" of a light separate from its photometric units and leave it to the artists to make the two agree. Stalwart has one more knob than that, `emitterTransmit`, which calibrates the visible part. The reflection has to follow that knob, or the two disagree in every mirror. The course notes (`seblagarde.wordpress.com/.../course_notes_moving_frostbite_to_pbr_v32.pdf`) were too large to fetch this session, so this rests on the slides read on 2026-12-17. Confidence medium.
- Unreal Engine exposes a per-light **Specular Scale** described as a "Multiplier on specular highlights. Use only with great care! Any value besides 1 is not physical!" (Epic, Light properties). That is the shortcut this change avoids. Stalwart's factor is not an artist's multiplier. It is the same transmission that already sets the radiance of the visible bulb, so the reflection and the bulb cannot drift apart. Confidence high on the quote. [Light properties in Unreal Engine](https://dev.epicgames.com/documentation/unreal-engine/light-properties-in-unreal-engine)
- **Opal and frosted shades in reflections.** Lighting practice uses diffusing opal covers to avoid glare "by lowering the lamp luminance" (ERCO glossary, "transmission"). The flux leaves over a larger area, so a mirror shows a dimmer source. Opal glass approaches a Lambertian distribution, with large scattering losses (Edmund Optics, opal diffusing glass). Both facts come from a search summary, because the ERCO page refused the fetch (HTTP 429). Confidence medium. Consequence: the part of the flux that the shade scatters reflects as the shade's own low radiance, not as the bulb's. In Stalwart that glow is `ShadeFixtureGlass` at ≤ 0.65 × colour for the tulip, against 15.35 × colour for the visible bulb. Leaving it out of the reflection loses at most about 4% of a mirror image. [ERCO, transmission](https://www.erco.com/en/glossary/t/transmission-2026), [Edmund Optics, opal diffusing glass](https://www.edmundoptics.com/f/opal-diffusing-glass/11914/)
- Veiling reflections in lighting engineering are treated as "an image of the source" on a glossy page (NIST NBSIR 87-3525, from a search summary, not read in full). Confidence medium. This is the same picture: what you see in the gloss is the luminaire as it looks, shade included. [NIST NBSIR 87-3525](https://nvlpubs.nist.gov/nistpubs/Legacy/IR/nbsir87-3525.pdf)
- A dielectric interface reflects more light at grazing angles. The renderer uses that principle to split glass transmission and reflection with Fresnel. The fixture approximates scatter in a premultiplied blend. [Physically Based Rendering, Dielectric BSDF](https://www.pbr-book.org/4ed/Reflection_Models/Dielectric_BSDF)

## Shader changes

- Point-light highlights use the size from `PointLight`, one finite GGX lobe, and a cap tied to the reflected emitter. Normal variance widens the highlight when the footprint contains changing normals. The sphere direction and halfway vector remain finite at near-source degeneracies.
- Mineral glaze and wet surfaces carry separate base and coat lobes. The coat preserves a tighter, flatter reflection on wet pavement. Glaze leaves a sharp response over a wider base haze. Cloth uses a broad fiber sheen and metal retains its colored Fresnel response.
- The kitchen bell and living tulips have distinct material sub-kinds. Each shade chooses the nearest bulb on its own circuit for diffuse scatter. Its frosted or opal profile determines the amount of transmitted light. Fresnel adds camera-dependent reflection from neighboring bulbs through the shared point-light path. The source bulb carries emission while the metal holder receives reflected light. `emitterTransmit` calibrates both the visible core and its mirror image through the existing shared light contract.
- Fixture glass retains geometry coverage during the direct, specular and emissive isolation views, so an occluded bulb stays occluded. These scene views bypass transparent-pass fog. Shade scatter uses the shared sphere falloff and shade direction with a soft near-field shoulder. The glass blend does not trace refraction through the two mesh walls.

## Verification

MSVC and DXC completed the `build-spec` build. `lighttest` passed 374 checks and built a scene with 12 sized emitters, including one HERO light and three LIVING bulbs. The final isolated captures at 1600×900 and 4K, visual acceptance, repeated resize VRAM and the before/after timings are coordinator and QA checks.

## Reflections at the radiance you see (2026-12-18, owner decision 3)

Owner, 2026-12-17 22:35 CT: "fix the reflection strength for all lamps, so reflections match the visible bulb."

### What changed (`shaders/lighting.hlsli`, the only source file touched)

- `LightBRDF` takes a new last argument, `seen`. It is the share of a light's radiance that an observer sees on the
  emitter, so the visible bulb's `emitterTransmit`, or 1 when unset. Every reflection lobe of a point light is
  multiplied by it: the GGX base, the water and glaze coat, and the cloth sheen. Diffuse light keeps the full
  irradiance, including the `(1 - F)` split and the coat's `through` factor. The sun passes 1 through `DirectBRDF`.
- `LightSeenTransmit(L)` (`light_desc.h`; a local prototype `LightSeenShare` until the coordinator added it) is the exact expression inside
  `LightEmitterRadiance`, and it now feeds three things: the reflection lobes (in `ShadeLit` and in
  `PointLightRadiance`, so also in `MirrorLights` for window panes and the fixture glass) and the reflection cap
  `LightEmitCap`.
- The emitter cap stays. The lobe and the cap now use the same share, so the cap acts as it always did for an
  unshaded light: a bound on the mirror peak, not a flattener of a 50 times too bright tail.

Why this is physically right: a mirror image carries the radiance of whatever lies in the mirror direction, and
radiance is constant along a ray (References). For a shaded lamp in Stalwart that radiance is the bulb as seen,
`I · emitterTransmit / (pi r^2)`. The rest of the flux leaves through the shade. The shade's visible glow
(`ShadeFixtureGlass`) is at most 0.65 × colour on the tulip and 2.4 × colour on the kitchen bell, against 15.35 and
25.6 for the bulbs. It is not a second copy of the bulb.

Which lamps change: only lights with `emitterTransmit` set. Those are the kitchen pendant (0.014) and the three
chandelier bulbs (0.02). Street lamps, entrance bulbs and stair lights have share 1, so their reflections on wet
paving and in window glass are bit-identical (measured below). "All lamps" therefore holds as a rule: one definition
applies to every light. Only the two shaded fixtures have a share below 1.

### Verification (`review/specular/brass/`, 1600×900, warmup 4; not committed)

A/B in one exe: `before` and `after` are `build-spec/stalwart.exe` with the compiled scene shaders swapped
(`cso_before/` = tree at a8fa2d0 plus the post track's uncommitted edits; `cso_after/` = the same plus this change).
Post, bloom and data are identical on both sides. `review` is `build-review/stalwart.exe`, the owner's review build.
Captured 00:43–00:51 CT under `handoff/live/GPU_BUSY`.

Arm and stem pixels are the projections of the generator's own tubes (`interior_parts.cpp` `Chandelier`: stem 7 mm,
arms 6 mm, from the hub that `interior.cpp` places 0.095 m below and 0.24 m inside each bulb). The tulip discs and
the hub are left out. "At the emitter cap" is counted as any channel ≥ 250: the cap is the visible bulb's radiance
times Fresnel, and the bulb's core tone-maps to white.

| arm + stem pixels with a channel ≥ 250 | review | before | after |
|---|---|---|---|
| `qa_gothic_chandelier`, `--debug-view specular --debug-light 22` (5273 px) | 514 | 506 | **0** |
| `qa_gothic_chandelier`, normal (owner's magenta measure) | 1135 | 1092 | **21** |
| second angle CAM2, specular light 22 (8131 px) | 639 | 623 | **84** |
| second angle CAM2, normal | 2075 | 1983 | **137** |

- Mean luma on the arms and stem, specular light 22: 78.0 → 21.3 (chandelier), 45.3 → 22.1 (CAM2). Normal view:
  152.9 → 90.3, 138.0 → 88.9. The stem now reads as a modelled brass tube: a narrow highlight line on the facet
  that faces the mirror angle, darker brass on either side. Before it was a flat white strip
  (`compare_arms_4x.png`, `compare_arms_cam2_4x.png`; `compare_marked_2x.png` marks clipped pixels magenta, and
  each of its rows is before | after).
- The 84 (CAM2 specular) and 21/137 (normal) pixels left are thin glint lines exactly at the mirror angle of a bulb.
  They are the bulb's own image. The visible bulb core is clipped too, so F × that radiance is clipped as well, which
  is correct.
- **Second angle (culture audit):** CAM2 = `--camera 13.3000,19.8000,4.8500,13.8200,20.2600,3.8500,40 --hero 1`,
  from the door side, 0.45 m below the bulbs, looking up at the hub, arms and stem. The view is opposite in azimuth
  to `qa_gothic_chandelier`.
- **Street lamp on wet paving** (`qa_gothic_streetlamp`): before and after are **byte-identical**
  (sha256 equal, mean |Δluma| 0.000). The approved wet-paving and lens reflections are untouched.
- **Kitchen** (`interior_kitchen_stove`): mean |Δluma| 1.07. The visible change is the pendant mirrored in the
  window pane (`compare_kitchen_window_pendant_4x.png`). Before, it was a soft disc about 30 px across: the GGX tail
  of the 71 times too bright source, which happened to look a little like the glowing bell. After, it is a sharper
  disc the size of the bulb. See Gaps: the bell's own glow is the missing piece there.
- `qa_gothic_chandelier` normal: mean |Δluma| 1.89 over the frame. The broad specular sheen of the ceiling around
  the bulbs disappears in the specular view (it was the tail of the 50 times source). In the normal view the ceiling
  is lit by diffuse light and looks the same.
- Determinism: a repeat render of the after chandelier frame is byte-identical.
- Build: `build-spec`, MSVC /W4 and DXC, 0 warnings. Tests: `python -I tools/run_tests.py build-spec` 17/17
  (lighttest 415 checks).
- **GPU time:** scene pass, `qa_gothic_chandelier`, 3840×2160, warmup 60, 5 interleaved before/after runs (01:10–01:14 CT, after `cs2.exe` had exited and the GPU passed the idle gate of `review/owner-2026-12-17/tools/render.py`): median **9.250 → 9.268 ms (+0.018 ms**, budget +0.05). Runs before 9.309, 9.237, 9.202, 9.261, 9.250; after 9.283, 9.259, 9.224, 9.268, 9.277: the difference is inside the run-to-run spread (one multiply per light). `timing.json`. The absolute value is higher than the 7.6 ms in "Soft bulbs" because the shared tree has moved on since then. Both sides of this A/B use the same tree.

- Incident during the timing: `brass.py`'s first idle check imported `review/owner-2026-12-17/tools/render.py`, which runs `main()` when imported. Its timing step found every key already measured and rendered nothing. It did rewrite the gitignored `work/timing/medians.json` and `gate_log.json` from the unchanged `raw.json` (mtime 2026-12-17 22:15), so their content is reproduced, not changed. `brass.py` now carries its own copy of the gate.

### Contract requests

1. **`src/shared/light_desc.h` (coordinator):** add this function directly above `LightEmitterRadiance`, and
   compute `LightEmitterRadiance` from it:

```c
// Share of the light's radiance an observer sees on its emitter, through its shade or lens (emitterTransmit; 1 when
// unset). One definition for the visible emitter (LightEmitterRadiance), the reflection of the emitter (lighting.hlsli
// LightBRDF and its cap) and, later, mirrored puddles. Diffuse illumination, the bake and the fog use the full intensity.
SWL_FN float LightSeenTransmit(SWL_IN(PointLight) L)
{
    return L.emitterTransmit > 0.0f ? L.emitterTransmit : 1.0f;
}

SWL_FN float LightEmitterRadiance(SWL_IN(PointLight) L)
{
    if (L.radius <= 0.0f) return 0.0f;
    return L.intensity * LightSeenTransmit(L) / (kLightPi * L.radius * L.radius);
}
```

   Proposed `lighttest` checks: `LightSeenTransmit(Bare(...)) == 1`; with `emitterTransmit = 0.5`, it is 0.5; and
   `LightEmitterRadiance(L) · pi r^2 == I · LightSeenTransmit(L)` for the scene's lights. Effect on pixels: none.
   It is the same expression. Landed 2026-12-18; `LightSeenShare` was removed from `lighting.hlsli`.
2. None needed from bake, post or engine. The bake is diffuse, and the fog halos use the light's full intensity.

### Gaps

- **The shade's own glow is not a reflection source.** Where the bulb is hidden by its shade, a mirror would show
  the glowing glass. The clearest case is the kitchen's opal bell seen from the window. The bell's glow is about 2.0
  (2.4 shoulder × tint × coverage) over a side area about 17 times the bulb's disc (rim radius 0.12 m, height
  0.245 m against a 0.028 m bulb). In a broad lobe that is about 1.3 times the bulb's reflected power. In a sharp
  one it is a large dim disc around the small bright one. For the tulip (glow ≤ 0.65, about 4% of the bulb) the gap
  is negligible. A faithful fix is a second sphere lobe per shaded light, with the shade's radius and the radiance
  `ShadeFixtureGlass` already gives the glass, so the visible shade and its reflection would also share one
  function. That needs a new `PointLight` field (shade radius and its centre offset) set by `interior.cpp` from the
  same constants that build the bell and tulip. Cost estimate: one more `GGXSphereLobe` for 4 indoor lights,
  < 0.05 ms at 1600×900 (not measured). It is not built: it is a light-contract change and should be the owner's call.
- The shade factor (`LightShadeAt`) stays in the reflection as the shade's directional visibility. The visible
  emitter in `scene.hlsl` does not apply it toward the camera, because the camera sees the real shade geometry.
  From below the tulip (outside its upward cone) a mirror image is therefore 0.8 × the bulb as seen directly.
- "At the cap" is measured on 8-bit captures (channel ≥ 250), not on the shader's own `min()`.

## Puddle reflections: options (2026-12-17)

Design only. No source, shader or config file was changed, and nothing was rendered: this section uses the existing captures `review/gothic/integration/halo_zoom.png` and `halo_debug.png`. The owner chooses an option, and the restart point for whichever option is chosen is at the end of this section.

### What is wrong in the capture

The puddle in front of the porch shows a round, bright disc with dark water around it. That disc is the porch bulb's sphere, reflected by the puddle coat (`WATER_ROUGH` 0.02, so GGX alpha is clamped to 0.002, with ripple tilt `0.015`). The lobe is about as narrow as the bulb's angular size, so the reflection is the bulb's own round silhouette. **A sharp bulb image is physically correct for still thaw water.** What is wrong is the missing context. The water should also mirror the lit door, the canopy, the posts and the dark wall around the bulb. Instead it mirrors only `EnvBRDFApprox` times the dusk sky (`AmbientLight`, coat branch). The renderer reflects analytic lights but not the scene, so the bulb reads as a glowing ball lying on the road.

### References

- **Why reflections stretch: rough water is a field of tilted facets.** Each glint is a facet tilted to send the light to the eye. For a high light source, the glitter pattern's angular length is four times the maximum facet slope (a factor of 2 for facets tilted toward and away from the viewer, and 2 for the angle doubling on reflection). Its width-to-length ratio is the sine of the elevation angle. NOAA Physical Sciences Laboratory, [Glittering light on water](https://psl.noaa.gov/outreach/education/science/glitter). For Stalwart's walking camera (eye at 1.7 m, puddle 8 m away, view elevation about 12°), a streak should be about 5 times taller than it is wide. An isotropic GGX lobe on a horizontal surface already does this. No anisotropy is needed, only enough slope spread.
- **What real wet streets look like at night.** Lagarde's photo survey shows long stretched highlights from bright lights at night. Rougher ground gives blurrier, dimmer highlights. Water reflects about 2% at normal incidence and much more at grazing angles. A puddle over dark ground under a clear sky acts almost as a mirror, and his own reflection is barely visible when he looks straight down. Ripples form only where water has accumulated. Coloured reflections of the buildings around show in the puddles by night as well as by day. Sébastien Lagarde, [Observe rainy world](https://seblagarde.wordpress.com/2012/12/10/observe-rainy-world/) (2012).
- **Puddles are flat water.** A thick puddle uses a flat normal and full water gloss, which gives "a perfect reflection coming from flat normal". Remember Me reflected through a cubemap chain indexed by gloss, with no scene-accurate puddle reflection. Lagarde, [Water drop 3b – physically based wet surfaces](https://seblagarde.wordpress.com/2013/04/14/water-drop-3b-physically-based-wet-surfaces/) (2013). Stalwart's two-interface model in `ApplyWetness` already follows Jensen et al., [Rendering of wet materials](https://graphics.stanford.edu/~henrik/papers/egwr99) (EGWR 1999).
- **A shipped night-rain city (ATI ToyShop).** Streaky reflections "stretch very strongly toward the viewer" in proportion to distance. The demo rendered lamps, signs and car lights, and also *dark* objects such as poles and wires, as lit proxy quads into a half-size 10-10-10-2 HDR reflection buffer. The quads were stretched toward the viewer in the vertex shader, and the buffer was then streaked vertically in a post pass. The surface normal warps the lookup. The proxies skipped visibility culling, so a taxi's tail-light reflections lingered after the taxi had left. Tatarchuk, [Artist-directable real-time rain rendering in city environments](https://advances.realtimerendering.com/s2006/Chapter3-Artist-Directable_Real-Time_Rain_Rendering_in_City_Environments.pdf), SIGGRAPH 2006 Advances course, §3.5.1.
- **Pixel-projected reflections (PPR), a constrained form of SSR for planar reflectors.** PPR scatters instead of marching. Each colour or depth pixel is mirrored about an analytic reflector plane and projected, and the result is written into a uint buffer with `InterlockedMin` on an encoded offset, so the nearest source wins whatever the thread order. A resolve pass fills holes from neighbours and samples the colour. Limits: mirror only (no gloss), planar only, normal maps only approximated, and reflector shapes must be authored. Measured on a GTX 1070 at 3840×2160 with full-resolution reflection: brute-force SSR 20.6 ms, low-quality SSR 0.95 ms with artefacts at depth edges, Hi-Z SSR 3.2 ms plus 0.35 ms for the Hi-Z build, and PPR 0.95 ms. Cichocki, [Optimized pixel-projected reflections for planar reflectors](https://www.advances.realtimerendering.com/s2017/PixelProjectedReflectionsAC_v_1.92_withNotes.pdf), SIGGRAPH 2017 Advances course, slides 5, 42–47 and 67.
- **Glossy SSR needs noise filtering.** Frostbite traces importance-sampled rays at half resolution and needs spatial and temporal filters to remove the noise. Its listed goals include specular elongation and per-pixel roughness. Stachowiak, [Stochastic screen-space reflections](https://www.ea.com/news/stochastic-screen-space-reflections), SIGGRAPH 2015. SSR in general reflects only what is already on screen and falls back to probes elsewhere (Uludag, [Hi-Z screen-space cone-traced reflections](https://www.oreilly.com/library/view/gpu-pro-5/9781482208641/chapter-39.html), GPU Pro 5).
- **What a shipped open-world city did.** Digital Foundry found that Marvel's Spider-Man (2018) puddles combine screen-space and cube-map reflections, and called the result slightly more generic than the 2017 demo. [Wccftech summary of the DF analysis](https://wccftech.com/spider-man-no-visual-downgrade/).

### What the renderer allows (read from `src/engine/renderer.cpp`)

Pass order: sun shadow (0), then the main scene as **one** `DrawIndexedInstanced` into `SceneHDR` (`R16G16B16A16_FLOAT`) plus `SceneDepth` (D32, which also has an SRV) (1), then sky (2), transparent (6), bloom at 1/4 and 1/16 (4–5) and post (3). Pass 1 writes alpha 1, and nothing after it reads alpha, because bloom and post use RGB only. **That alpha channel is free.** The renderer has no G-buffer, no compute PSO, no history buffer and no TAA. HANDOFF records the establishing shot at 1280×720 with the scene pass at 0.839 ms of 1.125 ms. I assume the same share at 1600×900, so about 1.9 ms of the 2.6 ms integrated frame is the scene pass. I assume a pixel-bound scale of about 5.8× for 3840×2160. Series S figures assume it is 3–6 times slower than the RTX 5070: about 3× where bandwidth limits the work and 6× where ALU does. None of the estimates below is measured. Each one has to be measured once the option is built.

### Options

| | Look, walking camera | Look, up close | GPU ms 1600×900 (5070) | GPU ms 4K (5070) | Files and tracks | Main risk |
|---|---|---|---|---|---|---|
| **A** tune | The bulb becomes a soft streak about 5:1 toward the viewer, which reads as "wet" | A blurred smear, still alone in black water. No door or canopy | +0.00 | +0.00 | `weathering.hlsli` (`WATER_ROUGH`, ripple amplitude, a horizontal `nWater`) and `spectest` checks. Specular track only | Physically wrong for *still* thaw water. Puddles lose their "standing water" read and look like the wet film |
| **B** SSR on coat surfaces | Reflections of on-screen objects, glossy on the film | Holes, edge fade, thickness errors behind posts and bench | 0.3–0.5 (half-res Hi-Z trace, resolve, extra normal and roughness MRT) | 1.5–2.5 | `renderer.*` (MRT, Hi-Z, first compute PSO, resolve), new `ssr.hlsl`, `scene.hlsl` outputs, `lighting.hlsli`. Engine or post, specular and coordinator (`tracks.json`) | Glossy film needs stochastic rays and a temporal filter Stalwart lacks, so it flickers on a moving camera. Fails off-screen and at edges |
| **C** planar re-render | A complete, correct mirror at half resolution, never cut off | Correct. Slightly soft, which ripple hides | 0.6–0.9 (vertex cost of 1.04 M vertices unchanged, a quarter of the pixels, sky again) | 2–3 | `renderer.*` (second camera, half-res HDR and depth, clip plane), `frame_setup.*` (mirror matrix), `scene.hlsl` (`SV_ClipDistance`, cheap variant), `weathering.hlsli`. Engine and specular | Series S cost 3–5 ms. One plane per render, while road height varies (`StreetPlan::DriveY`). Every future scene-pass feature is paid for twice |
| **D** ground-plane PPR, same frame (recommended) | The lit door, canopy, posts and wall mirrored exactly, from the picture already drawn. The bulb stays analytic | Looking down, the mirrored things are behind the camera and fade to today's sky term. Water reflects only about 2% there, so the loss is small | 0.08–0.15 | 0.35–0.5 at full res, or about 0.15 at half res | `renderer.*` (HDR UAV flag, `R32_UINT` buffer 5.8/33 MB, first compute PSO, clear and 2 dispatches between sky and transparent, timestamps), new `shaders/reflect_plane.hlsl` (needs a coordinator `tracks.json` entry), `scene.hlsl` and `weathering.hlsli` (alpha output, puddle env term), plane heights from `StreetPlan` (street interface), a new focused test. Engine or post, specular, street and coordinator | Off-screen content: top edge and behind the camera. Fog is computed along the straight path, not the mirrored path. First compute pass in the engine. Several water heights |
| **E** hardware ray-traced puddles shaded from the bake | Complete and correct off-screen | Correct geometry, but the shading (bake plus unshadowed lights) differs slightly from the shaded scene, so a seam can show where the reflection meets its object | 0.1–0.2 | 0.4–0.8 | `renderer.*` (DXR inline `RayQuery`, BLAS/TLAS for 725 k triangles, 40–80 MB), `lighting.hlsli`, `bake.hlsli` (lookup by triangle). Engine, specular, bake | Largest infrastructure. Series S ray tracing is weak (1–2 ms). Future destruction needs BLAS refits |
| **F** analytic reflector cards | A warm, door-shaped glow under each porch bulb, correct from every angle and off-screen | No silhouettes (posts, bench, railing) and no texture | <0.05 | <0.05 | Street (a card per porch from its door and canopy), `lighting.hlsli` (LTC rectangle lobe), engine (LTC LUT) | Covers only what is a card. ToyShop's proxy-quad problems (culling, authoring) return |

### How option D works in this renderer

1. **Pass 1 marks pixels in HDR alpha.** Puddle pixels write their mirror weight, the coat Fresnel times the puddle mask (above 0). Emitter pixels (`MAT_LAMP` glass and cores) write a flag. Everything else writes 1 as it does now. Pass 1 also writes the puddle's coat sky term, so the resolve can swap it out cleanly. Alternatively, the resolve can re-evaluate that term, because it depends only on R and `SkyRadiance`.
2. **Projection (compute, after sky).** Each depth pixel above a water plane is reconstructed to world space, mirrored about the plane `y = h`, and projected, and its encoded offset is `InterlockedMin`-ed into the uint buffer. Emitter-flagged pixels and pixels at depth 1 are skipped. Pixels on the plane cannot be sources, so the pass never reads a pixel that the resolve writes. Water surfaces are horizontal whatever the road's camber, so each plane is `y = h`, at most 2–4 heights sampled from `StreetPlan::DriveY` and `SidewalkY` near the camera. That is Cichocki's multi-plane case, which costs about 0.5 ms more on the GTX 1070 at 4K.
3. **Resolve (compute, before the transparent pass).** For each receiver pixel (alpha > 0), the pass decodes the nearest source, fills holes from neighbours, offsets the lookup by the ripple normal's xz as ToyShop does, and replaces the sky term with `weight × source colour`. Holes keep today's sky term, and the edge fades over the top 5% of the screen.
4. **The bulb stays analytic.** The projection pass skips emitter pixels, so the bulb's mirror image keeps coming from the sized `GGXSphereLobe` and its emitter cap. That lobe works off-screen and cannot be counted twice. The scene around the bulb comes from PPR.

Determinism: `InterlockedMin` gives the same buffer whatever order the threads write in, so `rendertest.py` hashes stay byte-identical. That property belongs in the new test, along with encode and decode round trips and the mirror projection checked against a CPU reference.

### Recommendation: D, with one piece of A

The puddle will mirror what the camera already sees above it (the lit door, the canopy, the posts, the dark wall) using the picture that has already been drawn, for about a tenth of a millisecond. The bulb stays the exact light reflection it is now, so it never disappears. Where the mirrored object is off the top of the screen or behind you, the puddle fades back to today's sky reflection. That happens mostly when you look down into the water, where real water reflects only about 2% anyway. A full mirrored re-render (C) would fix that edge too, but it costs 5–8 times as much and would take most of the Series S headroom. The piece of A worth keeping is physical and costs nothing: make the water normal horizontal (`(0,1,0)` instead of `pin.Ng`), and raise the ripple amplitude only when it is actually raining. Still thaw water should stay a mirror.

### Restart point (puddle reflections)

Waiting on the owner's choice. If the owner chooses D, the coordinator first adds `shaders/reflect_plane.hlsl` and a focused test, for example `tools/pprtest.cpp` registered in `tools/tests.cfg`, to `docs/tracks.json`. It also agrees the HDR-alpha contract with the engine and post tracks, and the plane-height interface with the street track. The specular track then changes `scene.hlsl` and `weathering.hlsli`, and the engine track changes `renderer.*`. Evidence: `halo_zoom` from the same camera and time, before and after, plus a second camera walking past the porch, plus per-pass GPU ms at 1600×900 and 3840×2160.

## Soft bulbs (2026-12-17)

Owner: "Soften the bulbs." In `qa_gothic_chandelier`, every living-room bulb was a flat white disc with hard edges, clipped at luma 255.

### Cause

- `EmitterRadiance` (`scene.hlsl`) gave every point of a bulb one radiance, `LightEmitterRadiance` = I · emitterTransmit / (pi r^2). The living bulbs come out at 15.35 × colour, or R 17.6, G 9.9 and B 3.9 after exposure. The tone curve (`post.hlsl`, ACES fit × 0.85) reaches 250 at about 3.6. All three channels clip over the whole disc and the neck, so you get a flat white cut-out. Its edge is the 12-sided lathe silhouette. B sits only just above the threshold, and the grain flips it in and out. That is why the old "all channels ≥ 250" count (251–340) was lower than the luma-255 count (342–417).
- `--debug-view emissive` shows the same disc without bloom or glass (`before/qa_gothic_chandelier__emissive.png`), so the emitter is the cause, not bloom and not the tulip. `--debug-light 22` isolates the middle bulb (living bulbs are lights 21–23). `bloom_only` peaks at luma 154 on each bulb, both before and after.
- **Brass arms (diagnosed here; fixed 2026-12-18 after the owner's decision 3, see "Reflections at the radiance you see").** `--debug-view specular --debug-light 22` (`before|after/qa_gothic_chandelier__specular__light22.png`) shows the stem and the far arm lit by one bulb along 0.2–0.3 m of their length. The colour there is clipped, at 0.8–1.0 of the emitter cap. The cause is the GGX tail of a source that is 50 times brighter than the bulb you see. Specular uses the light's full intensity, and for LIVING that is a sphere of radiance I/(pi r^2) ≈ 767. The visible bulb is calibrated to 2% of that (`living_emitter_transmit = 0.02`). The cap `min(spec, F · emitter)` in `LightBRDF` limits only the peak. Far from the mirror angle, the tail of the 767 source still exceeds the cap, so the `min` flattens it into a plateau along the flat-shaded tube facets. Specular anti-aliasing is not involved. The tubes are faceted, so `ddx(N)` is 0 on each facet. I tested an anisotropic specular-AA variant and it changed nothing (the specular view was identical), so I removed it. For the arms to agree with the dim visible bulb, the image-forming part of each lamp's reflection would have to use I · emitterTransmit. That also changes how much specular energy the room's glossy surfaces get. It is a light-contract decision for the owner, together with the bloom-threshold question the post track has open.

### Fix: a frosted envelope (`BulbEnvelopeProfile`, `scene.hlsl`)

A frosted bulb is glass lit from inside by a filament at the light's centre. The glass at p receives E = I cos(theta_i) / d^2 and passes it on through the etched surface in a lobe around the ray from the filament (Walter 2007). So the point that faces the camera looks down the lobe and shows a bright core, while the limb looks across it and is dim. The profile is D(mu) = 0.4 · (n+2)/2 mu^3 + 0.6 · 9 mu^16: a broad frost lobe plus the filament blurred through it. Each lobe integrates to 1 over the projected hemisphere, which gives three results:

1. Every point of the glass keeps its exitance.
2. A sphere keeps intensity I · emitterTransmit toward every direction. Its disc averages to the old uniform radiance, so the reflection cap in `lighting.hlsli` and the bake still describe the bulb you see.
3. By Gauss's theorem, the flux through any closed envelope equals the light's. The neck gets its share from the same formula through d and cos(theta_i), with no special case. It dims from the side and glows when you look up it at the filament.

Pixel prefilter: below 7 px of projected radius the core lobe fades into the broad one, and below 3 px the broad one fades to 1. Both stay normalised, so a distant bulb neither sparkles nor changes its brightness. Lenses (`MAT_LAMP`) keep the uniform disc. `light_desc.h` is unchanged.

Proof (`python -I review/specular/bulbs/profile_check.py`, standard library): each lobe and every fade mix integrates to 1.00000. Sphere intensity / (pi r^2) = 0.99995. Flux through the real LIVING lathe (globe, neck and base) / 4 pi = 0.975. The 2.5% deficit is where the shader keeps facets that lie inside the ideal sphere at the sphere's irradiance. The old uniform radiance on globe plus neck emitted about 1.2 times the flux. Across the disc, D is 6.4 at the centre, 1.19 at half radius, 0.39 at 0.7, 0.15 at 0.85 and 0.03 at 0.95.

### Evidence (`review/specular/bulbs/`, 1600×900, `qa_gothic_chandelier`, warmup 4)

Before and after are the same tree with only this change swapped in. Both compiled shader sets were built back to back (fog sources unchanged between them) and swapped into `build-spec/shaders`.

| | bulb 0 | bulb 1 | bulb 2 |
|---|---|---|---|
| luma 255 px, normal view (owner's measure), before → after | 417 → 116 (28%) | 390 → 146 (37%) | 342 → 103 (30%) |
| all channels ≥ 250 px, normal view | 311 → 166 | 251 → 200 | 340 → 143 |
| luma 255 px, emissive view | 220 → 102 | 309 → 142 | 156 → 74 |

- Luma across bulb 1, from the centre outward, in px: before 254.7 flat to the edge, then 189. After: 255 for 4 px, then 253, 249, 243, 239, 219, 197, 187. The bright core now rolls off through yellow to a soft orange rim.
- `bloom_only` peak per bulb: 154.5 before, 155.6 after. The total that bloom sees is unchanged, as the normalisation predicts. Kitchen pendant patch in `qa_gothic_hero_pair`: 233.4 → 233.2. Living bulb 1 patch there: 190.5 → 187.2.
- Deterministic: a second render of the after frame has the identical hash (`after/repeat/`).
- Scene pass GPU ms, `qa_gothic_chandelier`, 5 interleaved A/B runs, median: 1600×900 1.766 → 1.805 (+0.039, budget +0.05). 3840×2160 7.569 → 7.615 (+0.046, budget +0.2).
- Crops: `compare_normal_bulbs_4x.png`, `compare_emissive_bulbs_4x.png` and `compare_bloom_only_bulbs_4x.png` (each row is one bulb: before | after). Full frames and 1× and 4× crops are in `before/` and `after/`, with `metrics.json` and `timing.json`.

**Second close angle** (culture audit 2026-12-18): QA rendered the bulbs from `qa_gothic_chandelier_side`, the eye moved about 1.53 m sideways with the same target and 50° FOV, on the `13f2a22` build: `review/qa/chandelier-second-angle/` (full, emissive and fog-only frames for both angles; `quality-review.md` "Chandelier bulbs and halo from the second close angle"). The three globes stay distinct with graded warm rims. Bright cores still clip in both angles, which is the limit already noted above.

### Restart point (soft bulbs)

Done. If the owner wants a stronger or weaker core, change `BULB_CORE_SHARE` (0.6) or `BULB_BROAD_N` (3) in `scene.hlsl` and the matching line in `profile_check.py`. Then rebuild `build-spec` and rerun `bulbs.py --tag after --steps shots,timing,panels`. Brass arms: fixed 2026-12-18 (see "Reflections at the radiance you see").

## Mirrored puddles: HDR alpha tags and still water (2026-12-18, claude-3, branch `specular/ppr-tags`)

This is the specular half of the PPR contract (`docs/design/puddles-ppr.md`, "Contract settled", passes 1 and 4). It changes no picture while `[ppr] enabled = 0`.

### What changed
- **`lighting.hlsli`.** `CoatSkyReflection` is the coat's sky term, taken out of `AmbientLight` with the same expressions in the same order. It returns the sky radiance `env`, the Fresnel times coverage `E`, and the horizon × skyline × occlusion factor `k`. `AmbientLight` now adds `c.env * c.E * c.k`, as before.
- **`weathering.hlsli`.** It includes `ppr_shared.h` and adds four helpers:
  - `PprReceiver`: street standing water (`MAT_SNOW` kind 2), tested with `PprOnDisc` against `g.ppr.planeDisc` with `PPR_WATER_LEVEL_TOL` = 2 mm. It is false while `pprGrid.w == 0`.
  - `StillWater`: sets `coatN = (0, 1, 0)` and `specAA = 0`, so there is no ripple and no normal-variance widening.
  - `StillWaterSky(V)`: the sky the still water mirrors. It depends on V alone, so the resolve can repeat it.
  - `PprWaterWeight`: the same `CoatSkyReflection` call `AmbientLight` makes, `E.x · k`, times the camera leg's fog transmittance from `FogSplit`. That is the share of `env` in the final, fogged pixel, which pass 4 needs for `HDR += confidence · weight · (reflected − env)`.
- **`scene.hlsl`.** `pprOn = g.ppr.pprGrid.w != 0 && !DebugScene()`. The material-isolation views bypass PPR, as the design says.
  - The tag starts at `PPR_TAG_NEUTRAL`.
  - A receiver is made still before `ShadeLit`, and writes `PprEncodeReceiver(weight)` after it.
  - A `KIND_EMISSIVE` pixel whose `EmitterRadiance` is above 0 (a lit bulb or lens) writes `PPR_TAG_EMITTER`. An unlit bulb stays neutral, so it remains a valid dark source.
  - The output alpha is the tag. I did not touch the body of `EmitterRadiance` (codex's `LightFlicker` line).
- **The weight reaches 0 where the water does.** The weight carries the coat's coverage. Only pixels of the water mesh can be receivers, and only inside the disc and within 2 mm of its level. So a reflection cannot appear outside the drawn water. The street disc has no soft shoreline or snow on it (`VF_NO_SNOW`); its edge is the mesh rim.

### DXIL (`dxc -dumpbin`, against `origin/main` 6da28cb built the same way)
- Every `.cso` except `scene.ps.cso` is byte-identical: `scene.vs`, `sky`, `shadow`, `post`, `bloom`, and both `reflect_plane` entries.
- In `scene.ps`, I removed the SSA numbers and compared the instructions as multisets.
  - **Removed (68 lines):** 67 `phi` nodes and 1 metadata line. No arithmetic instruction, texture read or constant load is gone, so every instruction of the old path, `AmbientLight`'s coat term included, is still there.
  - **Added (204 lines):** the gated code. That is constant loads of register 26 (`pprGrid`, offset 416) and of `planeDisc`, the disc test, a second `FogSplit` (`Exp`), the weight's `CoatSkyReflection` (`Sqrt`, `Exp2`/`Log` for `pow`, `Saturate`), and the `phi` nodes that merge the tag into output 3.
  - The only change outside that code is one hoisted branch condition (`flags & 256` folded into an `and`), which is control flow only.
- So with `pprGrid.w = 0` the colour is computed by the same instructions, and the alpha is the constant 1 it was before.

### Checks
- `build-ppr-tags`: 0 warnings. `run_tests`: 19/19.
- `spectest`: 98 checks, 0 failed (60 before). The new checks:
  - **Coat sky sweep.** A C++ copy of the old inline term against a C++ copy of `CoatSkyReflection`, over 810 cases (view, tilt, roughness, coverage, specAA): bit-exact. Source checks tie each expression of the copy to the HLSL text, and check that `AmbientLight`, `PprWaterWeight` and `StillWaterSky` call it as described.
  - **Tags.** FP16 round-trip of the receiver tag at 4,097 weights in [0, 1], within 2⁻¹⁰. A weight of 0 still marks a receiver and decodes to 0. Emitter and neutral classify correctly.
  - **Disc.** Inside toward each of the 20 rim vertices of `entrance_2_approach` (10.8, −0.010, −6.6, r 1.2) the pixel is a receiver; 1 mm past the rim it is neutral with weight 0. Within 0.9 × tolerance of the level it is a receiver; above 1.5 × tolerance, and at the dip floor 1.35 cm down, it is not. Non-water and PPR-off pixels are neutral. Coverage 0 gives weight 0.
  - **Source checks.** The `PSMain` gate, the emitter tag, the receiver tag and the output alpha.
- **Mutation self-check** (shader source edited, `spectest` run, file reverted):
  - `PPR_WATER_LEVEL_TOL = 0.02`: 2 failures (the tolerance range, and "not a receiver … at the dip floor").
  - Dropping `* fogTrans` from the weight: 1 failure ("PprWaterWeight is AmbientLight's coat term times fog transmittance").

### References
- Cichocki, PPR (cited above, slides 42–47): the resolve replaces what the reflector already shows with the projected source. This change only exports the sky term that the swap needs, not the shading itself.
- Lagarde, *Water drop 3b* (cited above): a thick puddle uses a flat normal and full water gloss. This is why the active disc drops its ripple and specAA while PPR is on.
- [Half-precision floating-point format](https://en.wikipedia.org/wiki/Half-precision_floating-point_format): binary16 has an 11-bit significand. So in [2, 4) the receiver tag steps by 2⁻⁹, and a rounded weight is within 2⁻¹⁰. spectest's `Half()` models that rounding.

### Not verified
- No GPU run. The coordinator renders the 21 review views against main for the byte-identical gate. The DXIL argument above is static.
- The C++ copies in `spectest` are mine: the bit-exact sweep proves that the factoring is an identity on the copied expressions, and the source checks tie the copies to the HLSL text. The DXIL multiset is what shows the compiled shader kept the old arithmetic.
- The PPR-on path has never run. Whether the weight matches what the resolve needs will be measured once the engine draws `ppr_confidence`.

**Task log:** 2026-12-18 12:13 CT · claude-3 · specular · PPR HDR alpha tags (emitter −1, receiver 2 + weight), still water on the active disc, `CoatSkyReflection` shared by `AmbientLight`, the weight and `StillWaterSky` · spectest 98/98, run_tests 19/19, only `scene.ps.cso` changed (removed lines: `phi` and metadata only), 2 mutations caught

## The rain film keeps its own roughness (2026-12-21, claude-1, branch `specular/film-blend`)

**Cause.** `ApplyWetness` mixed the film's roughness, f0 and normal into the coat by the film's *coverage*. A bare surface starts at
the unused default roughness 0.05, so the thinner the film, the closer it came to a mirror: 6.75 % on a vertical face at
wetness 0.6 gave 0.061 where `WET_FILM_ROUGH_DAMP` says 0.22. On the entrance door the lamp showed as a ruled disc.

**Fix.** `FilmShare(coat, film)`: the share of the resulting coat that is film, `film (1 - coat) / (coat + film (1 - coat))`. Coverage
says how much coat there is, the share says what it is made of. A bare surface gives 1, a full glaze 0. The puddle's damp ring
smooths the film's share only, so it no longer rewrites a snow glint's coat.

**Tests.** spectest: bare surface at 1 to 100 % coverage, full glaze, half glaze, monotonic share, and the shader text. The
functions are tested as a C++ copy pinned to the shader text. With main's shader 3 checks fail, as they must. run_tests 28/28, 0 warnings.

**Look** (`review/specular/film/sheet_*.png`: before, after, difference x4; 1600x900, main 5d09673; not committed).
Share of channels changed by more than 8 of 255, frame mean before and after:

| View | > 8 | Mean | What changed |
|---|---|---|---|
| street_porch | 0.81 % | 100.78 -> 100.85 | ruled lamp disc on the canopy's underside is a soft glow; sparkle on the wet wall is gone |
| street_entry | 0.52 % | 96.86 -> 97.06 | lamp streak on the drive slightly wider; the asphalt still reads as wet |
| street_parking | 0.49 % | 80.50 -> 80.70 | wider glow on the facade and on the cars' edges |
| street_overview | 0.20 % | 70.27 -> 70.28 | lamp spots on the ground: dimmer core, wider rim |
| door_1, entrance_approach, street_sidewalk, qa_gothic_streetlamp, intercom_close | <= 0.03 % | within 0.11 | no visible change |

**GPU** 1600x900, budget main + 0.05 ms (steadyab, 3 rounds): street_entry -0.053 ms (noise 0.188), street_overview -0.034 (0.351).
Both within noise, and the noise is larger than the budget, so this shows no sign of a cost but does not prove 0.05 ms.

**Left as it is.** `Surface.coat` is still max(coat, film), not their union. The 2.5 %-wide rim of a puddle still mixes by coverage.
The canopy's underside still carries a rain film it should not have: only the doors write the rain shelter.

## Cloth: washing, lines, rugs, refuse (2026-12-21, claude-2, branch `specular/cloth`)

`ShadeCloth` was the coordinator's placeholder: one pink-beige per object. Now `src/shared/cloth_shared.h` says what a
piece of cloth is and how it is dyed (compiled by HLSL and C++), and `shaders/life.hlsli` shades it.

### References

- White cotton: L* 84.9 as woven, 90.6 to 92.4 bleached (Table 3), which is Y 0.66 and 0.78 to 0.81. Strong for the
  fabric (measured; 97 % cotton, 3 % spandex). [UVA-assisted bleaching of cotton/spandex](https://pmc.ncbi.nlm.nih.gov/articles/PMC8985145)
- Whites were boiled with soda or soap against yellowing and a grey film, then blued in the last rinse. This sets the
  three ends of the white range: blue-white, yellowed, greyed. Good for the practice, a guess for the amounts.
  [Glavred](https://glavred.net/life/amp-nastoyashchee-nakazanie-a-ne-stirka-zachem-v-sssr-na-samom-dele-varili-i-podsinivali-bele-10771427.html),
  [Russia Beyond on Soviet washing](https://www.rbth.com/history/333917-soviet-washing-laundry/amp) (bed linen, shirts, towels)
- Bed linen dried on ropes between poles in the yard, near the carpet frame. Good.
  [Gateway to Russia on the Soviet courtyard](https://www.gw2ru.com/lifestyle/234631-typical-soviet-courtyard)
- Soviet workshop carpet, 1951: rows of octagonal Tekke guls, red ground, ivory, burgundy, navy and ochre, fine
  borders. Good for the pattern and colours; it is a seller's listing, and the origin rests on its seal.
  [Chairish](https://www.chairish.com/product/31228694/tekke-pattern-rug-1951-with-factory-seal)
- **Not found:** a measured albedo for dyed household cotton, and a free photo of washing on a Soviet balcony. The dyed
  colours, the 60 % white share and the waffle towels are judgement, not measurement.

### What was built

- `ClothKindOf`: laundry, rope, rug, refuse, tarpaulin, paper, painted, flower. Facade cloth follows the seed ranges;
  it is the only `VF_NO_SNOW` cloth above 2.45 m (lowest facade garment 2.52 m, highest such courtyard cloth 2.32 m).
  Car cloth goes by `VF_VEHICLE`. The wreath's seed search in `scenery_statue.cpp` still gets its red.
- `ClothDyeOf` and `ClothWeave`: 60 % white or off-white, then washed-out blue, grey, navy, red, ochre, green, brown;
  plain, stripe, check, towel bands, waffle; a stitched hem. Every pattern is box-filtered by the pixel footprint and
  fades to its own average, because 4x MSAA cannot smooth an edge inside a triangle.
- `ClothRug`: guls on madder red. With the rug's size it is centred and gets a lozenge border; without, the field runs on.
- The cotton_jersey scan (set 20) gives the loops: normal, and shade around its own mean, so the dye sets the colour.
- Washing is wetter toward the hem, per piece. Light passes through it: `ClothThrough` sets `Surface.through` and
  `ShadeLit` adds the far face's diffuse light in the same loop over the lamps. A lamp or the sun lights one face only, so one
  shadow lookup, for the face that looks at the light (`LitFace`), serves both. The first version called `ShadeLit` twice.
- Cotton and pile no longer carry the glossy rain film that `ApplyWetness` puts on walls.
- Courtyard cloth now says what it is (`ClothSeed`), so the rug on the carpet frame is a rug and the pole lines are cord.

### Cloth shape (`src/geometry/hung_cloth.*`, after the r1 verdict "stiff boards")

Photos read on their Wikimedia Commons pages, nothing downloaded, and what was taken from each:

- [Clothes lines in Sergievsky (Tula Oblast)](https://commons.wikimedia.org/wiki/File:Clothes_lines_in_Sergievsky_(Tula_Oblast).jpg),
  a Russian yard with T-posts: pieces pegged at two points, tops scalloped between pegs, tops pegged by the hem with
  sleeves hanging lowest, trousers by the waist, the line itself barely visible.
- [Washing line (6053908942)](https://commons.wikimedia.org/wiki/File:Washing_line_(6053908942).jpg): a sheet's folds
  leaving the peg at an angle, a small shirt and sleepsuit thrown over the line, pegs leaning at different angles.
- [Clothes pegs on line](https://commons.wikimedia.org/wiki/File:Clothes_pegs_on_line_20170903.jpg): a sprung peg stands
  mostly above the line, its two legs spread at the top; the line is a twisted cord, thin beside the peg.

One cause makes the shape. The cloth between two pegs is 3 to 10 percent longer than the gap (`ClothSlack`). That slack
sags the top edge (a parabola of sag d is 8/3 (d/g)^2 longer than its span g) and sets the depth of the folds (a wave L
that takes up slack e has amplitude L sqrt(e)/pi). Folds fan from each peg (`ClothFold`) and run out into a swell at the
hem (`ClothSwell`). Each row is then laid out so that its length along the folds stays the cloth's width, so the sides
draw in by what the folds take up. The lean is wind drag over the piece's own weight, wet or dry, along
`SCENE_WIND_TO_X/Z`. The slack range, the wind speeds (0.6 m/s in a loggia, 1.2 outside, 1.6 in the yard) and the
0.16 to 0.48 kg/m2 are estimates.

Kinds: sheets, towels and pillowcases (some thrown over the line), shirts by the hem, trousers by the waist, socks. A shirt
hangs upside down: its sleeves leave the body at the armpit, slope out to the shoulder and fall from there, and the collar is
lowest. Trousers are one curve from seat to cuff, each leg with its own bend, turn and tilted cuff. Socks have a round heel
and toe, and are never wider than their bend is round, or the inside of the bend would fold over itself.
Wooden pegs; loggia racks and pole lines are 4 to 5 mm cord instead of 12 to 16 mm rusty rod.

**What the artefacts were**

- *Yard sheet, dark rectangles and black specks:* not the bake. `Sheet()` in `scenery_life.cpp` gave every grid cell its
  own four vertices and flat normal, and pushed each cell out along that normal. Neighbours therefore differed in shade
  with a hard border and stood apart by a slit. It now shares vertices and has smooth normals; the carpet-frame rug
  used the same function.
- *Hard-edged dark triangles (r1, r2):* the sun shadow's filter. Two views were rendered four times with only the scene
  pixel shader changed (`review/cloth/proof`): as is; no sun shadow on cloth (shards gone); no vertex bake on cloth
  (shards stay); smooth receiver plane (shards gone, real shadow kept). `MakeShadowCoord` takes the receiver's slope from
  each flat triangle, so with a wide filter the depth it compares steps at every edge of curved cloth. `ShadowPlaneOf`
  (`lighting.hlsli`) works the same slope out of the interpolated normal. Only `MAT_CLOTH` uses it; other curved meshes
  could. It is safe where the normal follows the surface, and clamps at grazing light.

### Rounds and checks

| Round | Verdict (coordinator) | What changed for the next |
|---|---|---|
| r1 | shape fails: stiff boards | mesh rebuilt in `hung_cloth.*`, cord for rods, pegs |
| r2 | not yet: dark triangles, straight-cut outlines | `ShadowPlaneOf`, curved sleeves, legs and socks |
| r3 | **look pass** (2026-12-21) | collar corners eased; then the triangle cut, old beside new in `sidebyside/cut_near.png` and `cut_far.png` |

Renders are in `review/cloth/r1` to `r5` and `sidebyside` of the shared checkout, not committed. The laundry photos
were read on their Commons pages and not saved; the photo on disk (`tomsk_panel_khrushchyovka.jpg`) shows no washing, so no side-by-side with a
photo exists.

After the cut round (2026-12-21); triangles and startup are measured against main 9ccb920, with the same code but the cloth:

- Whole scene 1,430,094 triangles against 1,400,142: **+29,952**, with yard, loggia cords and pegs (+59,558 before the cut).
  Where the triangles went is decided by how near anyone gets: the rear facade (over 12 m from any camera with a view of
  it; two roof cameras are nearer but stand above its edge) and the block across the yard (over 50 m) lost rows, columns and the pegs' second slat; the front above the third
  floor lost only rows. Folds run down the cloth, so rows cost little shape. Coarse columns sit on the pegs and midway
  between them, because a grid that missed the midpoint lost the scallops (`spectest` caught that).
- Rows keep their length: mean error 0.55 %, worst 3.4 %. 330 pieces, 640 pegs, 40 pieces thrown over the line.
- **`BuildScene`: +0.12 s** (limit +0.15 s), median of seven interleaved pair differences, 9.17 s against 9.04 s. The margin
  is thin: two pairs were over (+0.23, +0.25 s), and a slow main run spoiled one (-1.44 s). Before the cut it was +0.32 s in
  the same test, and the stages said why: generation +0.02 s, AO bake +0.21 s, light bake +0.12 s.
- **GPU at 1600x900: not proven** (limit +0.05 ms). `steadyab`, three rounds: `street_overview` 4.213 to 4.305 ms, +0.092,
  noise 0.369 (rounds +0.131, +0.092, +0.016); `street_entry` 2.602 to 2.731 ms, +0.129, noise 0.247 (+0.041, +0.141, +0.015).
  Every round is positive, so some cost is likely. Before the cut the same views gave +0.168 and +0.035: `street_entry` rose
  with fewer triangles, so the run cannot resolve 0.05 ms.

**Next step for anything with many smooth vertices (not built):** let the bakers cast a few given points and blend.
`BakePoint {pos, normal, flags}` and `BakeBlend {vertex, point[4], weight[4]}` in `SceneGeometry`; a blended vertex is not ray
cast. AO blends the value, the light bake blends the unpacked groups and packs per vertex as now, so `bake.hlsli` and the GPU
do not change. Empty lists must give a byte-identical bake; weights that do not sum to 1 and a vertex named twice must fail.

**What still gives it away:** at 0.7 m the collar is still a tab with three straight edges, and shoulder seams and cuffs are
straight segments; cloth does not move in the wind; a shirt has no buttons, placket or cuffs, and is one layer; every
sheet is ironed flat between its folds, with no creases from wringing; the rug's guls are cleaner than a real worn rug's.

## White specks: a lamp behind the face (2026-12-22, claude-2, branch `specular/lamp-horizon`)

Single white pixels on the sides of the stairwell window's middle bar (view in the test config only: 1.75 m in front of
`entrance_2`, looking up at the window). They came from the direct highlight of a lamp and stayed on the same texels.

- **Cause.** The stair lamp stands 0.25 m behind the glazing, on the axis of the bar, so its centre is about 3 cm
  *behind* the bar's side face. `LightBRDF` tests only the normal-mapped normal; bumps that lean 3 cm toward the lamp got
  its full highlight. Ruled out one at a time on the same crop: sun shadow, wet film, paint gloss, view angle.
- **Fix.** `LampAboveHorizon` (`lighting.hlsli`) scales a lamp's falloff by the share of its sphere above the face's own
  plane; a lamp wholly behind is skipped by the loop's existing range test. Cloth is lit from either side, as before.
  The first try used `LIGHT_SOURCE_RADIUS` (0.18 m) and cured nothing: at 3 cm that sphere is still 42 % visible.
- **Checked.** Specks gone. Ten review views before and after: at most 0.30 % of pixels differ by more than 4/255, all
  slightly darker. `spectest` +7 checks. Cost at 1600x900: street_overview +0.21 ms (noise 0.35), street_entry +0.14 ms
  (noise 0.24); it was slower in every comparison, so treat about 0.15 to 0.2 ms as real.
- **The flecks of 2026-12-21 are something else.** "46 of 1200" were pixels in one 40x30 crop of `street_parking`, only with
  the reflection probes switched on (paused branch `engine/refl-probes`), not captures; nothing on main shows them (codex,
  2026-12-22). `MirrorLights` and the
  fog keep their own light loops and were not changed.

## Ingenuity

- **Lamp horizon (2026-12-22).** Reuse: one height above the face's plane decides the highlight, the diffuse light and
  whether the lamp is worth shading at all, for every surface and lamp. Shortcut: the visible share is linear in height, not
  the exact cap of a sphere; it shows only within one lamp radius of the horizon, 2 to 10 cm. How did they: the usual cure
  is a horizon test per normal-map texel; the flat face's plane is enough here, because the lamp was behind the whole face.
- **Rain film (2026-12-21).** Reuse: one share drives roughness, f0 and normal, for walls, cars, asphalt and glaze alike, and the
  damp ring uses it too. Shortcut: one coat lobe stands for glaze and film together, so a half-glazed wet tile shows one
  averaged highlight instead of a sharp and a broad one; it breaks on chipped wet tiles seen close to a lamp. How did they:
  the disc was measured before it was touched; a lobe that falls to a fifth in half a degree could not come from the enamel.
- **Reuse:** `src/shared/cloth_shared.h` (2026-12-21) is one palette and weave function of a seed and metres:
  `ClothDyeOf` and `ClothWeave` dye the washing today and can dye the interior track's curtains, flags or upholstery,
  `ClothSeed(kind, u)` lets any generator say what its cloth is, and `ClothPegU`/`ClothFold` give the mesh its
  broad folds and the shader its fine ones from the same pegs. `HangPiece` hangs both the balconies and the yard. From the lighting work, two shared expressions keep what you see directly and what you see in a reflection from drifting apart.
  `LightSeenTransmit` (`light_desc.h`) is "the radiance you see" of a lamp. The visible emitter uses it
  (`LightEmitterRadiance`, `scene.hlsl`, through `BulbEnvelopeProfile`, whose disc average is exactly that value), and
  so does every reflection of a point light: the GGX, coat and sheen lobes, the reflection cap, window panes through
  `MirrorLights` and the fixture glass. The bake, the fog and the visible bulb compile the same file. `CoatSkyReflection`
  (`lighting.hlsli`) is the sky a coat reflects. `AmbientLight` adds it to every coat, the mirrored-puddle receiver
  tag encodes its share as the weight (`PprWaterWeight`, `weathering.hlsli`), and the engine's resolve subtracts `StillWaterSky` where a
  projected reflection replaces it (#39 merged; the engine passes are in review). The puddle keeps a bulb as the
  analytic `LightSeenTransmit` lobe and the projection skips emitter-tagged pixels. So a bulb seen directly and in the
  water cannot disagree, and the sky the swap removes is exactly the sky it added: no energy gained or lost.
- **Shortcut:** For cloth (2026-12-21) I avoided a texture per garment and a front-only sheet; both faces share their
  uv, so stripes match through the cloth. Taken on purpose: a shirt or a trouser leg is one sheet
  bent into a half tube, not front and back, which breaks when you look straight into a cuff or a waistband. For lamps, I avoided three shortcuts that fail up close or from another angle. One was making the brass
  rougher or darker. That fixes one camera and breaks the material everywhere else. The second was a per-light
  "specular scale" knob, which Epic itself labels as not physical. The third was a tighter cap, which only moves the
  plateau. The shortcut I took on purpose: the shade's own glow is not a reflection source. It breaks for a mirror
  that sees the kitchen's opal bell side-on (the window pane from inside, see Gaps), where the bell should appear as
  a large dim disc around the bulb's image. For the chandelier's tulips it is below 4% of the image and does not show.
  Earlier (soft bulbs): one fixed frost lobe pair for every bulb, which breaks for clear bulbs and Lambertian opal globes. Mirrored puddles (2026-12-18): the active disc is made perfectly still and its weight treats the reflected leg like
  the camera leg's fog (one `FogSplit` transmittance, no in-scatter along the mirrored ray). Where it breaks: once rain
  ripples are agreed, a still mirror over rippled neighbours will read as glass. And in thick fog a far source's
  reflection carries the fog of its own sightline rather than of the mirrored path, so it looks a little too clear.
  The emitter tag goes by `EmitterRadiance > 0`, so a switched-off lamp is a (dark) source and not an
  emitter, which is correct but untested on the GPU.
- **How did they:** For cloth: `spectest` hangs the shipped scene's own 327 garments on the CPU, reads each with the
  shader's code and shows each rule a planted mistake it must refuse. No cloth simulation runs: folds, sag and
  narrowing all follow from one number, the slack, and a test measures that no row stretches. The dark triangles were
  traced by rendering four shaders that differ in one switch, not by argument. A sheet glows with what lies behind it because its
  far face is lit in the same `ShadeLit`. For lamps, the approach was to measure before building. The 50× figure came from reading the light
  contract, not from tuning. The fix is one multiplication by a value that already existed. In the specular view
  from one bulb, clipped arm and stem pixels went from 506 to 0, and from the second angle from 623 to 84. Every
  remaining pixel is a true mirror glint of a clipped bulb. Street-lamp reflections on wet paving are byte-identical,
  which proves that "all lamps" changed only where a lamp's visible emitter differs from its light. Earlier (soft
  bulbs): a hot core that follows the camera, with its total light provably unchanged (`profile_check.py`, every
  lobe integrates to 1.00000). Mirrored puddles: the factoring was proven before anything was added. The disassembly lost only `phi` nodes and
  metadata, every other shader is byte-identical, and a CPU sweep of 810 cases is bit-exact. Two mutations of the
  production shader (level tolerance, fog factor) each fail spectest.
