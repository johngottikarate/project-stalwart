"""Save a recoverable snapshot of the working tree and write handoff/live/STATE.md.

Any AI (or the owner) can run it; Claude Code runs it from hooks in .claude/settings.json.
It never touches the working tree, the real index or a branch:

  * The snapshot is a commit made through a temporary index (read-tree HEAD, add -A,
    write-tree, commit-tree) whose parent is HEAD. It holds every tracked and untracked
    file that .gitignore lets through, plus handoff/live/TASK*.md. It is stored under
    refs/checkpoints/auto/<UTC time> and refs/checkpoints/latest, which are local refs
    that a normal `git push` does not send. Only the newest --keep auto refs are kept;
    no other ref is ever changed or removed.
  * handoff/live/STATE.md (gitignored) says where things stand: branch, HEAD, the
    checkpoint and how to restore from it, changed files grouped by track
    (docs/tracks.json), each changed track's "Restart point" and the open task notes.

Usage:
  python -I tools/handoff/checkpoint.py [--agent NAME] [--track TRACK] [--min-interval SEC] [--keep N]
                                        [--hook] [--quiet] [--heartbeat-only]

--heartbeat-only updates only the agent's heartbeat file.
--min-interval skips the run if the last one was less than SEC seconds ago (for hooks
that fire on every tool call). --hook reads the Claude Code hook JSON from stdin and
always exits 0 so a failure never blocks the session; errors go to
handoff/live/checkpoint.log.
"""

import argparse
import datetime
import fnmatch
import json
import os
import pathlib
import re
import subprocess
import sys
import importlib.util
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
LIVE = ROOT / "handoff" / "live"
REF_LATEST = "refs/checkpoints/latest"
REF_AUTO = "refs/checkpoints/auto/"
LOCK_STALE_SEC = 180
READ_ONLY_GIT = False


def git(*args, env=None, check=True, raw=False):
    options = ["--no-optional-locks", "-c", "core.fsmonitor=false"] if READ_ONLY_GIT else []
    r = subprocess.run(["git", *options, *args], cwd=ROOT, env=env, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    if check and r.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)} failed: {r.stderr.strip()}")
    if r.returncode != 0:
        return None
    return r.stdout if raw else r.stdout.strip()


def git_dir():
    return pathlib.Path(git("rev-parse", "--absolute-git-dir"))


def acquire_lock(path):
    try:
        fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        os.write(fd, str(os.getpid()).encode())
        os.close(fd)
        return True
    except FileExistsError:
        try:
            if time.time() - path.stat().st_mtime > LOCK_STALE_SEC:
                path.unlink()
                return acquire_lock(path)
        except OSError:
            pass
        return False


def snapshot(gdir, agent, keep):
    """Return (ref, commit, changed) for the snapshot of the current working tree."""
    index = gdir / f"stalwart-checkpoint-{os.getpid()}.index"
    env = dict(os.environ, GIT_INDEX_FILE=str(index))
    try:
        git("read-tree", "HEAD", env=env)
        git("add", "-A", ".", env=env)
        tasks = sorted(LIVE.glob("TASK*.md"))
        if tasks:
            git("add", "-f", *[t.relative_to(ROOT).as_posix() for t in tasks], env=env)
        tree = git("write-tree", env=env)
    finally:
        index.unlink(missing_ok=True)

    prev = git("rev-parse", "-q", "--verify", REF_LATEST + "^{commit}", check=False)
    head = git("rev-parse", "HEAD")
    if prev and git("rev-parse", prev + "^{tree}") == tree and git("rev-parse", prev + "^") == head:
        return REF_LATEST, prev, False

    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d-%H%M%S")
    msg = f"checkpoint {stamp} by {agent}\n\nAutomatic hand-over snapshot (tools/handoff/checkpoint.py). Not a branch commit."
    commit = git("commit-tree", tree, "-p", head, "-m", msg)
    ref = REF_AUTO + stamp
    git("update-ref", ref, commit)
    git("update-ref", REF_LATEST, commit)

    autos = git("for-each-ref", "--sort=-refname", "--format=%(refname)", REF_AUTO).splitlines()
    for old in autos[keep:]:
        if old.startswith(REF_AUTO):
            git("update-ref", "-d", old)
    return ref, commit, True


