# Stalwart auto-exposure

The 2026-12-17 owner review kept the darker living room and declined a global −0.4 EV correction. Measured outdoor materials made the reviewed outdoor views 10–45% brighter while the living room became 22–42% darker. Preserve the approved room at its current exposure, and trial a bounded, view-dependent reduction on the street. Keep manual exposure as the shipped default until the owner approves the comparison. See [owner decisions 2 and 5](../../review/owner-2026-12-17/README.md#owner-decisions-2026-12-17-2235-ct).

## Research

- **Camera metering.** A uniform average gives every part of the frame equal weight. A linear mean gives a tiny, very bright source considerable leverage, and averaging log luminance reduces that leverage. Centre weighting gives more influence to the likely subject and less to lights entering at the edges. Nikon's D850 documents centre-weighted, spot, matrix and highlight-weighted modes. Matrix metering also uses scene cues such as composition. Confidence is high for Nikon's mode descriptions. Their tuning applies to that camera. [Nikon D850 manual, Metering](https://download.nikonimglib.com/archive7/dWDIo00NKDs4065tTNP93ROKMF83/D850UMNSG_NSGTH%28En%2907.pdf#page=148)
- **Human adaptation.** Pupil response changes light intake, while retinal adaptation changes sensitivity. Webvision describes an early cone phase in darkness and a slower rod phase that improves substantially after 5–10 minutes. Bright backgrounds reduce sensitivity to dim detail. Use the direction of the asymmetry to guide a seconds-long game response. Confidence is high for the qualitative mechanism and low for transferring laboratory times to this street. [Webvision, Light and Dark Adaptation](https://www.ncbi.nlm.nih.gov/books/NBK11525/)
- **Frostbite.** The course notes describe log-average metering, instability from bright flickering highlights, and the choice of a histogram to trim extremes. They also describe the ambiguity of reflected-light metering: dark material and dim illumination can look alike to the meter. That supports preserving authored interior exposure and anchoring outdoor metering to reference shots. Confidence is high for the published design and limited to the documented implementation. [Moving Frostbite to PBR, §5.1.1](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/course-notes-moving-frostbite-to-pbr-v2.pdf#page=85)
- **Unreal.** Epic documents a downsampled log-luminance Basic mode and a 64-bin Histogram mode. Percentile limits choose the contributing luminance range, while a metering mask gives centre pixels extra influence. Eye adaptation moves in stops per second with a linear segment far from target and exponential convergence near it. Dark-to-bright usually settles faster. Confidence is high for the documented behavior. These are design precedents for weighting, trimming and asymmetric transitions. [Epic, Auto Exposure](https://dev.epicgames.com/documentation/unreal-engine/auto-exposure-in-unreal-engine?lang=en-US)
- **Night photo examples.** A candlelit home portrait used f/2.8, 1/100 s, ISO 500 (about **7.3 EV100**). Nikon's Hong Kong street lit by storefronts and signs used f/1.8, 1/60 s, ISO 160 (about **6.9 EV100**). A published handheld night-street example used f/1.4, 1/80 s, ISO 6400 (about **1.3 EV100**). Compute equivalent settings with `log2(N² / shutterSeconds × 100 / ISO)`. Confidence is high for the reported settings and low for generalizing from three different subjects and creative exposures. The Stalwart controls below are relative gain in stops and require calibration from Stalwart frames. [PhotoPlus candlelit portrait](https://www.digitalcameraworld.com/tutorials/home-photography-ideas-no-flash-no-problem-shoot-candlelit-portraits) · [Nikon street photograph](https://brochures.nikon-asia.com/Brochures/ML/NSG_Z_Brochure_EN.pdf#page=11) · [PetaPixel night-street example](https://petapixel.com/2019/12/05/improving-your-nighttime-street-photography/) · [Frostbite EV100 equation](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/course-notes-moving-frostbite-to-pbr-v2.pdf#page=86)

## Meter and apply exposure

| Existing code | Proposed reuse |
| --- | --- |
| `src/engine/frame_setup.cpp` loads `[render] exposure` and builds `FrameConstants` from the Director or camera override. `src/shared/shader_shared.h` defines the shared constants. | Keep the existing base gain (1.15 in `data/scene.cfg`). Pass the resolved camera's exposure weight and calibrated reference to the meter. Use the same pose for rendering and exposure. |
| `src/geometry/interior_plan.h` has `FlatPlan`, `Room::inner`, `Opening` and the block-local-to-world transform. | Publish the living and kitchen exposure volumes from the built plan through the scene interface. Derive transition zones from traversable openings and their adjacent spaces. Closed walls, other floors and windows do not create traversal zones. |
| `src/engine/renderer.cpp` owns `SceneHDR`, HDR SRV transitions, bloom passes, post and GPU timestamp queries. | Meter the composed linear HDR scene after transparency and before exposure, bloom composition, grade or tone mapping. Schedule the meter after the existing HDR transition and before bloom pass 4. In auto mode, synchronize its gain output for both bloom and post. |
| `shaders/bloom.hlsl` builds a whole-image blur with no bright-pass threshold and firefly weighting disabled. Its tent-filtered quarter level applies `g.exposure` during the first downsample. `shaders/post.hlsl` exposes the direct HDR sample and uses `PostBloomComposite` from `src/shared/post_bloom.h`. | Read `SceneHDR` directly. Both bloom levels depend on the gain the meter is computing, so recovering their input by dividing by that gain would create a dependency cycle. The tent also spreads small lamps across meter samples. In auto mode, substitute the same resolved GPU gain for `g.exposure` at the two existing application sites, first bloom downsample and direct HDR in post. The second downsample and the composite consume already exposed values. Manual mode keeps the existing gain path. |

Start with a single compute group sampling a fixed 32×18 screen grid from `SceneHDR`. Use a fixed stratified footprint within each cell and a few point samples per cell. Bin each tap before averaging across taps so a bulb cannot contaminate an entire cell. Use integer centre weights varying smoothly from 1 at the edge to 4 near the centre. Use 64 log-luminance bins over an initial −16 to +16 stops in scene-linear units, with Rec.709 luma coefficients for the linear RGB input after confirming those are the working primaries. Put finite black in the bottom bin, clamp finite overflow in the top bin, and skip nonfinite samples. Trim by cumulative weight, including partial bins, and take the mean of bin centres between the 20th and 90th percentiles. Return base gain on empty input or an uncalibrated reference.

Use group-local integer counters, a group barrier, then a fixed-order reduction of the bins. Write one small GPU result per frame slot and synchronize its UAV write before the first bloom downsample and post read it as an SRV. No CPU readback is needed during play. Use the lamp-pan acceptance test to check for aliasing from the fixed direct-sample grid. Fixed sample locations and a modest deadband help keep small luminance changes from moving the exposure.

For exterior weight `w` in [0,1], compute:

```text
d = log2-meter reading in stops − outdoor reference in stops
outdoorEV = −min(max(d − deadbandEV, 0), maxCutEV)
appliedEV = w × outdoorEV
gain = baseExposure × exp2(appliedEV)
```

Record the trimmed meter value from an approved fixed-time `street_overview` frame along with its time, resolution and scene settings. Use that value as the reference, giving zero correction on the same frame. Evaluate brighter compositions on held-out angles. Cap the cut at 0.4 stops, which gives a minimum gain of about 0.87 with the 1.15 base. This caps the reduction on bright pavement and facades and never lifts the shadows. Keep the settled weight at `w = 0` inside the modeled flat, including the living room when looking through a bright window. Use `w = 1` on the street and the settled loggia, regardless of where the camera points. Place the transition at the doorway between the living room and the loggia. Preserve the existing tone curve and black point. Review shadow readability separately, since an exterior scalar reduction also darkens the pavement's shadows.

## Deterministic transitions

Use `Director::SceneTime()` and `Director::Camera()` from the same frame setup that calls `BuildFrameConstants`. For a scripted move through a doorway, author a transition start time on the Director timeline from the crossing and evaluate a clamped smoothstep from the starting weight to the destination weight. Use 0.5 s when moving outdoors and 1.5 s when moving indoors. This ramps the influence of the outdoor correction toward zero on entry. If the current meter has already stopped requesting a cut, the image returns to base exposure immediately. This is a deterministic transition envelope, with no promise of temporal smoothing for arbitrary luminance changes. Explicit camera cuts begin at the destination weight. When no timeline transition applies, including named QA views, arbitrary camera overrides and free roam, evaluate the weight from the current position along the opening's spatial ramp. Start with a 1 m ramp clipped to the valid passage and adjacent space. Free roam uses distance as the adaptation cue, so waiting in a doorway at a fixed pose leaves the weight steady.

The current HDR meter still reacts to changes in composition. The deadband, trimmed range and bounded correction limit the response, and a pan across flickering bulbs must pass visually before enabling the mode. Every frame derives its gain anew from time, camera and the current deterministic scene inputs. Repeated captures at the same time and view must match after cold start, seek, reverse scrub or a different prior view on the same build and runtime setup.

## Configuration and debug

Read the proposed `[render]` keys once in `ReadEngineSettings` in `src/engine/frame_setup.cpp`. Use `cfg.Int` for the toggle and `cfg.Num` for numeric controls. Use `cfg.Has` plus a nonfinite fallback for the required reference so a missing or malformed reference cannot silently become zero. Validate finite values and ranges before enabling the mode. Invalid or incomplete auto-exposure settings fall back to manual and log the reason once. The existing `[post] bloom_blend` remains an independent `cfg.Num` setting clamped to [0,1] with `POST_BLOOM_BLEND` as its default. It controls the existing composite and `bloom_only` debug output.

| Key | Initial value or meaning |
| --- | --- |
| `exposure` | Existing base gain, 1.15 in the scene |
| `auto_exposure` | 0 by default, 1 to enable |
| `exposure_outdoor_ref_log2` | Required when enabled, calibrated using `street_overview` |
| `exposure_outdoor_max_cut_ev` | 0.4 by default, valid range [0, 0.4] |
| `exposure_deadband_ev` | 0.1, nonnegative |
| `exposure_to_bright_s` / `exposure_to_dark_s` | 0.5 moving outdoors / 1.5 moving indoors, positive timeline durations |
| `exposure_portal_blend_m` | 1.0, positive spatial ramp length |

Extend the existing debug name lookup in `src/engine/frame_setup.cpp` and `--debug-view` in `src/engine/main.cpp` with `exposure`. Show the weighted histogram, trimmed interval, reference and meter readings, indoor/outdoor weight, requested correction, applied correction and effective gain. Show sample locations or weights over false-colour pre-exposure luma so QA can see why a chandelier, window or headlight influenced the meter. Bind diagnostic output only as needed and skip both the pass and its resource work in normal manual mode.

## Verification and cost

- Add `tools/exposuretest.cpp` (`exposuretest`) to `tools/tests.cfg` during implementation. Check uniform known luminance, centre weighting, cumulative trimming with partial bins, isolated bright and black outliers, all-black and invalid input, EV sign, zero at the calibrated reference, the 0.4-stop ceiling and config validation with manual fallback. Compare meter results with different base exposure and `[post] bloom_blend` settings on the same `SceneHDR` input. Check that a known gain reaches both bloom and post exactly once. Verify sample bounds at odd and tiny resolutions, continuity across both portal endpoints, floors and window edges, both asymmetric Director ramps, cut behavior, and time/pose evaluation in different orders. Compare GPU histogram and gain against the CPU reference with synthetic HDR fixtures in the later GPU verification.
- Verify byte-identical fixed-time captures after seek and prior-view changes. Compare manual vs enabled for `interior_living`, `interior_living_armchair`, `interior_kitchen_stove`, `street_overview` and `qa_gothic_streetlamp`, plus a lamp moving in and out of centre frame. Add a fixed camera looking out from the loggia beyond the doorway ramp and verify `w = 1` and the exterior cut rule at that pose. Capture the scripted crossing from the living room to the loggia and the reverse. Verify the weight reaches 1 in 0.5 s outward and returns to 0 in 1.5 s inward. Check the separate spatial ramp with fixed camera poses on both sides of the doorway. Check that settled interiors match on the same integrated post build, inspect unclipped pavement and readable shadows from two angles, and use a deliberate lamp flicker to reveal pumping or sampling alias.
- Target **≤0.10 ms added GPU time at 3840×2160**. Use the renderer's timestamp path to include metering dispatch, barriers and gain reads in the first bloom pass and post. Record per-pass and total deltas on the same post build, interleaving at least five manual/auto pairs on an idle GPU. Report median and worst sample for each view, hardware and build. If direct samples miss the budget, tune the tap count or grid size and rerun the pan, clipping and loggia checks. Measurements are pending implementation.

## Ingenuity

- **Reuse.** The geometry track's room and opening plan drives exposure through the same positions that define the real flat. The meter result gives QA a diagnostic for whether a hot frame comes from a handful of lamps or a broad rise in scene brightness.
- **Shortcut.** A global correction would darken the approved interior. A whole-frame RGB average would give lamp cores and bloom undue leverage. The camera region and weighted log histogram address those two failure cases independently.
- **How did they.** On a doorway move, the same room stays dark while the street settles as the camera steps outside. Scrubbing back lands at exactly the same exposure. The two-way crossing and byte comparison are the proposed proof.

## Owner decisions

- Use `street_overview` as the outdoor exposure reference.
- Cap the outdoor cut at 0.4 stops.
- Treat the loggia as outdoors.
- Use 0.5 s for the scripted transition outdoors and 1.5 s indoors.
