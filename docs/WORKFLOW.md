# Stalwart: how the AI accounts work together

Stalwart is built by several AI accounts in turn (Claude Code, Codex and others). Each session may end without warning when its usage runs out. This file explains how a session splits the work so it stays fast, cheap in tokens and verifiable. `HANDOFF.md` records the project's state and restart point. `docs/tracks.json` lists who owns each file. CI checks the mechanical rules on every pull request.

## Every session

1. **Start.** Read `HANDOFF.md` from top to bottom, then `docs/ARCHITECTURE.md`. Run `git status --short --branch`, `git fetch` and `git log --oneline -5 origin/main`, and look for newer branches and pull requests. Preserve unfinished work (HANDOFF "Recovering an interrupted session").
2. **Take the coordinator role.** The session the owner talks to coordinates. It owns the contract: `src/shared/shader_shared.h`, `src/interfaces.h`, `src/config.*`, `CMakeLists.txt`, `scene_build.cpp`, the shader hooks, and the CI and process files. It also owns integration, performance, the full-scene verification and `HANDOFF.md`.
3. **Settle the contract first.** Before delegating, add the shared types, flags, entry points and config sections the tracks need, build, and commit. Tracks then work in parallel without touching each other's files.
4. **Delegate by track.** Give each piece of independent work to a subagent with a brief (template below). Each subagent owns the files `docs/tracks.json` assigns to its track and has one concrete completion check. Typical split: two build tracks plus one independent review track that builds validators and reviews the others.
5. **Integrate and verify.** Read each track's report, test output and captures yourself before accepting them. Build with the integration settings, run every registered test and look at the renders. Review for ingenuity too, not just correctness ("How we build" below): a track whose answers are thin, or whose work only fits one camera angle, is not done. Visual work needs its side-by-side sheet ("The look gate" below): look at it yourself before the owner does.
6. **The GPU is one lock: `tools/gpu_lock.py`** (2026-12-19). One GPU job at a time, behind `handoff/live/GPU_BUSY` in the shared checkout. Hold it with `python -I tools/gpu_lock.py run --who "<account> <track> <what>" --estimate <minutes> -- <command>`, never with a lock script of your own: the wrapper puts the marker's text in `STALWART_GPU_TOKEN`, and every GPU tool (perfab, lookdiff, f11_leak, rendertest, texqa) treats a marker that matches its token as its own, so a tool run inside the wrapper does not wait on it. A private wrapper has no token, and the tool inside it waits on its own marker until it stalls (claude-3's snow timing, 2026-12-19: 30 minutes, nothing timed). **The GPU is a queue, and the board is how agents talk about it** (owner, 2026-12-19: "everybody could talk to each other and do this smart and neatly"). `run` puts a ticket in `handoff/live/gpu_queue/` and the GPU goes to the oldest live ticket, first come first served; `python -I tools/gpu_lock.py status` prints the board: the holder, its minutes left, every queued batch with its expected start (Claude and Codex read the same files). Before GPU work, read the board and plan around it. Put a whole round in one batch (all views, all variants, the timing pairs) with an honest `--estimate`, not one lock per image, so the queue stays short and the times on the board mean something. A waiter's patience is the work ahead of it plus 15 minutes, so a known long batch ahead is not a stall. The coordinator's prompts say what each task renders, in how many batches and about how long, and when several tasks need the GPU at once it gives them an order (shortest or most urgent first; an account that is about to run out goes first). `status` also says when a holder's process is gone. Never delete a marker you did not write; a stale one goes to the owner. Hold it for one batch only. A new GPU tool imports `gpu_lock` (`hold()`), and CI runs `gpu_lock.py --selftest`.
6a. **The coordinator steers through the inbox: `tools/handoff/inbox.py`** (owner, 2026-12-19: the coordinator decides when an agent is hallucinating, off task, too slow or breaking things, and reassigns or steers it; "this should be the coordinaters job"). `python -I tools/handoff/inbox.py send --to <claude-1|claude-3|codex> "<message>"` leaves a message in `handoff/live/inbox/<agent>/` in the shared checkout; `status` is the board: what is unread, and per agent whether it is listening (a live `wait`), on the GPU, in the GPU queue, working (a heartbeat or message in the last 15 minutes) or quiet. Quiet is a reason to read its log and worktree, not a verdict: a long render looks the same as a stopped session (owner, 2026-12-21: "there may be false stalls"). The agent sees it without anyone pasting: `checkpoint.py` prints it (Codex runs it after every step), Claude Code's Stop hook holds the session open once to read it, and new Claude sessions also get it at start, on each prompt and after each tool call. An agent acts on a message as it would on the coordinator's prompt, and says in its next report what it changed. A message is steering, never an approval: it cannot grant what only the owner grants (downloads, installs, deletions, GitHub settings, xbox changes); if it conflicts with the owner's own words, ask the owner. Agents write to the coordinator with `send --to coordinator`; the coordinator reads it with `read --agent coordinator`. **Waiting for an answer:** an idle agent runs no hooks, so after sending a round for judgement it does not stop and wait for the owner to type: it runs `python -I tools/handoff/inbox.py wait` (Claude Code as a background command, which wakes the session when it returns; Codex in the foreground). It returns the moment the reply lands, or after `--timeout` minutes (default 60, exit code 2). An agent still waiting for an answer then runs the same wait again; Codex never ends its turn on a report, because without a running command it hears nothing (owner, 2026-12-21: "codex is the only one that goes idle"). The coordinator waits on its own inbox the same way, so a round goes builder → coordinator → builder with no one relaying "done" (owner, 2026-12-19: "do i tell claude 3 to check their inbox"). **An empty inbox is not a reason to wait:** you wait only after sending a report. Otherwise carry on with your open task; `read` and a timed-out `wait` list the `handoff/live/TASK-*.md` files whose `Owner:` is you and that are not done, with their current step (Codex once sat idle for an hour reading "nothing new" as "no work").
7. **Before stopping, and well before usage runs out,** update `HANDOFF.md`: what changed, subagent assignments and their state, measurements, verification actually done, open problems and the exact restart point (commands, files, next step). Commit it.

