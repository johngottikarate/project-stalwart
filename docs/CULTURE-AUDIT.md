# Culture audit

The owner asked for one independent check on the whole process: is the culture they asked for still alive, and are the agents confused about anything? This file is the auditor's checklist. The coordinator owns it; the auditor never edits it, so it cannot soften its own yardstick.

## Who audits, and when

- **One auditor role, shared by the three accounts.** There is no separate auditor per account. Whichever account the owner starts it on takes the role for that audit, and the role passes between accounts the way coordination does. Rotating is a strength: each account checks the others' work with fresh eyes. Say in the report which account audited and which accounts did most of the work audited; if they are the same, say so, and recommend another account for the next audit.
- **The auditor's hand-over.** Continuity between audits lives in `docs/audits/LOG.md` and the previous report: start by reading both, recheck every "For the coordinator" action it listed (done, partly, not done) and fill in the Trend section from it. Within one audit, keep `handoff/live/TASK-audit.md` current (Status, current step, findings so far with evidence, next step), so an audit cut off by a usage limit is finished by the next account instead of restarted. If `TASK-audit.md` exists and is not `Status: done`, continue it. Set it to done when the report is written.
- **An account that is not coordinating right now.** A coordinator auditing its own work is not an audit. Run `python -I tools/handoff/resume.py --read-only` to see who is active and read current hand-over state. The report is for inspection. The auditor never starts track agents.
- **When:** at the end of each milestone, before the owner starts a fresh coordinator session, or whenever the owner asks.
- **Read-only investigation.** The auditor reads files, git history and pull requests, and runs `resume.py --read-only`, `check_pr.py` and git/gh read commands. Its only writes are the heartbeat below, `handoff/live/TASK-audit.md`, its audit report, and one line each in `docs/audits/LOG.md` and the task log in `docs/TEAM.md`. It never builds, renders, uses the GPU, deletes files, commits or pushes. The coordinator commits the audit outputs in its next PR.
- **Evidence, not impressions.** Every finding names its proof: `file:line`, a commit, a PR or a command and its output. A finding with no evidence is left out. Praise needs evidence too.
- **Heartbeat.** Run `python -I tools/handoff/checkpoint.py --heartbeat-only --agent auditor --track audit --account <name>` with the account nickname given by the owner. This updates `handoff/live/active/auditor.txt`.
- **Separate from delegation.** An active owner-started audit is independent even if the coordinator's resume report lists its open task. Leave it with the active auditor.
- **Claude Code hooks.** The read-only flags apply to the commands themselves. The project hooks in `.claude/settings.json` can separately take full checkpoints after tool use or when a session stops. Use a session without those automatic checkpoint hooks when the audit must remain read-only.

## Part A: is the culture alive?

Grade each item **living**, **slipping** or **missing**, with one line of evidence. Look at what changed since the previous audit (`docs/audits/LOG.md`), or since the start of the milestone for the first one.

1. **References first.** Visual work cites real-world references before it is built (owner rule). CI counts the links; you judge them. Open two cited links from the newest visual report: do they support what the report says they do?
2. **Ingenuity.** Read the `## Ingenuity` sections changed since the last audit and the qa track's `## Ingenuity review` grades. Did qa grade them? Do you agree with one grade you check yourself? Is "one piece of work, two uses" visible in the code, not just the prose?
3. **No fakes that fail up close.** Did visual changes come with close-range captures from more than one angle (`review/`)? Name any change verified only from its hero shot.
4. **Proof and honest numbers.** Do claims carry a test or a measurement? Are budgets written `target | measured`, and are any `measured` cells empty for finished work? Is anything reported as done that nothing verified?
5. **Shortcuts are decisions.** Is every known approximation written down with where it breaks? Look for "TODO", "hack", "temporary" and "for now" in changed code and check that each is recorded.
6. **Original work only.** No NVIDIA study material, decompiled code or demo files in the tree or in commits; no copied third-party code. (Do not open `..\study\files` or `..\study\decomp`. Check only that the repo does not reference or contain them.)
7. **The owner decides.** Every push, merge, deletion and download since the last audit has a recorded owner approval in a TASK note or HANDOFF. List any that do not.
8. **Who did what.** Commits since the rule carry `Agent-Account:` trailers; finished tasks have a line in `docs/TEAM.md`; times are in CT.
9. **Delegation.** Did the coordinator split the open tracks across agents, or carry everything itself? Did agents stay inside their tracks (`docs/tracks.json`)?
10. **The trail.** Is each `handoff/live/TASK*.md` current, with an exact next command? Could a fresh session restart from `HANDOFF.md` alone? Try it on paper: write the first three steps you would take, and say where the notes left you guessing.

## Part B: is anyone confused?

List every confusion you find, with evidence, who it affects and a proposed fix (who should fix it, and how). Look for at least these:

1. **Two in charge.** More than one coordinator heartbeat ACTIVE, or a TASK note claiming coordination from an account that is not active.
2. **Orphaned work.** A TASK note that is not `done` with no heartbeat in the last hour and no owner decision it is waiting on.
3. **Contradictions.** The same decision recorded differently in `HANDOFF.md`, `handoff/live/TASK*.md`, track reports or `docs/TEAM.md` (for example a setting, a scope or an owner choice). Quote both places.
4. **Ownership clashes.** Uncommitted or committed changes to files owned by a different track than the one that made them; two agents writing the same file.
5. **Shared-resource clashes.** GPU work that overlapped another agent's `handoff/live/GPU_BUSY`, or a lock deleted by someone who did not create it.
6. **Duplicate work.** Two accounts or agents doing the same task, or redoing something already finished.
7. **Prompt drift.** The desktop start prompts (`D:\Desktop\Stalwart\Start *.txt`), `AGENTS.md`, `CLAUDE.md` and `docs/WORKFLOW.md` disagree about a rule.
8. **Name drift.** One thing called by two names (a track, a file, a setting), or a note pointing at a file, command or flag that no longer exists.

## The report

`docs/audits/<YYYY-MM-DD>-<HHMM>.md`, in this order and in plain language the owner can read in five minutes:

1. **Verdict:** two or three sentences. Is the culture alive? Is anyone confused?
2. **Scorecard:** Part A as a table: item, grade, evidence.
3. **Confusions:** Part B, each with evidence, who it affects and the proposed fix.
4. **What is going well:** up to three things, with evidence.
5. **For the coordinator:** at most five concrete actions, most important first. Put suggested wording for `HANDOFF.md` or other shared files here. The auditor never edits those files to apply its suggestions. The next coordinator session reads this section at its start.
6. **For the owner:** only decisions that are truly theirs, each as a question.
7. **Trend:** compared with the previous audit, what got better and what got worse.

Then append one line to `docs/audits/LOG.md`: date CT · account · verdict in a few words · counts of living, slipping and missing · number of confusions. Add one line to the task log in `docs/TEAM.md` as `auditor`.
