"""gpu_lock.py - the one GPU lock: handoff/live/GPU_BUSY, re-entrant for the process tree that holds it.

    python -I tools/gpu_lock.py run --who "claude-3 snow timing" --estimate 20 -- sh review/snow2/perf.sh
                                          queue for the GPU, hold it for the whole batch, then hand it to the next
    python -I tools/gpu_lock.py status    the board: who holds it, for how long, who is queued and when each starts
    python -I tools/gpu_lock.py --selftest                                              CI: the lock's own checks

The queue (owner, 2026-12-19: "everybody could talk to each other and do this smart and neatly"). Every waiter
writes a ticket in handoff/live/gpu_queue/ (who, what, estimated minutes, pid). The GPU goes to the oldest ticket
whose process still runs, first come first served, so nobody wins by polling faster. `status` turns the tickets
into a board with expected start times, which any agent (Claude or Codex) reads before planning GPU work. A waiter's
patience grows with the work queued ahead of it (estimates + 15 min), so a known long batch ahead is not a stall.
Batch your renders: one `run` per batch, not one per image, so the queue stays short and the order is meaningful.

Why (2026-12-19): claude-3 wrapped a batch in its own shell lock that wrote GPU_BUSY, and the perfab.py inside it then
waited 30 minutes on that same marker, timed nothing and exited STALLED. Every GPU tool had its own copy of the lock
(perfab, lookdiff, f11_leak, rendertest, texqa, per-agent shell wrappers) and none could tell its own holder from
someone else's.

The rule now: whoever takes the marker also puts its exact text in the environment variable STALWART_GPU_TOKEN.
Child processes inherit it, and every GPU tool treats a marker whose text equals its STALWART_GPU_TOKEN as already
its own: it neither waits for it nor deletes it. So nesting cannot deadlock, and a marker is deleted
by the process that wrote it. The token names the holder's pid, so `status` and a STALLED message can say when a
marker was left by a process that no longer runs. Since 2026-12-22 (owner's yes) the first in the queue clears such a
marker itself, but only when Windows confirms twice, a poll apart, that its writer is gone and no scene still draws
(`clear_dead`). A marker without a pid, or one that cannot be told, still waits for its writer or the owner.

CPU work and timings keep out of each other's way (2026-12-21: two agents compiled into a third one's BuildScene timing
within a minute, each having read the board just before). Start every build and test suite as
    python -I tools/gpu_lock.py cpu --who "<account> <what>" -- <command>
It waits while the holder's --who says timing, BuildScene, perfab or quiet, and a `run` with such a --who first waits for
the `cpu` commands already running. Each side writes its own mark before it looks for the other's, so neither can slip by.

Module use (tracked tools):
    import gpu_lock
    with gpu_lock.hold(gpu_lock.marker_path(root), "texqa renders"):
        ...render...
Standard library only.
"""
from __future__ import annotations

import argparse
import contextlib
import os
import subprocess
import sys
import tempfile
import threading
import time
from datetime import datetime
from pathlib import Path

TOKEN_ENV = "STALWART_GPU_TOKEN"
DEFAULT_ESTIMATE_MIN = 5.0
CPU_JOBS = 2   # builds and test suites use every core: four at once (2026-12-21) made each four times slower
LOWEST_PRIORITY = getattr(subprocess, "IDLE_PRIORITY_CLASS", 0)   # children inherit it: a build takes only what the owner's programs leave
GAMES = {"cs2.exe", "csgo.exe"}
# Every packaged Unreal Engine game is named <Project>-Win64-Shipping.exe (or -WinGDK-), so one ending finds them all.
# A list of names missed the owner's game on 2026-12-21: renders ran beside it for hours and every timing was noise.
GAME_ENDINGS = ("-win64-shipping.exe", "-wingdk-shipping.exe")


def shared_root(start: Path | str = ".") -> Path:
    """The main worktree of the checkout at `start`: one machine has one GPU, so every ../stalwart-<topic> worktree uses
    the same lock and queue. Until 2026-12-21 --root defaulted to the current folder, so a run started inside a worktree
    took a lock of its own beside somebody else's render, and `status` there called a busy GPU free."""
    here = Path(start).resolve()
    try:
        r = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=here,
                           capture_output=True, text=True, timeout=10)
        if r.returncode == 0 and r.stdout.strip():
            return Path(r.stdout.strip()).parent
    except (OSError, subprocess.SubprocessError):
        pass
    return here


def marker_path(root: Path | str) -> Path:
    return Path(root) / "handoff" / "live" / "GPU_BUSY"


def queue_dir(marker: Path) -> Path:
    return marker.parent / "gpu_queue"


