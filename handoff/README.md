# Hand-over folder

If an AI session stops part-way (usage limit, crash, closed window), the next AI picks up from here.

**Next AI, start with:** `python -I tools/handoff/resume.py`. It saves a fresh checkpoint and prints the open task notes and the current state.

| File | Written by | Holds |
|---|---|---|
| `live/TASK.md` | The working AI, at every step change | The request, the plan with the current step, half-finished edits, the next command and anything waiting on the owner. Copy `TASK_TEMPLATE.md` to start one. `Status: done` closes it. Every open track keeps its own `live/TASK-<track>.md`. |
| `live/STATE.md` | `tools/handoff/checkpoint.py`, never by hand | Branch, HEAD, unpushed commits, the latest checkpoint and how to restore from it, uncommitted files grouped by track and each track's restart point. |
| `live/active/<agent>.txt` | `checkpoint.py`, on every call | A heartbeat: agent, track and time. `resume.py` warns about any newer than 15 minutes: that agent may still be editing. |
| `live/inbox/<agent>/` | `tools/handoff/inbox.py send` (the coordinator) | Messages to one agent: claude-1, claude-2, claude-3, codex or `coordinator`. Shown by `checkpoint.py` and the Claude Code hooks, then moved to `read/`. `inbox.py status` lists what is unread; `inbox.py wait` blocks until a message arrives, so an idle agent wakes on the reply. |
| `live/checkpoint.log` | The hooks | Errors only. |

`live/` is gitignored and stays on this PC. Every checkpoint also lands in the local refs `refs/checkpoints/latest` and `refs/checkpoints/auto/<UTC time>`, with every tracked and untracked file that `.gitignore` allows plus the task notes, so nothing an agent wrote is lost even if the working tree is damaged. Checkpoints never touch the working tree, the index or a branch, and `git push` does not send them.

**When checkpoints happen**

- Claude Code: automatically, from `.claude/settings.json`. Every 5 minutes at most while tools run, at the end of every turn, and when a turn fails (for example on the usage limit). A new session is told about an open task when it starts.
- Codex and other agents without hooks: run `python -I tools/handoff/checkpoint.py --agent <name> --track <track>` after each finished step, before a long command and at least every 10 minutes (rule 8 in `AGENTS.md`).

`HANDOFF.md` stays the long-term record. `live/TASK.md` is the short-term note for one interrupted task.
