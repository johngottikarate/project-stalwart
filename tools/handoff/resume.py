"""Show a new AI session where the last one stopped.

  python -I tools/handoff/resume.py           refresh STATE.md (takes a checkpoint) and print
                                              the open task notes and the state
  python -I tools/handoff/resume.py --read-only  print the full live report without writing files
  python -I tools/handoff/resume.py --brief   print a few lines only if a task is open
                                              (used by the Claude Code SessionStart hook;
                                              changes nothing)

A task is open while handoff/live/TASK*.md exists and does not say "Status: done".

All forms also report:
  activity   agents whose heartbeat (handoff/live/active/*.txt, written by checkpoint.py) or edits are
             recent: another agent may still be working in this folder, so wait before editing
  tracks     every track with uncommitted changes or an open task note, and any track that has changes
             but no handoff/live/TASK-<track>.md (its unfinished state would live only in its report)
  budgets    "measured: pending" lines in open task notes: a budget is not met until it is measured
"""

import argparse
import datetime
import importlib.util
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
LIVE = ROOT / "handoff" / "live"


def read(p):
    return p.read_text(encoding="utf-8", errors="replace")


def status_of(text):
    m = re.search(r"^\s*Status:\s*(\w+)", text, re.I | re.M)
    return m.group(1).lower() if m else "active"


def field_block(text, heading):
    m = re.search(rf"^##\s+{heading}\s*$(.*?)(?=^##\s|\Z)", text, re.I | re.M | re.S)
    return m.group(1).strip() if m else ""


ACTIVE_WINDOW_MIN = 15  # a heartbeat or edit newer than this means someone may still be working