def field(text: str | None, key: str) -> str | None:
    for part in (text or "").split():
        if part.startswith(key + "="):
            return part[len(key) + 1:]
    return None


def write_ticket(marker: Path, who: str, estimate_min: float) -> Path:
    q = queue_dir(marker)
    q.mkdir(parents=True, exist_ok=True)
    path = q / f"{time.time_ns():020d}-{os.getpid()}.ticket"
    path.write_text(f"{who} pid={os.getpid()} est={estimate_min:g} since {now_ct()} t={time.time():.0f}\n", encoding="utf-8")
    return path


def tickets(marker: Path) -> list[tuple[Path, str, bool]]:
    """Queue in order (oldest first): (path, text, alive). Tickets of dead processes are skipped by everyone and
    listed as stale by `status`; their writers remove them, and a stale one never blocks the queue."""
    q = queue_dir(marker)
    out = []
    for path in sorted(q.glob("*.ticket")) if q.is_dir() else []:
        try:
            text = path.read_text(encoding="utf-8", errors="replace").strip()
        except OSError:
            continue
        out.append((path, text, writer_alive(text)))
    return out


def remaining_min(text: str | None) -> float:
    """Minutes the holder or a ticket still expects to need (its estimate minus what has run, at least 1)."""
    est = float(field(text, "est") or DEFAULT_ESTIMATE_MIN)
    t = field(text, "t")
    ran = (time.time() - float(t)) / 60.0 if t and t.isdigit() else 0.0
    return max(1.0, est - ran) if field(text, "t") else est


def now_ct() -> str:
    """Local clock (the owner's PC runs on US Central), 12-hour, labelled CT."""
    return datetime.now().strftime("%I:%M %p").lstrip("0") + " CT"


def read_marker(marker: Path) -> str | None:
    try:
        return marker.read_text(encoding="utf-8", errors="replace").strip()
    except (FileNotFoundError, PermissionError, OSError):
        return None


def held_by_us(marker: Path) -> bool:
    """True when the marker exists and is the one this process tree took (its text equals STALWART_GPU_TOKEN)."""
    token = os.environ.get(TOKEN_ENV, "").strip()
    return bool(token) and read_marker(marker) == token


def holder_pid(text: str | None) -> int | None:
    v = field(text, "pid")
    return int(v) if v and v.isdigit() else None


def pid_alive(pid: int) -> bool:
    if os.name == "nt":
        out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"], capture_output=True, text=True)
        return f'"{pid}"' in out.stdout
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


DENIED = "denied"


def process_start_epoch(pid: int):
    """When process `pid` started (Unix seconds), DENIED when this user may not even ask (a system or service
    process: never one of ours), or None when it cannot be told (gone, or not Windows)."""
    if os.name != "nt":
        return None
    import ctypes
    from ctypes import wintypes
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenProcess.restype = wintypes.HANDLE
    k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    h = k32.OpenProcess(0x1000, False, pid)   # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return DENIED if ctypes.get_last_error() == 5 else None   # 5 = ERROR_ACCESS_DENIED
    try:
        ft = [wintypes.FILETIME() for _ in range(4)]
        if not k32.GetProcessTimes(h, *[ctypes.byref(f) for f in ft]):
            return None
        created = (ft[0].dwHighDateTime << 32) | ft[0].dwLowDateTime   # 100 ns since 1601
        return created / 1e7 - 11644473600.0
    finally:
        k32.CloseHandle(h)


def writer_alive(text: str | None) -> bool:
    """True while the process that wrote a ticket or marker still runs. A pid alone is not enough: Windows reuses
    pids, and after a reboot an old ticket's pid can belong to a service (2026-12-21: a Dec 19 ticket's pid 3044 was a
    fresh svchost.exe, and the queue waited on it). So the process must also have started before the text was written
    (its t=), and be one this user can query: every writer is the owner's own python or shell."""
    pid = holder_pid(text)
    if pid is None:
        return True
    if not pid_alive(pid):
        return False
    t = field(text, "t")
    if not (t and t.isdigit()):
        return True   # an old-format text without t=: the pid is all there is
    start = process_start_epoch(pid)
    if start == DENIED:
        return False
    return start is None or start <= float(t) + 5.0


def games_running() -> list[str]:
    if os.name != "nt" or os.environ.get("STALWART_GPU_SELFTEST"):   # the self-test's own children, on a temporary marker
        return []
    out = subprocess.run(["tasklist", "/FO", "CSV", "/NH"], capture_output=True, text=True).stdout.lower()
    return games_in(out)


def games_in(tasks_csv: str) -> list[str]:
    names = {line.split('"')[1] for line in tasks_csv.lower().splitlines() if line.count('"') >= 2}
    return sorted(n for n in names if n in GAMES or n.endswith(GAME_ENDINGS))


