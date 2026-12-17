# Post track report (HDR post and atmosphere)

Status: not started. The coordinator created this file with the track (docs/tracks.json); the track replaces it.

## Restart point

Read the brief in HANDOFF.md ("In progress (2026-12-17): gothic lighting pass") and start at step 1.

## Ingenuity

- **Reuse:** planned: the debug views (`--debug-view`, `DEBUG_*` in `shader_shared.h`) will isolate bloom, fog and luminance for every later look-development pass, not only this one.
- **Shortcut:** planned: the current glare takes 40 spiral taps from the 1/4 and 1/16 bloom images, which breaks on any single bright source and stamps blocky copies of it.
- **How did they:** nothing yet, because no work has been done in this track. Follow-up: the track replaces this answer with its measured result.
