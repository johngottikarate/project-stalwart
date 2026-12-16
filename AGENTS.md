# Stalwart — instructions for AI coding agents (AGENTS.md)

This file and `CLAUDE.md` say the same thing. Codex and most agents read this one; Claude Code reads `CLAUDE.md`.

1. Read `HANDOFF.md` from top to bottom before doing anything, then `docs/ARCHITECTURE.md`.
2. Follow `docs/WORKFLOW.md`. The session the owner talks to coordinates: it settles the shared contract first, delegates independent work to subagents that each own one track's files (`docs/tracks.json`), integrates and verifies the results, and keeps `HANDOFF.md` current.
3. Every system has a focused test tool registered in `tools/tests.cfg`. Before committing, run `python -I tools/run_tests.py <build-dir>` and `python -I tools/ci/check_pr.py --track <track> --head WORKTREE`.
4. Research real-world references before visual work and cite them in the track report. Prefer real geometry that holds up at close range to visual shortcuts.
5. Work on a `<track>/<topic>` branch. Each pull request covers one track and its title starts with `[track]`. Every commit carries a `Co-Authored-By:`, `AI-Agent:` or `Human-Only:` trailer.
6. Ask the owner before downloads, installs, deletions, pushes, merges, GitHub settings or `xbox` commands that change anything.
7. Update `HANDOFF.md` (state, measurements, the exact restart point) before stopping and well before usage runs out.