def describe(marker: Path) -> str:
    text = read_marker(marker)
    if text is None:
        return "free"
    pid = holder_pid(text)
    alive = "" if pid is None else (" (holder running)" if writer_alive(text) else " (holder pid is gone or reused: stale, ask its writer)")
    mine = " (ours: STALWART_GPU_TOKEN matches)" if held_by_us(marker) else ""
    return f"held: {text}{alive}{mine}"


def board(marker: Path) -> str:
    """Who holds the GPU and who is queued, with expected start times."""
    lines = [f"GPU {describe(marker)}"]
    playing = games_running()
    if playing:
        lines.append(f"  the owner is playing ({', '.join(playing)}): GPU work waits until the game closes")
    text = read_marker(marker)
    ahead = remaining_min(text) if text else 0.0
    if text:
        lines.append(f"  holder expects about {ahead:.0f} more min")
    live = [(p, t) for p, t, ok in tickets(marker) if ok]
    stale = [t for _, t, ok in tickets(marker) if not ok]
    for i, (_, t) in enumerate(live, 1):
        start = datetime.fromtimestamp(time.time() + ahead * 60).strftime("%I:%M %p").lstrip("0")
        lines.append(f"  {i}. {t}  -> starts about {start} CT")
        ahead += float(field(t, "est") or DEFAULT_ESTIMATE_MIN)
    if not live:
        lines.append("  queue empty")
    lines += [f"  CPU work running: {t}" for _, t in cpu_marks(marker)]
    lines += [f"  stale ticket (process gone or pid reused, ignored): {t}" for t in stale]
    return "\n".join(lines)


def writer_gone(text: str | None) -> bool:
    """True only when it is certain that the process that wrote this text has ended: Windows knows no such pid, or gave
    it to a process that started later. Stricter than `not writer_alive`: anything unclear counts as still running."""
    pid, t = holder_pid(text), field(text, "t")
    if pid is None or not (t and t.isdigit()):
        return False
    if os.name != "nt":
        return not pid_alive(pid)
    import ctypes
    start = process_start_epoch(pid)
    if start is None:
        return ctypes.get_last_error() == 87 and not pid_alive(pid)   # 87: no process has this id
    return start != DENIED and start > float(t) + 5.0


def scene_running() -> bool:
    """A scene that outlived the lock that started it still uses the GPU. Unclear counts as running."""
    if os.name != "nt":
        return False
    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq stalwart.exe", "/FO", "CSV", "/NH"], capture_output=True, text=True)
    return out.returncode != 0 or "stalwart.exe" in out.stdout.lower()


def clear_dead(marker: Path, seen: str | None, scene=scene_running) -> str | None:
    """Called by the first in the queue at every poll. Returns the text of a marker whose writer is gone, to be passed
    in again at the next poll: found gone twice, unchanged, with no scene drawing, the marker is removed."""
    text = read_marker(marker)
    if not writer_gone(text) or scene():
        return None
    if text == seen and read_marker(marker) == text:
        drop(marker)
        print(f"{now_ct()} cleared a dead GPU marker, its program is gone: {text}", flush=True)
        return None
    return text


def drop(p: Path, tries: int = 60, poll_s: float = 0.05, empty: bool = False) -> None:
    """Remove a file that others may be reading. Windows refuses to delete a file somebody has open, and one status
    board at the wrong moment ended a build before it began (2026-12-21). One that cannot go is left: its writer's
    pid makes it stale. empty: a mark whose writer lives on is emptied instead, and readers skip a mark without text."""
    for i in range(tries):
        try:
            p.unlink(missing_ok=True)
            return
        except PermissionError:
            if i + 1 < tries:
                time.sleep(poll_s)
    if empty:
        with contextlib.suppress(OSError):
            p.write_text("", encoding="utf-8")