def load_checkpoint_module(read_only=False):
    try:
        spec = importlib.util.spec_from_file_location("sw_checkpoint", ROOT / "tools" / "handoff" / "checkpoint.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        mod.READ_ONLY_GIT = read_only
        return mod
    except Exception:
        if read_only:
            raise
        return None


def age_min(ts):
    return (datetime.datetime.now().timestamp() - ts) / 60.0


def activity_lines():
    """Recent heartbeats and the newest edit among uncommitted files."""
    out = []
    for hb in sorted((LIVE / "active").glob("*.txt")):
        text = read(hb)
        agent = re.search(r"^agent:\s*(.*)$", text, re.M)
        track = re.search(r"^track:\s*(.*)$", text, re.M)
        acct = re.search(r"^account:\s*(.*)$", text, re.M)
        acct = acct.group(1).strip() if acct and acct.group(1).strip() != "-" else ""
        last = re.search(r"^last:\s*(.*)$", text, re.M)
        try:
            ts = datetime.datetime.fromisoformat(last.group(1).strip()).timestamp()
        except (AttributeError, ValueError):
            ts = hb.stat().st_mtime
        m = age_min(ts)
        if m <= ACTIVE_WINDOW_MIN:
            out.append(f"ACTIVE  {agent.group(1).strip() if agent else hb.stem}"
                       f"{' on ' + acct if acct else ''}"
                       f" (track {track.group(1).strip() if track else '-'}): last heartbeat {m:.0f} min ago")
    return out


def newest_edit(files):
    best = None
    for _, path in files:
        try:
            t = (ROOT / path).stat().st_mtime
        except OSError:
            continue
        if best is None or t > best[0]:
            best = (t, path)
    return best


def track_lines(files, tasks, ck):
    """Tracks with uncommitted work, and whether each keeps its own task note."""
    if ck is None:
        return []
    try:
        tracks = ck.load_tracks()
    except Exception:  # never let the report fail because of a helper
        return []
    notes = {}
    for t in tasks:
        m = re.match(r"TASK-([a-z0-9_]+)", t.stem, re.I)
        if m:
            notes.setdefault(m.group(1).lower(), []).append(t)
    # When tracks' path patterns overlap (an older broad track and a newer focused one), a file counts
    # for the owners that keep a task note: they are the ones working on it. Only if none does, it
    # counts for every owner, so a change that nobody has noted is still reported.
    by_track = {}
    for _, path in files:
        if path.startswith("handoff/live/"):
            continue
        try:
            owners = list(ck.owner_tracks(path, tracks))
        except Exception:
            owners = ["coordinator"]
        noted = [n for n in owners if n in notes]
        for n in noted or owners:
            by_track.setdefault(n, []).append(path)
    out = []
    for name in sorted(set(by_track) | {n for n in notes if n in tracks}):
        if name == "coordinator":
            continue
        own = [t for k, ts in notes.items() if k == name or k.startswith(name + "-") for t in ts]
        open_own = [t for t in own if status_of(read(t)) != "done"]
        n = len(by_track.get(name, []))
        if open_own:
            state = "open: " + ", ".join(t.name for t in open_own)
        elif own and n:
            state = "task note says done; " + str(n) + " uncommitted file(s) wait for the coordinator"
        elif own:
            continue
        else:
            state = "NO TASK NOTE - its unfinished state lives only in its report's Restart point"
        out.append(f"{name:<12} {n:>3} uncommitted file(s); {state}")
    return out


def budget_lines(open_tasks):
    out = []
    for t in open_tasks:
        for line in read(t).splitlines():
            if re.search(r"measured\s*[:=]?\s*pending", line, re.I):
                out.append(f"{t.name}: {line.strip()[:200]}")
    return out


def coordination_report(tasks, open_tasks, ck):
    try:
        files = ck.changed_files() if ck is not None else []
    except Exception:
        files = []
    lines = []
    act = activity_lines()
    ne = newest_edit(files)
    if ne and age_min(ne[0]) <= ACTIVE_WINDOW_MIN:
        act.append(f"EDITED  {ne[1]} {age_min(ne[0]):.0f} min ago (newest uncommitted file)")
    if act:
        lines.append("Activity: someone may still be working here. Wait until these are older than "
                     f"{ACTIVE_WINDOW_MIN} min, or ask the owner, before editing:")
        lines += ["  " + l for l in act]
    else:
        lines.append(f"Activity: no heartbeat or edit in the last {ACTIVE_WINDOW_MIN} min; safe to take over.")
    tl = track_lines(files, tasks, ck)
    if tl:
        if ck.READ_ONLY_GIT:
            lines.append("Tracks with unfinished work:")
        else:
            lines.append("Tracks with unfinished work (coordinator: start one subagent per open track, "
                         "docs/WORKFLOW.md \"When usage runs out\"; do no track work yourself):")
        lines += ["  " + l for l in tl]
    bl = budget_lines(open_tasks)
    if bl:
        lines.append("Budgets not yet measured (a track is not done until they are):")
        lines += ["  " + l for l in bl]
    return lines


def main():
    for stream in (sys.stdout, sys.stderr):  # Windows consoles default to cp1252; notes use →, ², –
        stream.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser()
    ap.add_argument("--brief", action="store_true")
    ap.add_argument("--read-only", action="store_true",
                    help="report live state without writing files or creating a checkpoint")
    a = ap.parse_args()

    if a.read_only:
        sys.dont_write_bytecode = True
    tasks = sorted(LIVE.glob("TASK*.md"))
    open_tasks = [t for t in tasks if status_of(read(t)) != "done"]

    if a.brief:
        if not open_tasks:
            return 0
        print("HAND-OVER: unfinished work is recorded in this repository (possibly by a session that hit its usage limit).")
        for t in open_tasks:
            text = read(t)
            title = next((l.lstrip("# ").strip() for l in text.splitlines() if l.startswith("# ")), t.name)
            print(f"- {t.relative_to(ROOT).as_posix()}: {title} (status {status_of(text)})")
            cur = field_block(text, "Current step")
            nxt = field_block(text, "Next command")
            if cur:
                print("  Current step: " + " ".join(cur.split())[:400])
            if nxt:
                print("  Next: " + " ".join(nxt.split())[:400])
        for line in coordination_report(tasks, open_tasks, load_checkpoint_module(a.read_only)):
            print(line)
        full_command = "python -I tools/handoff/resume.py" + (" --read-only" if a.read_only else "")
        print(f"Before anything else, run `{full_command}`, read its output, "
              "check the files it lists, then continue from the current step. "
              "Approvals recorded there were for the previous session: ask the owner again "
              "before pushes, merges, installs or deletions.")
        return 0

    if not a.read_only:
        subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "handoff" / "checkpoint.py"),
                        "--agent", "resume", "--quiet"], cwd=ROOT, check=False)
    ck = load_checkpoint_module(a.read_only)
    if open_tasks:
        for t in open_tasks:
            print(f"===== {t.relative_to(ROOT).as_posix()} =====")
            print(read(t))
    elif tasks:
        print("No open task: every handoff/live/TASK*.md says Status: done.\n")
    else:
        print("No task notes in handoff/live/. Start from HANDOFF.md.\n")
    print("===== coordination =====")
    for line in coordination_report(tasks, open_tasks, ck):
        print(line)
    print()
    state = LIVE / "STATE.md"
    if a.read_only:
        print("===== live state (read-only) =====")
        print(ck.state_report())
    elif state.exists():
        print("===== handoff/live/STATE.md =====")
        print(read(state))
    return 0


if __name__ == "__main__":
    sys.exit(main())
