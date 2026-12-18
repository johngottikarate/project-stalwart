# Director track report

Files: `src/director/director.cpp`, `src/director/director_impl.h` (the `Director::Impl` struct, also read by the test),
`src/director/signals.h/.cpp` (deterministic noise, flicker and bulb functions), `tools/directortest.cpp`,
and the `[director]` / `[shot.*]` sections of `data/scene.cfg`.

## Clock design

- **Scene time is separate from wall time.** `Update(realDt)` clamps `realDt` to 0..0.1 s (NaN counts as 0).
  Unless the clock is paused, it adds that to `sceneTime` (a double). `SceneTime()` returns it as a float for `FrameConstants.time`.
- **Shot state is explicit:** `shot`, `shotStart` (the scene time at which the shot began) and `loopStart`. When
  `sceneTime - shotStart >= duration` the Director cuts to the next shot. After the last shot it wraps if `loop = 1`.
  Otherwise it holds the final frame, and flicker keeps running.
- **Edge commands commit before time moves.** The order is pause, N/B, F, H, then the age adjustment, then the clock advance, then free-roam motion.
- **Everything visible is a pure function of the state.** Camera, flicker, scripted hero level, fog and age depend only on
  `(shot, sceneTime, shotStart, loopStart)`. As a result, `Seek(shot, t)` is exactly reproducible. It sets
  `sceneTime = sum of earlier durations + t`, clears free-roam, the H override and the `[ ]` offset, and keeps the pause flag.
  Seeking then playing gives the same result as playing from 0; the test checks this to 1e-3 m.
- **N and B never rewind the clock.** The new shot starts at the current scene time.
- **The H override and manual bulb ramps use a separate `liveTime`.** This clock is real time and is never paused, so H responds even while paused.
- **Camera:** the Director interpolates `from→to`, `look_from→look_to` and `fov→fov_to` with smootherstep of shot time / duration.
  On top of that it adds hand-held drift: two-octave gradient noise of scene time at 0.2–0.3 Hz, ±3.5 cm of translation and
  ±0.25° of yaw/pitch, scaled per shot by `drift`. Shots meet in hard cuts.
- **Points** can be `x, y, z`, `marker` (aim exactly at the marker), or `marker, dx, dy, dz`. The offset form is an extension
  that keeps the framing locked to the generated block. Markers are resolved once at Load. An unknown name is logged to stderr
  and falls back to `block_center`, or to the origin if that is missing.
- **Hero window:** at `hero_on_at` the bulb catches at 0.55, drops out, catches at 0.8, drops out again, then warms up to a
  steady 1.0 by 0.6 s. It stays on for the rest of the shot and is off in every other shot. H forces it on (the same ramp)
  or off (a 60 ms filament fade). The override lasts until H is pressed again, or N/B/Seek.
- **Flicker (`float4`):**
  - x is the stairwell tube. In a shot with `flicker_channel = 0` it is a tired tube at 0.92–0.97 with 25 Hz stutter bursts
    and dead spells that end in re-strike chatter, giving about 17 % of samples below 0.5. Otherwise it holds at 1, with a
    0.05–0.12 s blink (sometimes doubled) in about 1 of 3 seven-second windows.
  - y is the sodium hum, 0.93–1.0 and slow. It "breathes" between 0.7 and 1 if `flicker_channel = 1`.
  - z is the TV, at levels of 0.2–1 that change about 2.5 times a second at irregular boundaries, plus fast jitter.
  - w is a steady 1.
- **Age:** `age_start + age_rate * (sceneTime - loopStart)` plus the `[ ]` offset (0.08/s, applied in real time so it
  works while paused), clamped to 0..1. `age_reset_on_loop = 1` restarts the age clock at the loop cut. Set it to 0 to use
  raw scene time as the brief specifies.
- **Fog:** `FogDensityScale()` is the shot's `fog_scale`, eased toward the optional `fog_scale_to` with the same ease as the
  move. It changes instantly at a cut.

## Shot list (70 s loop)

| # | Shot | Time | Move | Intent |
|---|---|---|---|---|
| 1 | establishing | 0–14 s | Low push from the far SE courtyard corner, (46, 3.5, -84) → (33, 5.5, -62), aiming at mid-facade; fov 38→40, fog 1.45→1.0 | The block emerges as the fog thins. |
| 2 | facade_climb | 14–25 s | Hugging the facade at z ≈ -3 to -4.6, craning from 1.4 m to 15 m, aiming at a grazing angle along +X | Seams, sealant, loggia recesses and texture relief at grazing light. |
| 3 | hero_window | 25–43 s | `hero_window + (-6, -7.5, -36)` → `+(-1.5, -2.4, -13)`, locked on `hero_window`; fov 30→26; the light comes on at 9.5 s | The long wait: one dark window, then an old bulb stutters on. 8 s of lit window as we drift closer. |
| 4 | stairwell | 43–54 s | `entrance_2 + (-4, 1.6, -9.5)` → `+(-1.4, 1.5, -4.8)`, tilting up the stair glazing from +2.5 m to +6.5 m; drift 1.6; tube channel agitated | A nervous hand-held approach to the door while the fluorescent tube will not settle. |
| 5 | retreat | 54–70 s | Back and up from (-30, 3, -24) to (-62, 21, -90), the aim swinging past the west end toward the far block (-36, 22, 70); fog 1.0→1.7 | The main block dissolves into thickening ground fog. The far block's upper lit windows stay, above the height-falloff fog. |