def load_tracks():
    try:
        data = json.loads((ROOT / "docs" / "tracks.json").read_text(encoding="utf-8"))
        return data.get("tracks", {})
    except (OSError, ValueError):
        return {}


def ini_sections(text):
    out, name = {}, ""
    for line in text.splitlines():
        m = re.match(r"^\s*\[([^\]]+)\]", line)
        if m:
            name = m.group(1).strip()
        out.setdefault(name, []).append(line)
    for body in out.values():  # blank lines and comments before the next header belong to it
        while body and (not body[-1].strip() or body[-1].lstrip().startswith((";", "#"))):
            body.pop()
    return out


def changed_sections(path):
    head = git("show", f"HEAD:{path}", check=False, raw=True) or ""
    try:
        cur = (ROOT / path).read_text(encoding="utf-8", errors="replace")
    except OSError:
        cur = ""
    a, b = ini_sections(head), ini_sections(cur)
    return sorted(k for k in set(a) | set(b) if a.get(k) != b.get(k))


def owner_tracks(path, tracks):
    """Tracks that own a changed path; for a per-section config file, the owners of each changed section."""
    others = {n: t for n, t in tracks.items() if n != "coordinator"}
    if any(path in t.get("sections", {}) for t in others.values()):
        owners = {}
        for sec in changed_sections(path):
            who = [n for n, t in others.items()
                   if any(fnmatch.fnmatchcase(sec, pat) for pat in t.get("sections", {}).get(path, []))]
            for n in who or ["coordinator"]:
                owners.setdefault(n, []).append(sec)
        return owners or {"coordinator": []}
    names = [n for n, t in others.items()
             if t.get("report") == path or any(fnmatch.fnmatchcase(path, p) for p in t.get("paths", []))]
    return {n: None for n in names or ["coordinator"]}


def restart_section(text, max_lines=30):
    lines = text.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r"^(#+)\s+.*restart point", line, re.I)
        if not m:
            continue
        level = len(m.group(1))
        out = []
        for nxt in lines[i + 1:]:
            h = re.match(r"^(#+)\s", nxt)
            if h and len(h.group(1)) <= level:
                break
            out.append(nxt)
        while out and not out[-1].strip():
            out.pop()
        while out and not out[0].strip():
            out.pop(0)
        if len(out) > max_lines:
            out = out[:max_lines] + [f"... ({len(out) - max_lines} more lines in the report)"]
        return out
    return None


def changed_files():
    out = git("status", "--porcelain=v1", "-uall", "--no-renames", raw=True) or ""
    files = []
    for line in out.splitlines():
        if len(line) > 3:
            files.append((line[:2], line[3:].strip('"')))
    return files


