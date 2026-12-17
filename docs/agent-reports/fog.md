# Fog track report (lamp light in the fog)

Status: in progress. The coordinator created this file with the track (docs/tracks.json); the fog track's own pull request replaces it.

## Restart point

Read `handoff/live/TASK-fog.md` and continue from its current step.

## Ingenuity

- **Reuse:** planned: the lamp in-scatter reads every lamp through `LightShade` and `LightFalloff` in `src/shared/light_desc.h`, the same functions the direct light and the bake use, so the fog cone can never disagree with the pool of light it hangs over.
- **Shortcut:** avoided: a per-pixel raymarch with noise would need temporal accumulation we don't have, and it breaks the byte-identical fixed-time captures; the chord through each cone is integrated in closed form instead.
- **How did they:** nothing yet in this placeholder; the fog track's pull request replaces it with the measured cost. Follow-up: the fog track records milliseconds at 1600x900 and 3840x2160 in its report.
