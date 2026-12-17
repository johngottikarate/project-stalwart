"""Show a new AI session where the last one stopped.

  python -I tools/handoff/resume.py           refresh STATE.md (takes a checkpoint) and print
                                              the open task notes and the state
  python -I tools/handoff/resume.py --brief   print a few lines only if a task is open
                                              (used by the Claude Code SessionStart hook;
                                              changes nothing)

A task is open while handoff/live/TASK*.md exists and does not say "Status: done".
"""

import argparse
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


def main():
    for stream in (sys.stdout, sys.stderr):  # Windows consoles default to cp1252; notes use →, ², –
        stream.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser()
    ap.add_argument("--brief", action="store_true")
    a = ap.parse_args()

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
        print("Before anything else, run `python -I tools/handoff/resume.py`, read its output, "
              "check the files it lists, then continue from the current step. "
              "Approvals recorded there were for the previous session: ask the owner again "
              "before pushes, merges, installs or deletions.")
        return 0

    subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "handoff" / "checkpoint.py"),
                    "--agent", "resume", "--quiet"], cwd=ROOT, check=False)
    if open_tasks:
        for t in open_tasks:
            print(f"===== {t.relative_to(ROOT).as_posix()} =====")
            print(read(t))
    elif tasks:
        print("No open task: every handoff/live/TASK*.md says Status: done.\n")
    else:
        print("No task notes in handoff/live/. Start from HANDOFF.md.\n")
    state = LIVE / "STATE.md"
    if state.exists():
        print("===== handoff/live/STATE.md =====")
        print(read(state))
    return 0


if __name__ == "__main__":
    sys.exit(main())