def state_report(agent=None, ref=REF_LATEST, commit=None, made=False, hook=None):
    now = datetime.datetime.now().astimezone()
    branch = git("rev-parse", "--abbrev-ref", "HEAD")
    head = git("log", "-1", "--format=%h %s")
    upstream = git("rev-parse", "--abbrev-ref", "@{u}", check=False)
    ahead = git("rev-list", "--left-right", "--count", "@{u}...HEAD", check=False) if upstream else None
    tracks = load_tracks()
    files = changed_files()

    by_track = {}
    for status, path in files:
        for name, secs in owner_tracks(path, tracks).items():
            extra = f" [{', '.join(secs)}]" if secs else ""
            by_track.setdefault(name, []).append(f"`{status}` {path}{extra}")

    L = ["# Live hand-over state", ""]
    if agent is None:
        L += ["Live read-only report. The checkpoint below is the latest existing snapshot.", ""]
    else:
        L += ["Generated by `tools/handoff/checkpoint.py`; do not edit. The task notes are in `TASK.md` next to this file.", "",
              f"- **Updated:** {now:%Y-%m-%d %H:%M:%S %Z} by `{agent}`" +
              (f" ({hook.get('hook_event_name')})" if hook else "")]
    L.append(f"- **Branch:** `{branch}` at `{head}`")
    if upstream:
        behind, ahead_n = (ahead or "0\t0").split()
        L.append(f"- **Upstream:** `{upstream}`, {ahead_n} commit(s) ahead, {behind} behind (unpushed commits are local only)")
    else:
        L.append("- **Upstream:** none (the branch is local only)")
    if agent is None:
        latest = git("rev-parse", "-q", "--verify", REF_LATEST + "^{commit}", check=False)
        L.append(f"- **Checkpoint:** `{REF_LATEST}` = `{latest[:10]}`" if latest else "- **Checkpoint:** none")
    else:
        L.append(f"- **Checkpoint:** `{ref}` = `{commit[:10]}`" + ("" if made else " (no change since the last one)"))
    if hook and hook.get("transcript_path"):
        L.append(f"- **Last Claude Code transcript:** `{hook['transcript_path']}`")
    L += ["", "## Restore without losing anything", "",
          "Nothing below touches files unless you name them. Look first, then restore single paths.", "",
          "```",
          "git diff --stat HEAD refs/checkpoints/latest          # what the snapshot holds beyond HEAD",
          "git show refs/checkpoints/latest:<path>              # read one file from it",
          "git restore --source=refs/checkpoints/latest -- <path>   # bring back one file (overwrites that file)",
          "git for-each-ref refs/checkpoints                    # every snapshot, newest name last",
          "```", ""]

    L += ["## Uncommitted changes by track", ""]
    if not files:
        L.append("None: the working tree matches HEAD.")
    for name in sorted(by_track):
        L.append(f"**{name}** ({len(by_track[name])})")
        L += [f"- {x}" for x in by_track[name][:40]]
        if len(by_track[name]) > 40:
            L.append(f"- ... {len(by_track[name]) - 40} more")
        L.append("")

    L += ["## Restart points of the tracks with changes", ""]
    reports = []
    for name in sorted(by_track):
        rep = tracks.get(name, {}).get("report")
        if rep and rep not in reports:
            reports.append(rep)
    if "HANDOFF.md" not in reports:
        reports.append("HANDOFF.md")
    for rep in reports:
        p = ROOT / rep
        if not p.is_file():
            L += [f"### {rep}", "", "_Report not written yet._", ""]
            continue
        sec = restart_section(p.read_text(encoding="utf-8", errors="replace"))
        L += [f"### {rep}", ""] + (sec or ["_No 'Restart point' section._"]) + [""]

    L += ["## Recent commits", "", "```", git("log", "-6", "--format=%h %ad %s", "--date=short") or "", "```", ""]

    return "\n".join(L)


def write_state(agent, ref, commit, made, hook):
    LIVE.mkdir(parents=True, exist_ok=True)
    tmp = LIVE / "STATE.md.tmp"
    tmp.write_text(state_report(agent, ref, commit, made, hook), encoding="utf-8")
    os.replace(tmp, LIVE / "STATE.md")


ACTIVE = LIVE / "active"


def heartbeat(agent, track, account="", *, heartbeat_only=False):
    """Record that `agent` is working now: handoff/live/active/<agent>.txt (gitignored).

    resume.py reads these so a session that takes over can tell whether another agent is still
    editing the shared folder. Cheap, so it runs on every call, before the min-interval skip."""
    if not heartbeat_only and agent in ("resume", "manual"):
        return
    safe = re.sub(r"[^A-Za-z0-9_.-]", "_", agent)[:60]
    now = datetime.datetime.now().astimezone().isoformat(timespec="seconds")
    text = f"agent: {agent}\naccount: {account or '-'}\ntrack: {track or '-'}\nlast: {now}\npid: {os.getppid()}\n"
    path = ACTIVE / f"{safe}.txt"
    if heartbeat_only:
        ACTIVE.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return
    try:
        ACTIVE.mkdir(parents=True, exist_ok=True)
        tmp = ACTIVE / f"{safe}.tmp"
        tmp.write_text(text, encoding="utf-8")
        os.replace(tmp, path)
    except OSError:
        pass


