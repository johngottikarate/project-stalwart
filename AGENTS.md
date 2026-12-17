# Stalwart — instructions for AI coding agents (AGENTS.md)

This file and `CLAUDE.md` say the same thing. Codex and most agents read this one; Claude Code reads `CLAUDE.md`.

0. **Interrupted work first.** If `handoff/live/TASK*.md` exists and does not say `Status: done`, an earlier session stopped part-way. Run `python -I tools/handoff/resume.py` and continue from its current step after reading `HANDOFF.md`. Approvals recorded there belonged to that session: ask again.
1. Read `HANDOFF.md` from top to bottom before doing anything, then `docs/ARCHITECTURE.md`.
2. Follow `docs/WORKFLOW.md`. The session the owner talks to coordinates: it settles the shared contract first, delegates independent work to subagents that each own one track's files (`docs/tracks.json`), integrates and verifies the results, and keeps `HANDOFF.md` current.
3. Every system has a focused test tool registered in `tools/tests.cfg`. Before committing, run `python -I tools/run_tests.py <build-dir>` and `python -I tools/ci/check_pr.py --track <track> --head WORKTREE`.
4. Research real-world references before visual work and cite them in the track report. Prefer real geometry that holds up at close range to visual shortcuts.
5. Work on a `<track>/<topic>` branch. Each pull request covers one track and its title starts with `[track]`. Every commit carries a `Co-Authored-By:`, `AI-Agent:` or `Human-Only:` trailer.
6. Ask the owner before downloads, installs, deletions, pushes, merges, GitHub settings or `xbox` commands that change anything.
7. Update `HANDOFF.md` (state, measurements, the exact restart point) before stopping and well before usage runs out.
8. **Leave a trail as you go** (`handoff/README.md`). Keep `handoff/live/TASK.md` current at every step change: request, plan, current step, half-finished edits, next command, what waits on the owner. Claude Code saves checkpoints automatically through the hooks in `.claude/settings.json`. Other agents run `python -I tools/handoff/checkpoint.py --agent <name>` after each finished step and before long commands. Set `Status: done` when the task is finished.
9. **Build with ingenuity, as a habit.** The owner wants code that is impressive and shows ingenuity, in everyday work and not only in big features. Follow "How we build" in `docs/WORKFLOW.md`. In short: make one piece of work feed more than one system, take no shortcut that fails up close or from another angle, and answer the three questions under `## Ingenuity` in your track report (CI checks it).
