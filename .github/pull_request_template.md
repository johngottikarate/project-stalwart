<!-- Title: start with the track, e.g. "[interior] Model the kitchen and adjacent room". Tracks: docs/tracks.json -->

## What changed
<!-- Files and systems. One track per PR; contract changes go through the coordinator. -->

## References
<!-- Visual work: sources (URL + what each told you) are in the track report. Link the section. -->

## Verification
- [ ] `python -I tools/run_tests.py <build-dir>` passes (paste the summary line)
- [ ] New system → new or extended test tool, registered in `tools/tests.cfg`
- [ ] Captures checked at close range / walking height (paths under `review/<track>/`, not committed)
- [ ] CPU and GPU ms per pass, before → after (scene, hardware, build configuration)
- [ ] Fixed-time render is deterministic (`python -I tools/rendertest.py <build-dir>/stalwart.exe`), or the change is CPU-only

## Handoff
- [ ] Track report updated: what changed, verification, known gaps, exact restart point
- [ ] Commits carry a `Co-Authored-By:` (or `AI-Agent:` / `Human-Only:`) trailer

## Known gaps