def acquire(marker: Path, who: str, max_wait_min: float | None = None, poll_s: float = 10.0,
            busy=games_running, estimate_min: float = DEFAULT_ESTIMATE_MIN) -> str | None:
    """Queue for the GPU and take the marker, or return None when this process tree already holds it. Waits its turn
    (oldest live ticket first) while someone holds the marker or `busy()` names a game. Patience: max_wait_min
    (STALWART_GPU_MAX_WAIT_MIN, default 30) or, if longer, the work queued ahead + 15 min; then one STALLED line naming
    the holder and the queue, exit 3, so a background run ends and its owner is notified."""
    if held_by_us(marker):
        return None
    if max_wait_min is None:
        max_wait_min = float(os.environ.get("STALWART_GPU_MAX_WAIT_MIN", "30"))
    ticket = write_ticket(marker, who, estimate_min)
    since = time.time()
    dead = None
    try:
        while True:
            live = [p for p, _, ok in tickets(marker) if ok]
            first = bool(live) and live[0] == ticket
            blockers = busy()
            if first and read_marker(marker) is None and not blockers:
                token = f"{who} pid={os.getpid()} est={estimate_min:g} since {now_ct()} t={time.time():.0f}"
                try:
                    marker.parent.mkdir(parents=True, exist_ok=True)
                    with marker.open("x", encoding="utf-8") as f:
                        f.write(token + "\n")
                    os.environ[TOKEN_ENV] = token
                    return token
                except FileExistsError:
                    pass
            dead = clear_dead(marker, dead) if first else None
            text = read_marker(marker)
            ahead = (remaining_min(text) if text else 0.0) + sum(
                float(field(t, "est") or DEFAULT_ESTIMATE_MIN) for p, t, ok in tickets(marker) if ok and p.name < ticket.name)
            limit = max(max_wait_min, ahead + 15.0) if max_wait_min >= 1.0 else max_wait_min
            if blockers and max_wait_min >= 1.0:
                since = time.time()   # the owner may play for hours: that is no stall, and patience starts after it
            if time.time() - since > limit * 60.0:
                print(f"{now_ct()} STALLED: waited over {limit:.0f} min for the GPU ({who}); games: {blockers}. "
                      f"Exit 3; rerun the same command to resume.\n{board(marker)}", flush=True)
                sys.exit(3)
            pos = live.index(ticket) + 1 if ticket in live else 0
            print(f"{now_ct()} waiting for the GPU ({who}): place {pos} of {len(live)}, about {ahead:.0f} min of work "
                  f"ahead; GPU_BUSY {describe(marker)}; games: {blockers}", flush=True)
            time.sleep(poll_s)
    finally:
        drop(ticket)


def release(marker: Path, token: str | None) -> None:
    """Deletes the marker only if it still holds this token (None = re-entrant hold: nothing to release)."""
    if not token:
        return
    if read_marker(marker) == token:
        drop(marker)
    if os.environ.get(TOKEN_ENV) == token:
        del os.environ[TOKEN_ENV]


@contextlib.contextmanager
def hold(marker: Path, who: str, **kw):
    token = acquire(marker, who, **kw)
    try:
        yield token
    finally:
        release(marker, token)


def wants_quiet(text: str | None) -> bool:
    """A holder that measures time: other CPU work would change its numbers."""
    return bool(text) and any(w in text.lower() for w in ("timing", "buildscene", "perfab", "quiet"))


def mark_time(mark: Path) -> int:
    """When a `cpu` command was started: its mark is named <pid>-<ns>.txt."""
    tail = mark.stem.rpartition("-")[2]
    return int(tail) if tail.isdigit() else 0


def cpu_marks(marker: Path) -> list[tuple[Path, str]]:
    """The `cpu` commands running now. The mark of a killed one is removed: this file wrote it and nothing else reads it."""
    out = []
    for p in sorted((marker.parent / "cpu_busy").glob("*.txt")):
        text = read_marker(p)
        if text and writer_alive(text):
            out.append((p, text))
        elif text:
            drop(p, tries=1)
    return out


def wait_cpu_idle(marker: Path, max_wait_s: float = 600.0, poll_s: float = 2.0) -> bool:
    """For a timing that has the GPU: let running `cpu` commands finish. False when one was still there at the end."""
    end, told = time.time() + max_wait_s, False
    while busy := cpu_marks(marker):
        if not told:
            print(f"{now_ct()} timing waits for CPU work to finish: {'; '.join(t for _, t in busy)}", flush=True)
            told = True
        if time.time() > end:
            print(f"{now_ct()} WARNING: CPU work is still running; do not trust these timings", flush=True)
            return False
        time.sleep(poll_s)
    return True


