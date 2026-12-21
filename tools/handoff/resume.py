"""Show a new AI session where the last one stopped.

  python -I tools/handoff/resume.py           refresh STATE.md (takes a checkpoint) and print
                                              the open task notes and the state
  python -I tools/handoff/resume.py --read-only  print the full live report without writing files
  python -I tools/handoff/resume.py --brief   print a few lines only if a task is open
                                              (used by the Claude Code SessionStart hook;
                                              changes nothing)
  python -I tools/handoff/resume.py --full    every open note in full instead of its digest
  python -I tools/handoff/resume.py --selftest

A digest keeps every section of an active note but cuts a long one to its start and end, and shows a paused note's current
step, next command and open questions only. Each cut says how much is missing and in which file (2026-12-21: the full
notes had grown to 88 KB, which a new session paid for before its first useful step).

A task is open while handoff/live/TASK*.md exists and does not say "Status: done".

All forms also report:
  activity   agents whose heartbeat (handoff/live/active/*.txt, written by checkpoint.py) or edits are
             recent: another agent may still be working in this folder, so wait before editing
  tracks     every track with uncommitted changes or an open task note, and any track that has changes
             but no handoff/live/TASK-<track>.md (its unfinished state would live only in its report)
  budgets    "measured: pending" lines in open task notes: a budget is not met until it is measured
  PRs        open pull requests and their CI (not in --brief): a stop is clean only once its PR has merged. #80 failed
             after the session that opened it had ended, and nobody saw it for ten hours (2026-12-21).
"""

import argparse
import datetime
import importlib.util
import json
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


SECTION_MAX = 1800   # characters of one section a digest shows
SECTION_HEAD, SECTION_TAIL = 1000, 700


def digest(text, name):
    """An open note, short enough to read at the start of a session (module docstring)."""
    parts = re.split(r"(?m)^(?=##\s)", text.strip())
    head, sections = parts[0], parts[1:]
    if status_of(text) == "paused":
        keep = [s for s in sections if re.match(r"##\s+(Current step|Next command|Waiting on)", s, re.I)]
        left = len(sections) - len(keep)
        sections = keep
        if left:
            head = head.rstrip() + f"\n[paused: {left} more section{'s' if left > 1 else ''} in {name}]\n\n"
    out = [clip(head, name)]
    out += [clip(s, name) for s in sections]
    return "".join(out).rstrip() + "\n"


def clip(section, name):
    if len(section) <= SECTION_MAX:
        return section
    cut = len(section) - SECTION_HEAD - SECTION_TAIL
    return (section[:SECTION_HEAD].rstrip() + f"\n[... {cut} characters cut, see {name} ...]\n"
            + section[-SECTION_TAIL:].lstrip())


def pr_lines(prs):
    """One line per open pull request, those that need someone first."""
    out = []
    for pr in prs:
        checks = [c for c in pr.get("statusCheckRollup") or []]
        failed = [c.get("name") or c.get("context") or "?" for c in checks
                  if (c.get("conclusion") or c.get("state") or "").upper() in ("FAILURE", "ERROR", "TIMED_OUT", "CANCELLED")]
        running = any((c.get("status") or c.get("state") or "").upper() in ("QUEUED", "IN_PROGRESS", "PENDING", "WAITING") for c in checks)
        state = f"FAILED: {', '.join(failed)}" if failed else "CI running" if running else "CI passed"
        auto = "auto-merge on" if pr.get("autoMergeRequest") else "auto-merge off"
        out.append((not failed, f"#{pr['number']} {pr['title']}: {state}, {auto}"))
    return [line for _, line in sorted(out)]


def open_prs():
    """Open pull requests through gh, or None when it cannot answer (no gh, no network): never an error here."""
    try:
        r = subprocess.run(["gh", "pr", "list", "--json", "number,title,autoMergeRequest,statusCheckRollup"], cwd=ROOT,
                           capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=20)
        return json.loads(r.stdout) if r.returncode == 0 else None
    except (OSError, subprocess.SubprocessError, ValueError):
        return None


def selftest():
    fails = []

    def check(name, ok):
        if not ok:
            fails.append(name)

    log = "## Log\n" + "line of history\n" * 400
    note = "# T\n\nStatus: active\n\n## Current step\nBuild it.\n\n" + log + "\n## Next command\nrun x\n"
    d = digest(note, "TASK-t.md")
    check("a digest is short", len(d) < 2600)
    check("it keeps the current step and next command", "Build it." in d and "run x" in d)
    check("a cut is announced with its file", "characters cut, see TASK-t.md" in d)
    check("a short note is untouched", digest("# T\n\n## Current step\nx\n", "f") == "# T\n\n## Current step\nx\n")
    paused = digest(note.replace("active", "paused"), "TASK-t.md")
    check("a paused note drops its history but says so", "line of history" not in paused and "1 more section in" in paused and "Build it." in paused)
    prs = [{"number": 1, "title": "good", "statusCheckRollup": [{"name": "build-test", "conclusion": "SUCCESS"}], "autoMergeRequest": {}},
           {"number": 80, "title": "stop", "statusCheckRollup": [{"name": "build-test", "conclusion": "FAILURE"}], "autoMergeRequest": {"x": 1}},
           {"number": 81, "title": "new", "statusCheckRollup": [{"name": "build-test", "status": "IN_PROGRESS", "conclusion": ""}], "autoMergeRequest": {"x": 1}}]
    lines = pr_lines(prs)
    check("a failed PR comes first and names its check", lines[0] == "#80 stop: FAILED: build-test, auto-merge on")
    check("a running PR is not called passed", any("#81" in l and "CI running" in l for l in lines))
    print(f"resume selftest: {'pass' if not fails else 'FAIL: ' + '; '.join(fails)}")
    return 1 if fails else 0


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
    ap.add_argument("--full", action="store_true", help="print open notes in full, not as digests")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()

    if a.selftest:
        return selftest()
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
            print(read(t) if a.full else digest(read(t), t.relative_to(ROOT).as_posix()))
    elif tasks:
        print("No open task: every handoff/live/TASK*.md says Status: done.\n")
    else:
        print("No task notes in handoff/live/. Start from HANDOFF.md.\n")
    print("===== coordination =====")
    for line in coordination_report(tasks, open_tasks, ck):
        print(line)
    prs = open_prs()
    if prs:
        print("Open pull requests (a stop is clean only once its PR has merged):")
        for line in pr_lines(prs):
            print("  " + line)
    elif prs is None:
        print("Open pull requests: could not ask GitHub; run `gh pr list` yourself.")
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