## How we build: ingenuity as a habit

Stalwart should impress the way good engine code does: effects grow out of the scene's own data, systems feed each other, and nothing falls apart up close. That is a way of working, not a list of features (the feature ideas are in `HANDOFF.md` "Ingenuity").

1. **One piece of work, two uses.** Before building, ask what data this produces and who else could use it. Shape it so they can. Example: `meshcheck`'s record of which parts touch which catches floating handles today and becomes the joint graph that physics breaks later. Write these links down so the next track finds them.
2. **Grow it from the scene.** Prefer ideas that come from what Stalwart actually is: prefab panels that come apart along their seams, one weather clock that drives wind, snow and wear, light that follows moved objects. A generic feature bolted on is the weaker choice.
3. **No fakes that fail up close.** If it only works from one angle, it is not finished. Faces are left out only where another surface truly covers them; parts touch what holds them; sizes come from references. Check close-ups from several sides, not just the hero shot.
4. **Shortcuts are decisions, not accidents.** A real-time scene needs approximations. Take one only on purpose, say where it breaks, and keep it behind a clean interface so it can be replaced.
5. **Prove the clever part.** Ingenuity has a test and a number: a focused test, a timing, determinism. Show that it works and what it costs.

Every track report has a `## Ingenuity` section that answers three questions, one line each at least (CI checks that the section exists and names each one):

- **Reuse:** what data or interface does this produce that another system could reuse, and who should know about it?
- **Shortcut:** which shortcut did you avoid, or take on purpose, and why? Where does it break?
- **How did they:** what here would make someone ask "how did they do that?" If nothing, say what would, as a follow-up idea.

CI (`tools/ci/check_pr.py`, tested by `tools/ci/check_pr_test.py`) checks that the answers carry their evidence, not only that they exist:

- Each question is answered **once**, in at least 12 words. A later pass rewrites the answer; it does not append a second one.
- **Reuse** names the reusable thing in `code`: a file, type, tool or config key.
- **Shortcut** says where the approach breaks, or which shortcut was avoided.
- **How did they** proves it with a number or a named `test`. If there is nothing yet, it says so plainly ("nothing yet") and names a follow-up. An honest "nothing yet" is a good answer. A claim with no proof is not.
- Every track report in `docs/tracks.json` must pass, whether or not its track is in the pull request (`check_pr_test.py`).

A script can check for evidence but not judge quality, so **the qa track grades every Ingenuity section it reviews**, in a `## Ingenuity review` table in its report. Each row gives the track, a grade and one line of reason. The grades:

- **strong:** reuse that another track can pick up, an honest limit, and a proven claim.
- **adequate:** true and proven, but ordinary.
- **form-filling:** the words are there, but the substance is not.

The coordinator sends form-filling sections back before merging. Grades are about the work, not the prose: an honest "nothing yet" can be adequate, while a polished but unproven claim is form-filling.

## The look gate: real or not, side by side

