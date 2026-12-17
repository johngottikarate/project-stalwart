# Bake track report (precomputed lighting)

Status: not started. The coordinator created this file with the track (docs/tracks.json); the track replaces it.

## Restart point

Read the brief in HANDOFF.md ("In progress (2026-12-17): gothic lighting pass") and start at step 1.

## Ingenuity

- **Reuse:** planned: every switched channel will be baked separately into `SceneGeometry::bake`, read only through `shaders/bake.hlsli`, so a moved or switched light can be re-baked per channel by the next system.
- **Shortcut:** planned: avoided baking switched lights into one total; a single summed bake breaks the moment the living-room chandelier is switched off.
- **How did they:** nothing yet, because no work has been done in this track. Follow-up: the track replaces this answer with its measured result.