The age creeps from 0.58 to 0.755 over the loop, so the block visibly weathers while you watch. It resets at the cut back to shot 1.

## Controls (InputState → behaviour)

| Keyboard / mouse | Xbox controller | Action |
|---|---|---|
| F | Y | Toggle free-roam. It starts at the current Director camera, and the fov eases to `free_fov` (60). |
| — | Either stick past 0.5 for 0.3 s (outside free-roam) | Auto-enter free-roam from the current shot camera (`pad_auto_free_roam = 1`) |
| W A S D | Left stick (moveX strafe, moveY forward) | In free-roam, move on the horizontal plane relative to yaw |
| Q / E | LT / RT (`rise` = RT − LT) | Move down / up |
| Shift | Left stick click | Move at ×4 speed (base 4 m/s) |
| Mouse (right button held) | Right stick (lookX right +, lookY up +) | Mouse: 0.12°/px. Stick: rate = 110°/s yaw, ×0.8 for pitch, `pad_invert_y` flips. Pitch is clamped to ±85° and the camera is kept at y ≥ 0.3. |
| Space | Menu | Pause scene time. The free camera still moves. |
| N / B | RB / LB | Next / previous shot, which also leaves free-roam |
| H | X | Toggle the hero window |
| [ / ] | D-pad left / right | Age −/+ 0.08 per second |

Scene time keeps running in free-roam, so events still play. Toggling back resumes the shot timeline at the current scene time.

**How controller input is combined:**
- Keyboard and mouse act immediately.
- The analog move, rise and look values are smoothed exponentially with a 0.08 s time constant (`pad_smooth_s`). The camera therefore eases in and out like a fluid head instead of twitching. At full stick, the camera lags about 0.16 m behind a keyboard move after 1 s.
- Velocity = keyboard directions + smoothed analog, clamped to length 1, times the speed. Combining the two inputs never exceeds 1× speed.
- Mouse and stick look add together.
- The smoothing state resets on Seek, on N/B, and on entering or leaving free-roam, so Seek stays deterministic.
- Auto-entry disarms after Y or N/B until the sticks are released, so you can leave free-roam while still holding a stick.

New `[director]` keys:
- `pad_look_deg_per_s = 110`
- `pad_look_pitch_scale = 0.8`
- `pad_invert_y = 0`
- `pad_smooth_s = 0.08`
- `pad_auto_free_roam = 1`
- `pad_auto_threshold = 0.5`
- `pad_auto_hold_s = 0.3`

## Test results

`build-director\directortest.exe`: **92 checks, 0 failed** (exit code 0). It is /W4 clean. The geometry track's `mesh_builder.cpp` now compiles into the core library as well. The test:
- prints camera, flicker, hero, age and fog every 0.5 s across the played loop, and checks that the loop wraps exactly once;
- checks Seek determinism: 25 seeks, each compared bit for bit after disturbing the state and against a fresh Director, plus seek vs play;
- checks that every camera sample at 0.05 s across all shots is in front of the facade (z < -0.5 when |x| < 36 and y < 30), has y > 0.3, and is finite;
- checks the hero window: dark before `hero_on_at`, exactly two stutters, steady by 0.7 s, dark in other shots, H on/off/override;
- checks flicker ranges per shot: tube below 0.5 for 17 % of stairwell samples and ≤ 1.6 % elsewhere; TV at 2.4–2.7 changes/s;
- checks age: rate, the `]` rate, the clamp, and that pause stops the clock; also the 0.1 s hitch clamp, the loop wrap, and the Status format;
- checks free-roam: it starts at the Director camera; W, Shift+D, E and Q (ground clamp) move as expected; 100 px turns 12°;
  pitch clamps at 85°; while paused the camera moves and time stops; F resumes the timeline camera; N/B leave free-roam;
  the hero event still plays in free-roam;