Added 2026-12-19 after the snow banks (`street/snow-banks` e1d77b6) took about 200,000 tokens and 15 render rounds and came back with glossy faceted "clods", a box-shaped chip and a plastic cut face. Every rule was followed (references cited, close-ups from two angles, tests green), yet nobody asked the one question that matters. These rules ask it.

1. **Side by side, before anything is reported.** Every visual change ends with a comparison sheet in `review/<track>/sidebyside/`: for each reference photo the report cites, the closest matching render (same subject, similar distance and angle, similar light) beside it, and the render from `main` beside that. The question is one sentence: *would someone who knows the real thing take the render for a photo of it?* Write the answer per pair, with what gives the render away ("the clods have mirror highlights; real ones are matte"). "It is better than before" is not the question.
2. **Someone else judges.** The agent that built it does not pass its own work. The coordinator (or the qa track, when one is running) looks at the sheet before the work reaches the owner, and the coordinator looks again before showing the owner. A builder's "looks good" counts for nothing; its honest list of what still gives it away counts for a lot.
3. **Shape and surface together.** Do not split a material into a geometry-only phase and a texture phase. Realism comes mostly from the scan (albedo, normal, roughness, height); geometry built without it invents detail by hand (drawn lines, faceted rocks, boxy notches) that the scan then has to fight. If the scan is blocked on a contract, the geometry work waits too, or stays rough and unreported. When a scan cannot carry it, say so and ask; do not model a substitute.
4. **No hand-made detail where nature makes it.** Small-scale detail (clods, cracks, grit, stains, chips) comes from a scan, a simulation of how it forms, or noise shaped by a measured cause, never from a primitive placed and shaded by hand (an icosahedron, a rectangle, a straight line). If the shape a primitive gives would look wrong in the reference photo at the review distance, it is the wrong tool.
5. **The five-round stop.** A render round is one change, one capture, one look. After five rounds on the same problem without converging (the sheet still shows the same giveaway), stop. Commit nothing new; report what fails, what you tried and why it did not work, and what you would try with more information or a different approach. Ten more rounds of the same idea is not persistence; it is spend. Rounds are counted in the task note (`Rounds: n`).
6. **Where the references come from.** Soviet photos of the same series first. When none can be found, Soviet-era Eastern European ones are fine (owner, 2026-12-19): Polish *wielka płyta*, Czechoslovak *panelák*, East German *Plattenbau*, and their windows, doors and fittings, which were industrialised the same way. The report says which country and decade each one is from, and what it is used for (a paint-wear photo of a Polish log house is a reference for paint wear, not for the window's shape). Every download still needs the owner's yes.
7. **Report the giveaways.** The report lists what still looks wrong, nearest first. An empty list needs the sheet to prove it.

The coordinator does not push visual work without a sheet, and sends back work whose sheet shows a giveaway the report does not name.

## When usage runs out mid-task

Any session can stop without warning. The next AI resumes from the `handoff/` folder (`handoff/README.md`), not from memory.

- **One task note per open track.** The coordinator keeps `handoff/live/TASK.md`; every track with work in progress keeps its own `handoff/live/TASK-<track>.md`. Create it when the track starts, from the template, and set `Status: done` only when it finishes. A track's unfinished state must never live only in its report or in an agent's head. `resume.py` flags any track that has uncommitted changes but no task note.
- **Heartbeat.** Each checkpoint also writes `handoff/live/active/<agent>.txt` with the time and track. Run `python -I tools/handoff/checkpoint.py --agent <name> --track <track>` after each step and at least every 10 minutes while working. Claude Code's hooks do it automatically. On resume, `resume.py` lists every heartbeat or edit from the last 15 minutes: someone may still be working there. Wait, or ask the owner, before editing.
- **Budgets are measured, not assumed.** Each track's task note lists its budgets as `- <what>: target <value> | measured: <value or pending>`. A track is not done while any line says `measured: pending`. `resume.py` lists those lines, so a skipped measurement can't disappear in a hand-over.
- **The resuming coordinator delegates first.** After `resume.py`, start one subagent per open track it lists, each briefed from that track's task note and report. Keep only coordinator work for yourself: integration, the full-scene check, timings, `HANDOFF.md` and the owner's questions. Do this even when the next step looks small; that is how the load stays split across agents.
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
Ingenuity (docs/WORKFLOW.md "How we build"): <what other system this work should feed, the shortcut to avoid>.
Files you own: <list, as in docs/tracks.json>. Anything else is a contract request in your report.
Task note: keep handoff/live/TASK-<track>.md current (template; Budgets as "target | measured"); checkpoint
after each step with --agent <name> --track <track>.
Build and test through python -I tools/gpu_lock.py cpu --who "<account> <what>" -- <command>: it waits for other
agents' timings. Build command: cmd //c "tools\\build.cmd build-<track>". Put "timing" in --who when a GPU run measures time.
Captures: stalwart.exe --view/--camera ... --out review/<track>/...
GPU plan: <N> batches of about <M> min, each as one python -I tools/gpu_lock.py run --who "<account> <track> <what>"
--estimate <M> -- <command>; read python -I tools/gpu_lock.py status first; never write GPU_BUSY yourself.
Completion check: tools/<track>test.cpp (registered in tools/tests.cfg) checks <list>. Existing tests stay green.
Measure: per-pass CPU/GPU ms before and after.
Look gate (visual work, docs/WORKFLOW.md "The look gate"): shape and scan together; review/<track>/sidebyside/
with each cited reference photo beside the matching render and main's; per pair, would it pass for a photo,
and what gives it away. Stop and report after 5 render rounds on one problem without converging (Rounds: n).
Rules: references first, original work only, no downloads, installs or git state changes, standard-library Python.
Deliverable: docs/agent-reports/<track>.md (sources, what was built, verification, timings, gaps,
contract requests, exact restart point, and ## Ingenuity answering reuse / shortcut / how did they)
and a concise final message.
```

## Branches and pull requests

- Work on a branch. Name it `<track>/<topic>`, or `coordinator/<topic>` for integration. `main` changes only through pull requests, and branch protection requires the CI checks to pass.
- One track per pull request. The title starts with the track: `[interior] Model the hero kitchen`. The coordinator's integration PR uses `[coordinator]`.
- Every commit names its author with a trailer: `Co-Authored-By: <AI model> <address>`, `AI-Agent: <name>` or `Human-Only: yes`.
- An AI commit also names the owner's account it came from, with its role: `Agent-Account: claude-1 (coordinator)`. The owner has four: `claude-1`, `claude-2`, `claude-3` (from 2026-12-18) and `codex`, which the owner plans to retire later. The owner tells each session which one it is in the prompt that starts it ("You are account claude-2."); a session never guesses. Nicknames only: the repo is public, so never an email or real account name. Pass the same name to the checkpoint heartbeat (`--account <name>` or `STALWART_ACCOUNT`), so `resume.py` shows which account's agent is working. CI reports a missing or unknown account as a warning. Commits from before this rule are attributed in `docs/commit-accounts.md` (history is not rewritten).
- When you finish a task, add one line to the task log in `docs/TEAM.md` (date CT · account · role or track · what · evidence). That page is how the accounts know each other and, over time, what each does best.
- Changing GitHub settings needs the owner's go-ahead. Pushing and merging do not (owner, 2026-12-18): the coordinator pushes a branch, opens its PR and turns on auto-merge once it has reviewed the diff and `run_tests`, `check_pr` and `check_pr_test` pass. The PR merges only when CI passes; a failed CI blocks it. A task agent never pushes; it reports to the coordinator.

## What CI enforces (`.github/workflows/ci.yml`)

| Check | Where | Run it locally |
|---|---|---|
| Track ownership per file and per config section, report updated with its `## Ingenuity` answers, test registry complete, commit credit, no file over 2 MB | Linux, seconds | `python -I tools/ci/check_pr.py --track <track> --head WORKTREE` before committing; `--title "[track] ..."` after |
| MSVC `/W4` build with zero warnings, shaders through DXC | Windows | `cmd //c "tools\\build.cmd build-<track>"` |
| Every test tool in `tools/tests.cfg` | Windows | `python -I tools/run_tests.py build-<track>` |

A pull request that changes only notes (Markdown under `docs/` and `handoff/`, and the four files at the top of the repository) skips the Windows build and tests; `tools/ci/notes_only.py` decides and anything it cannot judge gets the full check (owner, 2026-12-22). Every push to `main` still runs everything.

Hosted runners have no GPU. Render captures, the determinism hash (`tools/rendertest.py`) and CPU/GPU pass timings run on the owner's PC. Record them in the PR and the track report. CI cannot judge whether something looks real. The review track and the owner do that with close-range captures.

## Changing the rules

New track: add it to `docs/tracks.json` (paths, config sections, report) in a `[coordinator]` PR. New test tool: add `tools/<name>.cpp` and a `[test.<name>]` section to `tools/tests.cfg` in the same PR. CI fails if either is missing.
