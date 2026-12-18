# Independent light-switch circuits

## Decision

Use the four existing frame-constant slots for circuit controls. The Director's hero window and kitchen pendant are on `hero`, the chandelier is on `living`, public street and courtyard lamps (including the playground lamp and statue floodlight) are on `street`, and entrance and stair-landing lights share the `stairwell` control in the former spare slot. The stairwell defaults on, preserving the old steady lights and the flickering tubes. `--switch hero=0` takes precedence over the camera or Director hero level and switches the procedural hero window as well as the pendant.

The 1988 Soviet design standard ВСН 59-88 §8.1 specifies timed stair lighting in naturally lit residential stairs of three or more storeys, with landing controls and a common provision for dusk-to-dawn control of entrances and common areas. §8.4 leaves the actual control technology to the building project. This supports a shared **manual override** for the building common areas in Stalwart. The standard describes control functions. The physical branch topology of this fictional panel block is a design choice. [ВСН 59-88 §§7–8](https://dnaop.com/html/31200_10.html)

## Contract and data

`PointLight::routing` uses the original 32-bit slot and keeps the 80-byte structured stride. The low two bits select the circuit. Three bits encode steady or one of the Director's flicker signals. The remaining flags preserve the authored bake receiver footprint and allow a fixed-time capture to mute a source independently of the switch. Direct shading, fog, fixtures, and transparent glints consume the same circuit × flicker rule.

The three existing RGB9E5 rows hold the current authored pairs. Stair flicker 0 and street flicker 1 keep separate groups, and the four steady circuits can switch independently. The legacy aggregate for formerly unswitched steady lights uses a previously vacant slot so the default path retains its original accumulation and packing order. Another vacant slot remains. A future routing pair requires a distinct bake group and a matching test. The PPR descriptor slots, frame constant layout, and puddle interface retain their merged layout.

`--drop-circuit` is limited to fixed-time captures. It excludes the circuit's lights from the bake gather. Muted fixture records retain their positions, owner IDs, and shadow resources for comparison, so a dark lens cannot borrow another lamp or fall back to material emission. The comparison exercises a separate mute flag and an independently built bake. The courtyard receiver footprint stays fixed across both paths.

## Verification

- Rebasing onto PPR contract merge `59d9f93` kept `FrameConstants.ppr` at byte offset 384 and `FrameConstants` at 432 bytes. The final build is based on door-recess merge `598c34d` and passed those layout assertions.
- `lighttest` passed 467 checks. `layoutcheck --export` found exact flicker parity and stable ordering for all 34 scene lights after translating legacy circuit selectors to steady flicker. The stair tubes retain flicker 0 and the playground lamp retains flicker 1 (light index 31).
- `baketest` proves nonzero bounce for a flickering source, a zero level with its switch off, and exact equality of the remaining packed groups when that circuit is dropped.
- A CPU dump on `598c34d` matched the receiver table and every legacy contributing word across 157,617 packed records, 12,540,144 bytes per bake. The comparison maps the old steady group to group 4 in the new format. The full suite passed 19/19.

### Fixed-time captures on `598c34d`

The ordinary determinism comparison at 1280x720, shot 2, scene time 10.5 s, matched at two and five warm-up frames. Its SHA-256 is `ea9901c7e206cba97d5f1289fdb4575562bd67273f0491a2c69d8f7ee4dd2178`.

At 1600×900 with five warm-up frames, the 20 switch-off captures and their independent drop references matched byte for byte. Named views and the playground camera used scene time 10.5 s. The playground camera aims at lamp 31.

| View | Hero off | Living off | Street off | Stairwell off |
| --- | --- | --- | --- | --- |
| `qa_gothic_streetlamp` | exact | exact | exact | exact |
| `street_porch` | exact | exact | exact | exact |
| `interior_living` | exact | exact | exact | exact |
| `entrance_approach` | exact | exact | exact | exact |
| Playground lamp 31 | exact | exact | exact | exact |

The strict default comparison against main matched **16/20**. Every exception is an absolute maximum of **one 8-bit channel code**:

| View | Changed pixels out of 1,440,000 | Max |
| --- | ---: | ---: |
| `qa_hero_from_ground` | 2 | 1 |
| `entrance_approach` | 2 | 1 |
| `qa_gothic_streetlamp` | 8 | 1 |
| `qa_gothic_facade_halo` | 2 | 1 |

On `qa_hero_from_ground`, the two differing pixels were red-channel increments of one code. The `no_fog`,
`fog_only`, `indirect` and `no_bloom` A/B captures for that view all matched byte for byte. Together with the
packed-bake comparison, this is consistent with a sub-code-value lighting difference becoming visible when fog
and bloom are composed and converted to 8-bit output. The diagnostics did not identify the first differing
floating-point operation or prove a single cause for all four views.

The strict combined command exits 1 for those default differences. Raw PNGs and the per-pair hashes and maxima are in `review/switch/598c34d/comparisons.json` and its sibling capture folders.

### GPU timing

`street_porch` sees both district and porch lighting. RTX 5070, five alternating main/switch pairs per resolution,
30 warm-up frames, one discarded priming capture per pair. The timings are medians in milliseconds from the
shared `perfab.py` runner, with exclusive per-batch marker acquisition and the idle check before measurement.

| Resolution | Main GPU total | Switch GPU total | Delta | Scene median | Main / switch total spread |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1600×900 | 1.597 | 1.595 | -0.002 | 1.325 → 1.312 | 0.245 / 0.131 |
| 3840×2160 | 5.718 | 5.748 | +0.030 | 5.128 → 5.220 | 0.395 / 0.420 |

Raw runs and timestamp breakdowns are in `review/switch/598c34d/timing-1600x900.json` and
`review/switch/598c34d/timing-3840x2160.json`.

### Local checks

- `check_pr: OK`
- `check_pr_test: pass (0 failing checks)`
- `run_tests: 19/19 passed` (`build-switch`)

Task log for the coordinator

- 2026-12-18 11:33 CT · codex · coordinator delegate · independent light circuits, 20/20 switch-off matches · `docs/design/light-circuits.md`

## Ingenuity

- **Reuse.** The `LightRouting` contract drives direct light, fog, reflection, visible emitters and bounce. QA uses the same stable fixture ownership to compare runtime switching against a separately baked reference.
- **Shortcut.** Grouping solely by flicker leaves switched bounce behind, while erasing fixture owner records lets a dark emitter inherit a nearby lamp. The new bake groups and muted reference records cover both cases.
- **How did they.** The playground lamp can keep breathing while joining the street switch. The three-row bake handles both controls and preserves the original packed steady-light sum at equal levels.
