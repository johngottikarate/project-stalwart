# Stalwart: how the AI accounts work together

Stalwart is built by several AI accounts in turn (Claude Code, Codex and others). Each session may end without warning when its usage runs out. This file explains how a session splits the work so it stays fast, cheap in tokens and verifiable. `HANDOFF.md` records the project's state and restart point. `docs/tracks.json` lists who owns each file. CI checks the mechanical rules on every pull request.

## Every session

1. **Start.** Read `HANDOFF.md` from top to bottom, then `docs/ARCHITECTURE.md`. Run `git status --short --branch`, `git fetch` and `git log --oneline -5 origin/main`, and look for newer branches and pull requests. Preserve unfinished work (HANDOFF "Recovering an interrupted session").
2. **Take the coordinator role.** The session the owner talks to coordinates. It owns the contract: `src/shared/shader_shared.h`, `src/interfaces.h`, `src/config.*`, `CMakeLists.txt`, `scene_build.cpp`, the shader hooks, and the CI and process files. It also owns integration, performance, the full-scene verification and `HANDOFF.md`.
3. **Settle the contract first.** Before delegating, add the shared types, flags, entry points and config sections the tracks need, build, and commit. Tracks then work in parallel without touching each other's files.
4. **Delegate by track.** Give each piece of independent work to a subagent with a brief (template below). Each subagent owns the files `docs/tracks.json` assigns to its track and has one concrete completion check. Typical split: two build tracks plus one independent review track that builds validators and reviews the others.
5. **Integrate and verify.** Read each track's report, test output and captures yourself before accepting them. Build with the integration settings, run every registered test and look at the renders.
6. **Before stopping, and well before usage runs out,** update `HANDOFF.md`: what changed, subagent assignments and their state, measurements, verification actually done, open problems and the exact restart point (commands, files, next step). Commit it.

## When usage runs out mid-task

Any session can stop without warning. The next AI resumes from the `handoff/` folder (`handoff/README.md`), not from memory.

- **While working:** keep `handoff/live/TASK.md` current (copy `handoff/TASK_TEMPLATE.md`). Update it when the plan or the current step changes, when a subagent starts or reports, and before any long build or capture. Subagents keep the "Restart point" section of their track report current instead.
- **Checkpoints:** `tools/handoff/checkpoint.py` snapshots every tracked and untracked file (except gitignored ones) to the local refs `refs/checkpoints/latest` and `refs/checkpoints/auto/<UTC time>` and rewrites `handoff/live/STATE.md`. It never touches the working tree, the index or a branch, and keeps the newest 50 automatic snapshots. Claude Code runs it from `.claude/settings.json`: at most every 5 minutes while tools run, after every turn and after a failed turn. A new Claude Code session is told about an open task at start. Agents without hooks run it themselves after each step.
- **Resuming:** run `python -I tools/handoff/resume.py`. It takes a fresh checkpoint and prints the open task notes and the state: branch, unpushed commits, uncommitted files grouped by track, each track's restart point. Check those files against the notes, then continue the current step. Never discard or overwrite another agent's uncommitted files. Restore single paths from a checkpoint with `git restore --source=refs/checkpoints/latest -- <path>`.
- **Finishing:** fold the outcome into `HANDOFF.md`, commit, and set `Status: done` in `TASK.md`.

## Why this saves tokens

A subagent reads only its brief and its own files, not the whole history. The coordinator reads reports and diffs, not every file the tracks touched. Contract-first work means nobody rewrites someone else's code. One test per system replaces long manual checking, and the written restart point lets the next account resume without exploring again. Keep the split even when a task looks small enough to do alone.

## Subagent brief template

```text
You are the <TRACK> track on Stalwart (<one-line project summary>). Repo: <path>. Base commit: <sha>.
Other agents are working in the same tree. Stay strictly inside your files.
Why: <owner feedback or goal, with evidence: screenshot or capture paths>.
Read first: HANDOFF.md, docs/ARCHITECTURE.md, <reports and source files that matter>.
Step 1, research before building: <what to find>. Cite the URL, what it told you and how sure it is.
Step 2, build: <concrete scope, dimensions, interfaces to use>.
Files you own: <list, as in docs/tracks.json>. Anything else is a contract request in your report.
Build: cmd //c "tools\\build.cmd build-<track>". Captures: stalwart.exe --view/--camera ... --out review/<track>/...
Completion check: tools/<track>test.cpp (registered in tools/tests.cfg) checks <list>. Existing tests stay green.
Measure: per-pass CPU/GPU ms before and after.
Rules: references first, original work only, no downloads, installs or git state changes, standard-library Python.
Deliverable: docs/agent-reports/<track>.md (sources, what was built, verification, timings, gaps,
contract requests, exact restart point) and a concise final message.
```

## Branches and pull requests

- Work on a branch. Name it `<track>/<topic>`, or `coordinator/<topic>` for integration. `main` changes only through pull requests, and branch protection requires the CI checks to pass.
- One track per pull request. The title starts with the track: `[interior] Model the hero kitchen`. The coordinator's integration PR uses `[coordinator]`.
- Every commit names its author with a trailer: `Co-Authored-By: <AI model> <address>`, `AI-Agent: <name>` or `Human-Only: yes`.
- Pushing, merging and changing GitHub settings need the owner's go-ahead (HANDOFF rules).

## What CI enforces (`.github/workflows/ci.yml`)

| Check | Where | Run it locally |
|---|---|---|
| Track ownership per file and per config section, report updated, test registry complete, commit credit, no file over 2 MB | Linux, seconds | `python -I tools/ci/check_pr.py --track <track> --head WORKTREE` before committing; `--title "[track] ..."` after |
| MSVC `/W4` build with zero warnings, shaders through DXC | Windows | `cmd //c "tools\\build.cmd build-<track>"` |
| Every test tool in `tools/tests.cfg` | Windows | `python -I tools/run_tests.py build-<track>` |

Hosted runners have no GPU. Render captures, the determinism hash (`tools/rendertest.py`) and CPU/GPU pass timings run on the owner's PC. Record them in the PR and the track report. CI cannot judge whether something looks real. The review track and the owner do that with close-range captures.

## Changing the rules

New track: add it to `docs/tracks.json` (paths, config sections, report) in a `[coordinator]` PR. New test tool: add `tools/<name>.cpp` and a `[test.<name>]` section to `tools/tests.cfg` in the same PR. CI fails if either is missing.