def cmd_cpu(root: Path, who: str, command: list[str], cwd: Path | None = None, max_wait_s: float = 3600.0,
            poll_s: float = 3.0) -> int:
    """Run CPU-heavy work, never into somebody's timing."""
    if not command:
        sys.exit("gpu_lock cpu: give the command after --")
    marker = marker_path(root)
    mark = marker.parent / "cpu_busy" / f"{os.getpid()}-{time.time_ns()}.txt"
    mark.parent.mkdir(parents=True, exist_ok=True)
    end, told = time.time() + max_wait_s, False
    try:
        while True:
            mark.write_text(f"{who} pid={os.getpid()} since {now_ct()} t={time.time():.0f}", encoding="utf-8")   # first the mark, then the look
            holder = read_marker(marker) or next((t for _, t, ok in tickets(marker) if ok), None)   # between two jobs: the next in line
            quiet = wants_quiet(holder) and not held_by_us(marker) and writer_alive(holder)
            # Marks sort by their start, so the oldest CPU_JOBS go first and the others keep their turn.
            playing = games_running()
            jobs = 1 if playing else CPU_JOBS
            turn = sum(1 for p, _ in cpu_marks(marker) if mark_time(p) < mark_time(mark)) < jobs
            if not quiet and turn:
                # No stdin: "cmd /c" typed in Git Bash becomes "cmd C:/", a prompt that waited nine minutes for a key
                # (2026-12-21) and would have held every timing up. Without a keyboard it ends at once.
                env = dict(os.environ)
                if playing:   # half the cores for the game, whatever the priorities do
                    env.setdefault("CMAKE_BUILD_PARALLEL_LEVEL", str(max(1, (os.cpu_count() or 2) // 2)))
                return subprocess.run(command, cwd=cwd or root, stdin=subprocess.DEVNULL, env=env,
                                      creationflags=LOWEST_PRIORITY).returncode
            if quiet:
                drop(mark, empty=True)
            if not told:
                print(f"{now_ct()} CPU work waits for " + (f"a timing: {holder}" if quiet else f"its turn ({jobs} at a time)"), flush=True)
                told = True
            if time.time() > end:
                print(f"{now_ct()} STALLED: no turn for CPU work in {max_wait_s / 60:.0f} min. Exit 3; nothing was run.", flush=True)
                return 3
            time.sleep(poll_s)
    finally:
        drop(mark)


def cmd_run(root: Path, who: str, command: list[str], max_wait_min: float | None, estimate_min: float,
            cwd: Path | None = None) -> int:
    if not command:
        sys.exit("gpu_lock run: give the command after --")
    marker = marker_path(root)
    with hold(marker, who, max_wait_min=max_wait_min, estimate_min=estimate_min):
        if wants_quiet(who):
            wait_cpu_idle(marker)
        return subprocess.run(command, cwd=cwd or root, stdin=subprocess.DEVNULL).returncode   # the child inherits STALWART_GPU_TOKEN


# ------------------------------------------------------------------------------------------------ self-test
def selftest() -> int:
    fails = 0

    def check(ok: bool, what: str) -> None:
        nonlocal fails
        print(f"  {'PASS' if ok else 'FAIL'}  {what}", flush=True)
        fails += 0 if ok else 1

    me = [sys.executable, "-I", os.path.abspath(__file__)]
    no_games = lambda: []  # noqa: E731
    os.environ.pop(TOKEN_ENV, None)
    os.environ["STALWART_GPU_SELFTEST"] = "1"   # the owner may be playing while this runs
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        marker = marker_path(root)

        # 1. a free GPU is taken, and the token is put in the environment
        token = acquire(marker, "selftest", max_wait_min=0.01, poll_s=0.01, busy=no_games)
        check(token is not None and read_marker(marker) == token, "free marker is taken with the holder's token")
        check(os.environ.get(TOKEN_ENV) == token and f"pid={os.getpid()}" in token, "token in STALWART_GPU_TOKEN, names the pid")

        # 1b. two worktrees of one repository share the lock; outside git the folder itself is used
        repo, tree = root / "repo", root / "tree"
        git = ["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false"]
        for args in (["init", "-q", str(repo)], ["-C", str(repo), "commit", "-q", "--allow-empty", "-m", "x"],
                     ["-C", str(repo), "worktree", "add", "-q", str(tree)]):
            subprocess.run(git + args, capture_output=True, timeout=60)
        check(tree.is_dir() and shared_root(tree) == shared_root(repo) and shared_root(tree).name == "repo",
              "a worktree uses the main checkout's lock")
        there = subprocess.run(me + ["run", "--who", "selftest", "--", sys.executable, "-c", "import os; print(os.getcwd())"],
                               cwd=tree, capture_output=True, text=True, timeout=60, env={k: v for k, v in os.environ.items() if k != TOKEN_ENV})
        check(there.returncode == 0 and Path(there.stdout.strip().splitlines()[-1]).name == "tree",
              "the command still runs in the folder it was started from")

        # 2. a child that inherits the token does not wait for its parent's marker and does not delete it
        child = subprocess.run(me + ["_child_acquire", str(root)], capture_output=True, text=True, timeout=60)
        check(child.returncode == 0 and "reentrant" in child.stdout, "child of the holder goes straight through (re-entrant)")
        check(read_marker(marker) == token, "the child left the parent's marker in place")

        # 3. mutation: the same child without the token must stall (this is the 2026-12-19 deadlock)
        env = {k: v for k, v in os.environ.items() if k != TOKEN_ENV}
        env["STALWART_GPU_MAX_WAIT_MIN"] = "0.005"
        child = subprocess.run(me + ["_child_acquire", str(root)], capture_output=True, text=True, timeout=60, env=env)
        check(child.returncode == 3 and "STALLED" in child.stdout and "selftest pid=" in child.stdout,
              "without the token the child stalls with exit 3 and names the holder")

        # 4. release deletes only our own marker
        release(marker, "someone else pid=1")
        check(read_marker(marker) == token, "release with another token leaves the marker")
        release(marker, token)
        check(read_marker(marker) is None and TOKEN_ENV not in os.environ, "release with our token removes it and the env")

        # 5. a foreign marker from a dead pid without a time: reported as stale, never deleted
        marker.write_text("claude-9 test pid=999999 since 1:00 AM CT\n", encoding="utf-8")
        check("stale" in describe(marker), "status calls a marker from a dead pid stale")
        try:
            acquire(marker, "selftest", max_wait_min=0.002, poll_s=0.01, busy=no_games)
            check(False, "acquire behind a foreign marker stalls")
        except SystemExit as e:
            check(e.code == 3, "acquire behind a foreign marker stalls with exit 3")
        check(read_marker(marker) is not None, "the foreign marker was not deleted")
        # 5b. the same with a time: cleared at the second look, not the first; never while a scene draws or the writer lives
        gone = "claude-9 test pid=999999 est=1 since 1:00 AM CT t=1000000000"
        marker.write_text(gone + "\n", encoding="utf-8")
        seen = clear_dead(marker, None, scene=lambda: False)
        check(seen == gone and read_marker(marker) == gone, "a dead marker survives the first look")
        check(clear_dead(marker, seen, scene=lambda: True) is None and read_marker(marker) == gone,
              "a dead marker stays while a scene still draws")
        clear_dead(marker, "another text", scene=lambda: False)
        check(read_marker(marker) == gone, "a marker that changed between two looks stays")
        clear_dead(marker, seen, scene=lambda: False)
        check(read_marker(marker) is None, "a dead marker is cleared at the second look")
        mine = f"claude-9 test pid={os.getpid()} est=1 since 1:00 AM CT t={time.time():.0f}"
        marker.write_text(mine + "\n", encoding="utf-8")
        clear_dead(marker, clear_dead(marker, None, scene=lambda: False), scene=lambda: False)
        check(read_marker(marker) == mine, "a living writer's marker is never cleared")
        marker.write_text("claude-9 test pid=999999 since 1:00 AM CT\n", encoding="utf-8")
        marker.unlink()

        listed = games_in('"Marvel-Win64-Shipping.exe","5"\n"cs2.exe","6"\n"stalwart.exe","7"\n"win64-shipping-notes.exe","8"\n')
        check(listed == ["cs2.exe", "marvel-win64-shipping.exe"], "games are found by name and by their engine's ending")
        # 6. a game counts as busy
        try:
            acquire(marker, "selftest", max_wait_min=0.002, poll_s=0.01, busy=lambda: ["cs2.exe"])
            check(False, "a running game blocks")
        except SystemExit as e:
            check(e.code == 3 and read_marker(marker) is None, "a running game blocks (exit 3, no marker taken)")

        # 7. `run`: the command sees the marker as its own, nested tools go through, exit code passes, marker removed
        script = root / "nested.py"
        script.write_text(
            "import os,sys,subprocess\n"
            f"m=open(r'{marker}',encoding='utf-8').read().strip()\n"
            "assert m==os.environ.get('STALWART_GPU_TOKEN'), 'token mismatch'\n"
            f"r=subprocess.run([sys.executable,'-I',r'{os.path.abspath(__file__)}','_child_acquire',r'{root}'],capture_output=True,text=True)\n"
            "print(r.stdout.strip()); sys.exit(7 if 'reentrant' in r.stdout else 1)\n", encoding="utf-8")
        env = {k: v for k, v in os.environ.items() if k != TOKEN_ENV}
        env["STALWART_GPU_MAX_WAIT_MIN"] = "0.01"
        r = subprocess.run(me + ["run", "--root", str(root), "--who", "selftest-run", "--", sys.executable, "-I", str(script)],
                           capture_output=True, text=True, timeout=60, env=env)
        check(r.returncode == 7, f"run: nested tool goes through and the exit code passes (got {r.returncode})")
        check(read_marker(marker) is None, "run: marker removed afterwards")

        # 8. the queue: first come, first served. A live ticket ahead blocks even when the GPU is free.
        sleeper = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(60)"])
        try:
            q = queue_dir(marker)
            q.mkdir(parents=True, exist_ok=True)
            ahead = q / f"{1:020d}-{sleeper.pid}.ticket"
            ahead.write_text(f"codex shading walls pid={sleeper.pid} est=20 since 5:00 AM CT t={time.time():.0f}\n", encoding="utf-8")
            check("1. codex shading walls" in board(marker), "board lists the queued batch first, with its estimate")
            try:
                acquire(marker, "selftest", max_wait_min=0.002, poll_s=0.01, busy=no_games)
                check(False, "a live ticket ahead blocks a free GPU")
            except SystemExit as e:
                check(e.code == 3 and read_marker(marker) is None, "a live ticket ahead blocks a free GPU (no queue jumping)")
            check(ahead.exists() and len(list(q.glob("*.ticket"))) == 1, "the waiter removed its own ticket, not the other")
            sleeper.kill()
            sleeper.wait(10)
            check("stale ticket" in board(marker), "board marks a ticket whose process is gone as stale")
            token = acquire(marker, "selftest", max_wait_min=0.01, poll_s=0.01, busy=no_games)
            check(token is not None and "est=5" in token, "a stale ticket never blocks: next in line takes the GPU")
            release(marker, token)
            ahead.unlink()
        finally:
            if sleeper.poll() is None:
                sleeper.kill()

        # 9. patience grows with the work ahead: a 60-minute holder means a waiter will not stall at 30 minutes
        marker.write_text(f"claude-3 snow pid={os.getpid()} est=60 since now t={time.time():.0f}\n", encoding="utf-8")
        check(remaining_min(read_marker(marker)) > 58.0, "the holder's remaining minutes come from its estimate")
        check("holder expects about 60 more min" in board(marker), "board shows the holder's remaining minutes")
        marker.unlink()

        # 10. a reused pid (2026-12-21): a ticket whose pid now belongs to a process that started after the ticket was
        #     written is stale, and so is one whose pid this user may not query (a system service). Live writers that
        #     started before their ticket still count (test 8).
        late = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(60)"])
        try:
            q = queue_dir(marker)
            q.mkdir(parents=True, exist_ok=True)
            old = q / f"{2:020d}-{late.pid}.ticket"
            old.write_text(f"claude-1 roof8 pid={late.pid} est=3 since 10:12 PM CT t={time.time() - 3600:.0f}\n", encoding="utf-8")
            if os.name == "nt":
                check(process_start_epoch(late.pid) not in (None, DENIED), "a child of ours has a readable start time")
                check(not writer_alive(old.read_text(encoding="utf-8")), "a pid reused after its ticket was written is stale")
                check("pid reused" in board(marker), "board calls the reused-pid ticket stale")
                token = acquire(marker, "selftest", max_wait_min=0.01, poll_s=0.01, busy=no_games)
                check(token is not None, "a reused-pid ticket never blocks: next in line takes the GPU")
                release(marker, token)
                check(not writer_alive(f"svc pid=4 est=3 t={time.time():.0f}"), "a system process (pid 4) is never a writer")
                fresh = f"claude-1 pid={late.pid} est=3 t={time.time() + 1:.0f}"
                check(writer_alive(fresh), "mutation guard: the same process with a later ticket is still live")
            old.unlink()
        finally:
            late.kill()
            late.wait(10)

    # CPU work and timings
    with tempfile.TemporaryDirectory() as t:
        root = Path(t)
        marker = marker_path(root)
        marker.parent.mkdir(parents=True)
        env = {k: v for k, v in os.environ.items() if k != TOKEN_ENV}
        say = [sys.executable, "-c", "print('ran')"]
        mine = f"pid={os.getpid()} est=3 t={time.time():.0f}"
        check(wants_quiet("claude-1 BuildScene A/B") and wants_quiet("roof 5-run timing") and not wants_quiet("roof r5 look (10 shots)"),
              "a timing is told from a render by its --who")
        marker.write_text(f"claude-1 roof look {mine}", encoding="utf-8")
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 0, "CPU work runs beside a render")
        marker.write_text(f"claude-1 BuildScene timing {mine}", encoding="utf-8")
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 3, "CPU work never runs into a timing")
        check(not cpu_marks(marker), "waiting CPU work leaves no mark that would hold the timing up")
        saved = os.environ.get(TOKEN_ENV)
        os.environ[TOKEN_ENV] = read_marker(marker) or ""
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 0, "a timing's own CPU work does not wait on itself")
        os.environ.pop(TOKEN_ENV) if saved is None else os.environ.__setitem__(TOKEN_ENV, saved)
        marker.write_text("claude-1 BuildScene timing pid=999999 est=3 t=1", encoding="utf-8")
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 0, "a dead timing holds nobody up")
        marker.unlink()
        ticket = write_ticket(marker, "claude-1 BuildScene timing", 3)
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 3, "CPU work does not slip in between two jobs when a timing is next")
        ticket.unlink()
        ticket = write_ticket(marker, "claude-1 roof look", 3)
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 0, "a render next in line does not hold CPU work up")
        ticket.unlink()
        busy = marker.parent / "cpu_busy" / "x.txt"
        busy.write_text(f"claude-3 build {mine}", encoding="utf-8")
        check(not wait_cpu_idle(marker, 0, 0.01), "a timing waits for a build that is already running")
        check("CPU work running: claude-3 build" in board(marker), "the board shows running CPU work")
        for i in range(CPU_JOBS):
            (busy.parent / f"1-{i}.txt").write_text(f"claude-3 build {mine}", encoding="utf-8")
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 3, "no more than CPU_JOBS heavy jobs at once")
        for i in range(CPU_JOBS):
            (busy.parent / f"1-{i}.txt").write_text("claude-3 build pid=999999 t=1", encoding="utf-8")
        check(cmd_cpu(root, "selftest", say, max_wait_s=0, poll_s=0.01) == 0, "dead jobs take nobody's turn")
        check(cmd_cpu(root, "selftest", [sys.executable, "-c", "import sys; sys.exit(9 if sys.stdin.read() == '' else 1)"],
                      max_wait_s=0, poll_s=0.01) == 9, "a command that asks for a key gets the end of input, not a wait")
        if os.name == "nt":
            ask = "import ctypes, sys; k = ctypes.windll.kernel32; sys.exit(7 if k.GetPriorityClass(ctypes.c_void_p(-1)) == 0x40 else 1)"
            check(cmd_cpu(root, "selftest", [sys.executable, "-c", ask], max_wait_s=0, poll_s=0.01) == 7, "CPU work runs at the lowest priority")
        busy.write_text(f"claude-3 build {mine}", encoding="utf-8")
        with open(busy, encoding="utf-8"):   # another agent's board reads the mark at the moment it should go
            drop(busy, tries=2, poll_s=0.01, empty=True)
            check(not cpu_marks(marker), "a mark that is being read is emptied, and an empty mark holds nobody up")
        reader = open(marker.parent / "held.txt", "w+", encoding="utf-8")
        threading.Timer(0.1, reader.close).start()
        drop(marker.parent / "held.txt")
        check(not (marker.parent / "held.txt").exists(), "a file goes as soon as its reader lets go")
        busy.write_text("claude-3 build pid=999999 t=1", encoding="utf-8")
        check(wait_cpu_idle(marker, 0, 0.01), "a dead build holds no timing up")

    print(f"gpu_lock selftest: {'passed' if fails == 0 else 'FAILED'} ({fails} failing)")
    return 1 if fails else 0