- checks the controller:
  - Pure analog forward moves along the view yaw, eased: 3.84 m in 1 s, ease-out on release, then a full stop.
  - lookX turns right at about 110°/s; lookY looks up, and `pad_invert_y` inverts it.
  - Rise lifts the camera.
  - Keyboard + analog at full deflection moves exactly 8 m in 2 s, the 1× limit.
  - The mouse still works with the stick.
  - Seek resets the smoothing.
  - Auto free-roam fires only after a 0.3 s hold above 0.5. It does not fire below the threshold, after a released hold, while disarmed after Y, or with `pad_auto_free_roam = 0`. It starts from the shot camera.
  - The Seek determinism check also runs with analog input in the disturbance;
- checks Load paths: unknown marker → `block_center` (with a stderr line), `marker, dx, dy, dz`, a missing `look_from`,
  `loop = 0` holding the last shot, and an empty shot list falling back to a default shot.

Sample status: `Stalwart | shot 3/5 hero_window t=4.2s age=0.65`.

## Known issues

- **The shots were framed without a renderer.** No engine or geometry existed during this work, so composition is unverified
  on screen. The camera paths assume the main block spans x ±36, z 0..12, and the far block spans x -45..9 at z ≈ 89–101.
  Tune `from`/`to` once `stalwart.exe --shot N --time T` renders.
- **Trees are placed by the geometry seed**, and one could intersect a camera path. Paths keep away from the facade's
  projecting entrance canopies (facade_climb runs at x -26..-22.5; the nearest stair bay is x -30..-27). Trees were not checked.
- **Free-roam has no collision** apart from the y ≥ 0.3 ground clamp. Flying through walls is allowed.
- **The H override outlives cuts**, which is deliberate ("toggle overrides"). N, B or Seek clears it.

## Contract requests

1. **(Optional) Add `float cutFade` to FrameConstants** (0..1 multiplier applied in post). With it the Director could dip to
   black at the loop wrap, as 2000s demos do. The Director would add an accessor once the field exists.
2. **Engine:** map Q → `InputState.down` and E → `InputState.up`. Fill the analog fields every frame, including outside free-roam, because auto-entry reads them; use 0 when the pad is idle or disconnected. Call `Update` every frame, even when paused. For `--shot N --time T`,
   call `Seek(N, T)` and then render without calling `Update`, or with `Update(0, {})`. Multiply the `[fog] density` by `FogDensityScale()` every frame.
3. **Geometry:** emit the markers `hero_window` (on the outer glass plane), `entrance_0..3` (at the door, at ground or plinth
   level) and `block_center`. Set `PointLight.flickerChannel` to 0 for stairwell tubes, 1 for sodium street lamps and 2 for
   TV-lit flats if any are added.
4. **Shading:** multiply `VF_STAIRWELL` glazing emission by `flicker.x`. Optionally tint a seed-chosen subset of `VF_GLASS_LIT`
   windows cold blue × `flicker.z` (the TV). Drive `VF_HERO` by `heroWindowOn`.

## Ingenuity

- **Reuse:** With the same scene and config, `Director::Seek` reconstructs the scripted camera and signals at a sampled shot time. The weather and physics tracks can use `Director::SceneTime()` as their scripted clock and carry their own replay state. `src/director/signals.h` also exposes the analytic noise, flicker and bulb curves.
- **Shortcut:** The scripted camera uses analytic two-octave drift in place of a simulated rig. Free-roam has a 0.3 m floor clamp and can pass through walls. Seek resets manual hero, age and free-roam state, but preserves the pause flag and live clock (`src/director/director.cpp:177–189`). The shortcut breaks for a live frame that followed manual input: Seek cannot rebuild it, because such a frame can depend on:
  - Pause and shot navigation. Pause gates scene-time advance, and next/previous starts another shot at the current time (`src/director/director.cpp:226–236`, `:315–322`, `:355–359`).
  - The manual hero toggle and its previous brightness. The ramp uses clamped `liveTime`, which advances while paused (`src/director/director.cpp:306–313`, `:341–346`, `:429–434`).
  - The manual age offset, integrated from held input and elapsed time even when paused (`src/director/director.cpp:348–353`, `:412–416`).
  - Free-roam toggles and stick-hold auto-entry, keyboard/mouse motion, filtered analog movement and look, FOV easing, and the free-roam flicker-channel override (`src/director/director.cpp:319–338`, `:361–392`, `:397–407`, `:419–426`).
- **How did they:** `directortest` compares five seeks per shot against both disturbed state after a reset by Seek and a fresh Director. Its play-from-start comparison checks camera position within 1 mm, target within 1 cm, and hero and age signals within 1e-4 (`tools/directortest.cpp:162–202`). Full live-frame rewind needs a recorded manual-input replay check that restores the starting Director state and replays per-update time deltas, pause and shot actions, hero and age inputs, and free-roam inputs. Verify the resulting camera and signals across pauses and restores.