def deliver_inbox(hook, account):
    """Show this account's unread coordinator messages (tools/handoff/inbox.py). In a Claude Code hook the output is the
    hook's JSON (the Stop hook holds the session open once to read them); run by hand (Codex) it is plain text."""
    try:
        spec = importlib.util.spec_from_file_location("stalwart_inbox", pathlib.Path(__file__).with_name("inbox.py"))
        inbox = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(inbox)
        if hook is not None:
            # Only the Stop hook: it is synchronous, so its output reaches the model. The PostToolUse checkpoint hook
            # runs async (its output may be dropped), and a message filed as read there would be lost.
            out = inbox.deliver_for_hook(hook, account) if hook.get("hook_event_name") == "Stop" else ""
        else:
            agent = inbox.resolve_agent(account)
            if account and not agent:
                out = inbox.unknown_agent(account) + " Messages for you are not shown until --account names your inbox."
            else:
                out = inbox.take(inbox.shared_root(), agent) if agent else ""
        if out:
            inbox.utf8_stdout()
            print(out, flush=True)
    except Exception as e:  # never let the inbox break a checkpoint
        try:
            LIVE.mkdir(parents=True, exist_ok=True)
            with open(LIVE / "checkpoint.log", "a", encoding="utf-8") as f:
                f.write(f"{datetime.datetime.now().isoformat(timespec='seconds')} inbox {type(e).__name__}: {e}\n")
        except OSError:
            pass


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--agent", default=os.environ.get("STALWART_AGENT", "manual"))
    ap.add_argument("--track", default=os.environ.get("STALWART_TRACK", ""),
                    help="the track this agent works on (shown by resume.py)")
    ap.add_argument("--account", default=os.environ.get("STALWART_ACCOUNT", ""),
                    help="the owner's AI account nickname: claude-1, claude-2, claude-3 or codex (shown by resume.py)")
    ap.add_argument("--min-interval", type=float, default=0)
    ap.add_argument("--keep", type=int, default=50)
    ap.add_argument("--hook", action="store_true")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--heartbeat-only", action="store_true",
                    help="write only the agent's heartbeat, without a checkpoint")
    a = ap.parse_args()

    if a.heartbeat_only:
        heartbeat(a.agent, a.track, a.account, heartbeat_only=True)
        return 0

    hook = {}
    if a.hook:
        try:
            hook = json.loads(sys.stdin.read() or "{}")
        except ValueError:
            hook = {}

    heartbeat(a.agent, a.track, a.account)
    deliver_inbox(hook if a.hook else None, a.account)
    gdir = git_dir()
    stamp_file = gdir / "stalwart-checkpoint.stamp"
    if a.min_interval > 0 and stamp_file.exists() and time.time() - stamp_file.stat().st_mtime < a.min_interval:
        return 0
    lock = gdir / "stalwart-checkpoint.lock"
    if not acquire_lock(lock):
        return 0
    try:
        stamp_file.touch()
        ref, commit, made = snapshot(gdir, a.agent, max(1, a.keep))
        write_state(a.agent, ref, commit, made, hook)
        if not a.quiet:
            print(f"checkpoint: {ref} = {commit[:10]}" + ("" if made else " (unchanged)") +
                  f"; state in {(LIVE / 'STATE.md').relative_to(ROOT).as_posix()}")
    finally:
        lock.unlink(missing_ok=True)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:  # a hand-over helper must never break the session that calls it
        if "--hook" in sys.argv and "--heartbeat-only" not in sys.argv:
            try:
                LIVE.mkdir(parents=True, exist_ok=True)
                with open(LIVE / "checkpoint.log", "a", encoding="utf-8") as f:
                    f.write(f"{datetime.datetime.now().isoformat(timespec='seconds')} {type(e).__name__}: {e}\n")
            except OSError:
                pass
            sys.exit(0)
        raise