def main() -> int:
    if len(sys.argv) >= 3 and sys.argv[1] == "_child_acquire":   # selftest helper
        marker = marker_path(sys.argv[2])
        token = acquire(marker, "selftest-child", poll_s=0.01, busy=lambda: [])
        print("reentrant" if token is None else "took")
        release(marker, token)
        return 0
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--selftest", action="store_true")
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run", help="hold the GPU while one command runs")
    r.add_argument("--root", default="", help="run the command in this checkout (default: the current folder). The lock is "
                   "the shared checkout's either way")
    r.add_argument("--who", required=True, help='who and what, e.g. "claude-3 snow timing"')
    r.add_argument("--max-wait", type=float, default=None, help="minutes before STALLED (default 30, or the queue ahead + 15)")
    r.add_argument("--estimate", type=float, default=DEFAULT_ESTIMATE_MIN, help="minutes this batch needs (shown on the board)")
    r.add_argument("command", nargs=argparse.REMAINDER)
    c = sub.add_parser("cpu", help="run a build or a test suite, but never into somebody's timing")
    c.add_argument("--root", default="", help="run the command in this checkout (default: the current folder)")
    c.add_argument("--who", required=True, help='who and what, e.g. "claude-2 build-aa"')
    c.add_argument("command", nargs=argparse.REMAINDER)
    s = sub.add_parser("status")
    s.add_argument("--root", default="")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if a.cmd in ("run", "cpu"):
        cmd = a.command[1:] if a.command[:1] == ["--"] else a.command
        here = Path(a.root or ".").resolve()
        if a.cmd == "cpu":
            return cmd_cpu(shared_root(here), a.who, cmd, cwd=here)
        return cmd_run(shared_root(here), a.who, cmd, a.max_wait, a.estimate, cwd=here)
    if a.cmd == "status":
        print(board(marker_path(shared_root(a.root or "."))))
        return 0
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
