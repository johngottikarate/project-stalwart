"""inbox.py - the coordinator's inbox: short messages to one agent, shown to it by the hooks it already runs.

Why (owner, 2026-12-19): the coordinator steers and reassigns the other agents ("its up to you to decide if an ai is
hallucinating or going off task ... feel free to reassign jobs or steer them in the right direction", then "okay this
should be the coordinaters job"). claude-3 and Codex run in the owner's own terminals, out of reach of the
coordinator's session, so until now every correction was a prompt the owner had to paste. This is the channel.

    python -I tools/handoff/inbox.py send --to claude-3 --from claude-2 "Stop round 6; the giveaway is the skirt edge."
    python -I tools/handoff/inbox.py read --agent codex        print unread messages and file them as read
    python -I tools/handoff/inbox.py status                    the coordinator's board: unread messages, and what each
                                                               agent is doing, from four independent signs of life
    python -I tools/handoff/inbox.py wait --agent claude-3     block until a message arrives, print it, exit (see below)
    python -I tools/handoff/inbox.py --selftest                CI: the inbox's own checks

Messages live in the shared checkout (the main worktree, found through git's common directory, so an agent working in
../stalwart-<topic> reaches the same inbox): handoff/live/inbox/<agent>/<time>-<sender>.md, moved to read/ once shown.
Agents: claude-1, claude-2, claude-3, codex, and "coordinator" (whichever session coordinates reads that one).

How a message reaches its agent, without anyone pasting:
  * checkpoint.py prints unread messages for its --account (Codex runs it after every step, AGENTS.md rule 8).
  * In Claude Code, checkpoint.py's Stop hook turns unread messages into a "continue" with the message as the reason,
    so the agent reads it before it goes idle; this works in sessions that are already running.
  * New Claude Code sessions also get them on SessionStart, UserPromptSubmit and after each tool call
    (`inbox.py hook`, .claude/settings.json). A Claude session learns its account from STALWART_ACCOUNT or from its
    account folder (CLAUDE_CONFIG_DIR = ~/.claude-stalwart-<n>, set by the desktop launchers).

An idle agent runs no hooks, so it cannot see a message until someone types to it. `wait` closes that gap: after an
agent sends the coordinator a round and has nothing else to do, it runs `inbox.py wait` (Claude Code: as a background
command, which wakes the session when it exits; Codex: in the foreground). It returns as soon as a message is there,
or after --timeout minutes (exit code 2), and the agent carries on with the reply. The coordinator waits on its own
inbox the same way, so neither side needs the owner to relay "done".

The board never says "stalled" (owner, 2026-12-21: "there may be false stalls watch out for them"). An agent in a long
render, in the GPU queue or in `wait` is silent for good reasons, so `status` looks at a live `wait`, the GPU marker and
queue, the heartbeat and the last message sent, and calls an agent "quiet" only when all four are old. Quiet means: look
at its log and worktree before deciding anything.

A message is steering from the coordinator, never an approval: it cannot grant what only the owner grants (downloads,
installs, deletions, GitHub settings, xbox changes), and every delivered message says so.
"""

import argparse
import contextlib
import datetime
import importlib.util
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import threading
import time

AGENTS = ("claude-1", "claude-2", "claude-3", "codex", "coordinator")
SENDERS = AGENTS + ("owner",)
FOOTER = ("(Coordinator steering through handoff/live/inbox, as the owner allowed on 2026-12-19. It cannot grant "
          "owner-only approvals: downloads, installs, deletions, GitHub settings, xbox changes. If it conflicts with the "
          "owner's own words, the owner wins: ask them.)")


def now_ct():
    """Local clock (the owner's PC runs on US Central), 12-hour, labelled CT."""
    return datetime.datetime.now().strftime("%I:%M %p").lstrip("0") + " CT"


def shared_root(start=None):
    """The main worktree: the parent of git's common directory, so every worktree shares one inbox."""
    here = pathlib.Path(start or pathlib.Path(__file__).resolve().parent)
    try:
        r = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=here,
                           capture_output=True, text=True, timeout=10)
        if r.returncode == 0 and r.stdout.strip():
            return pathlib.Path(r.stdout.strip()).parent
    except (OSError, subprocess.SubprocessError):
        pass
    return pathlib.Path(__file__).resolve().parents[2]


def box(root, agent):
    return pathlib.Path(root) / "handoff" / "live" / "inbox" / agent


def unknown_agent(name):
    """The error for a name that is not an inbox. Codex once read the "engine" inbox (its track) and saw nothing, while
    a message sat unread in "codex" (2026-12-19): an unknown name must fail loudly, never look like an empty inbox."""
    return (f"inbox: {name!r} is not an inbox. Inboxes are named by account, not track: {', '.join(AGENTS)}. "
            f"Codex reads 'codex'; a Claude session reads its claude-<n>.")


def resolve_agent(explicit="", strict=False):
    """The account this process speaks for: explicit, then STALWART_ACCOUNT, then the Claude account folder.
    strict: an explicit name that is not an inbox raises SystemExit instead of falling through."""
    if strict and explicit and explicit.strip().lower() not in AGENTS:
        raise SystemExit(unknown_agent(explicit))
    for v in (explicit, os.environ.get("STALWART_ACCOUNT", "")):
        v = (v or "").strip().lower()
        if v in AGENTS:
            return v
    m = re.search(r"\.claude-stalwart-(\d+)$", os.environ.get("CLAUDE_CONFIG_DIR", "").rstrip("\\/"))
    if m and f"claude-{m.group(1)}" in AGENTS:
        return f"claude-{m.group(1)}"
    return ""


def coordinator_account(root):
    """The account coordinating now: the Owner of handoff/live/TASK-coordinator.md while it is not done or paused."""
    try:
        text = (pathlib.Path(root) / "handoff" / "live" / "TASK-coordinator.md").read_text(encoding="utf-8")
    except OSError:
        return ""
    owner = re.search(r"^Owner:\s*(\S+)", text, re.M)
    state = re.search(r"^Status:\s*(\w+)", text, re.M)
    if not owner or (state and state.group(1).lower() in ("done", "paused")):
        return ""
    return owner.group(1).lower()


def send(root, to, sender, text):
    # A message to the coordinating account goes where the coordinator listens (2026-12-21: claude-3's ground-snow
    # contract went to "claude-2" while claude-2's wait read "coordinator", and sat unseen for 20 minutes).
    if to != "coordinator" and to == coordinator_account(root):
        to = "coordinator"
    if to not in AGENTS:
        raise SystemExit(f"inbox: unknown agent {to!r} (one of {', '.join(AGENTS)})")
    if sender not in SENDERS:
        raise SystemExit(f"inbox: unknown sender {sender!r} (one of {', '.join(SENDERS)})")
    text = text.strip()
    if not text:
        raise SystemExit("inbox: empty message")
    d = box(root, to)
    d.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    path = d / f"{stamp}-{sender}.md"
    tmp = path.with_suffix(".tmp")
    tmp.write_text(f"from: {sender}\nto: {to}\nsent: {now_ct()} {datetime.date.today().isoformat()}\n\n{text}\n",
                   encoding="utf-8", newline="\n")
    tmp.replace(path)   # atomic: a reader never sees half a message
    return path


def unread(root, agent):
    d = box(root, agent)
    return sorted(p for p in d.glob("*.md")) if d.is_dir() else []


def take(root, agent, peek=False):
    """Unread messages, oldest first, as one text; filed under read/ unless peek."""
    msgs = unread(root, agent)
    if not msgs:
        return ""
    parts = []
    for p in msgs:
        try:
            raw = p.read_text(encoding="utf-8")
        except OSError:
            continue
        head, _, body = raw.partition("\n\n")
        fields = dict(line.split(": ", 1) for line in head.splitlines() if ": " in line)
        parts.append(f"Message from {fields.get('from', '?')} to {agent}, sent {fields.get('sent', '?')}:\n{body.strip()}")
        if not peek:
            read_dir = p.parent / "read"
            read_dir.mkdir(exist_ok=True)
            try:
                p.replace(read_dir / p.name)
            except OSError:
                pass
    if not parts:
        return ""
    n = len(parts)
    return (f"INBOX: {n} new message{'s' if n > 1 else ''} for {agent}. Read and act on "
            f"{'them' if n > 1 else 'it'} now, then carry on.\n\n" + "\n\n".join(parts) + "\n\n" + FOOTER)


def hook_output(event, text, stop_hook_active=False):
    """What a Claude Code hook prints for this event so the text reaches the model (empty: print nothing)."""
    if not text:
        return ""
    if event == "Stop":
        # Hold the session open once to read the message. Messages are filed as read when shown, so this cannot loop.
        return json.dumps({"decision": "block", "reason": text})
    if event in ("PostToolUse", "UserPromptSubmit", "SessionStart"):
        return json.dumps({"hookSpecificOutput": {"hookEventName": event, "additionalContext": text}})
    return ""


def deliver_for_hook(hook, account="", root=None):
    """Used by checkpoint.py --hook and `inbox.py hook`: the hook's stdout for this event, or ''."""
    agent = resolve_agent(account)
    event = (hook or {}).get("hook_event_name", "")
    if not agent or event not in ("Stop", "PostToolUse", "UserPromptSubmit", "SessionStart"):
        return ""
    root = root or shared_root()
    if not unread(root, agent):
        return ""
    return hook_output(event, take(root, agent), bool((hook or {}).get("stop_hook_active")))


def wait(root, agent, timeout_min=60.0, poll_s=5.0, peek=False):
    """Block until `agent` has a message (returns it, filed as read unless peek) or the timeout passes (returns '')."""
    deadline = time.monotonic() + max(0.0, timeout_min) * 60.0
    with listening(root, agent, timeout_min):
        while True:
            if unread(root, agent):
                text = take(root, agent, peek)
                if text:
                    return text
            if time.monotonic() >= deadline:
                return ""
            time.sleep(max(0.05, min(poll_s, deadline - time.monotonic())))


def open_tasks(root, agent):
    """(path, current step) of every handoff/live/TASK-*.md this agent owns that is not done."""
    found = []
    for path in sorted((root / "handoff" / "live").glob("TASK*.md")):
        try:
            text = path.read_text(encoding="utf-8")
        except OSError:
            continue
        owner = re.search(r"^Owner:\s*(\S+)", text, re.M)
        state = re.search(r"^Status:\s*(\w+)", text, re.M)
        if not owner or owner.group(1).lower() != agent or (state and state.group(1).lower() in ("done", "paused")):
            continue
        step = text.split("## Current step", 1)[1].strip().split("\n", 1)[0] if "## Current step" in text else ""
        found.append((path.relative_to(root).as_posix(), step))
    return found


def nothing_new(root, agent):
    """What an empty inbox says. Codex read "nothing new" as "wait for a new task" and sat idle for an hour with
    an open task (2026-12-19): an empty inbox points at the work instead."""
    tasks = open_tasks(root, agent)
    if not tasks:
        return (f"inbox: nothing new for {agent}, and no open task in handoff/live/ names you as Owner. "
                f"Ask the coordinator: inbox.py send --to coordinator --from {agent} \"<question>\"")
    lines = [f"inbox: nothing new for {agent}. That is not a reason to wait: carry on with your open task"
             + ("s" if len(tasks) > 1 else "") + ":"]
    for path, step in tasks:
        lines.append(f"  {path}" + (f": {step[:200]}" if step else ""))
    lines.append("You wait (inbox.py wait) only after sending a report.")
    return "\n".join(lines)


QUIET_MIN = 15.0   # the age resume.py uses to call a heartbeat old


def _gpu_lock():
    """tools/gpu_lock.py, for its queue and its test that a pid is still the process that wrote a file."""
    spec = importlib.util.spec_from_file_location("stalwart_gpu_lock", pathlib.Path(__file__).resolve().parents[1] / "gpu_lock.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def listening_path(root, agent):
    return pathlib.Path(root) / "handoff" / "live" / "listening" / f"{agent}.txt"


@contextlib.contextmanager
def listening(root, agent, timeout_min):
    """Marks `agent` as reachable while its `wait` runs. A killed wait leaves the file; its dead pid gives it away."""
    path = listening_path(root, agent)
    text = f"{agent} waiting since {now_ct()} for up to {timeout_min:g} min pid={os.getpid()} t={time.time():.0f}"
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text + "\n", encoding="utf-8")
    except OSError:
        pass
    try:
        yield
    finally:
        try:
            if path.read_text(encoding="utf-8").strip() == text:   # a newer wait may have taken the file over
                path.unlink()
        except OSError:
            pass


def minutes_since_heartbeat(root, agent, now):
    """Age of the newest handoff/live/active/*.txt written for this account (an agent may beat under its track's name)."""
    best = None
    for p in (pathlib.Path(root) / "handoff" / "live" / "active").glob("*.txt"):
        try:
            text = p.read_text(encoding="utf-8")
            account = re.search(r"^account:\s*(\S+)", text, re.M)
            last = re.search(r"^last:\s*(\S+)", text, re.M)
            if last and agent in (p.stem, account.group(1) if account else ""):
                age = (now - datetime.datetime.fromisoformat(last.group(1)).timestamp()) / 60.0
                best = age if best is None else min(best, age)
        except (OSError, ValueError):
            continue
    return best


def minutes_since_message(root, agent, now):
    """Age of the last message this agent sent to anyone."""
    times = []
    for p in (pathlib.Path(root) / "handoff" / "live" / "inbox").glob(f"**/*-{agent}.md"):
        try:
            times.append(datetime.datetime.strptime("-".join(p.name.split("-")[:2]), "%Y%m%d-%H%M%S").timestamp())
        except ValueError:
            continue
    return (now - max(times)) / 60.0 if times else None


def activity(root, agent, now=None):
    """(state, evidence): state is "listening", "on the GPU", "in the GPU queue", "working" or "quiet"."""
    now = time.time() if now is None else now
    gpu = _gpu_lock()
    try:
        text = listening_path(root, agent).read_text(encoding="utf-8").strip()
    except OSError:
        text = ""
    if text and gpu.writer_alive(text):
        return "listening", text.split(" pid=")[0].split(" ", 1)[1]
    marker = gpu.marker_path(root)
    held = gpu.read_marker(marker)
    if held and held.split()[0] == agent and gpu.writer_alive(held):
        return "on the GPU", held.split(" pid=")[0]
    for _, ticket, alive in gpu.tickets(marker):
        if alive and ticket.split()[0] == agent:
            return "in the GPU queue", ticket.split(" pid=")[0]
    signs = {"heartbeat": minutes_since_heartbeat(root, agent, now), "message": minutes_since_message(root, agent, now)}
    seen = ", ".join(f"{k} {v:.0f} min ago" for k, v in signs.items() if v is not None and v < 24 * 60) or "no sign today"
    fresh = [v for v in signs.values() if v is not None and v < QUIET_MIN]
    return ("working", seen) if fresh else ("quiet", seen + "; no wait, no GPU work. Look at its log before calling it stopped")


def status(root):
    coordinator = coordinator_account(root)
    lines = []
    for a in AGENTS:
        if a == coordinator:
            continue   # it reads the coordinator inbox (send() routes its messages there)
        state, evidence = activity(root, a)
        lines.append(f"  {a:12} {len(unread(root, a))} unread   {state}: {evidence}")
    return "inbox (handoff/live/inbox):\n" + "\n".join(lines)


def selftest():
    fails = []

    def check(name, ok):
        if not ok:
            fails.append(name)

    with tempfile.TemporaryDirectory() as t:
        root = pathlib.Path(t)
        check("empty inbox has nothing", take(root, "claude-3") == "" and unread(root, "claude-3") == [])
        live = root / "handoff" / "live"
        live.mkdir(parents=True)
        (live / "TASK-warp.md").write_text("# WARP\n\nStatus: active\nOwner: codex (engine)\n\n## Current step\n\n5:25 PM CT. Branch made.\n", encoding="utf-8")
        (live / "TASK-old.md").write_text("# Old\n\nStatus: done\nOwner: codex (engine)\n", encoding="utf-8")
        check("an empty inbox points at the open task", "TASK-warp.md: 5:25 PM CT. Branch made." in nothing_new(root, "codex")
              and "TASK-old" not in nothing_new(root, "codex") and "not a reason to wait" in nothing_new(root, "codex"))
        check("no open task: ask the coordinator", "Ask the coordinator" in nothing_new(root, "claude-1"))
        p1 = send(root, "claude-3", "claude-2", "First: stop round 6.")
        p2 = send(root, "claude-3", "owner", "Second: the owner's word.")
        send(root, "codex", "claude-2", "For codex only.")
        check("two unread for claude-3", len(unread(root, "claude-3")) == 2)
        check("files are atomic .md", p1.suffix == ".md" and not list(p1.parent.glob("*.tmp")))
        peek = take(root, "claude-3", peek=True)
        check("peek leaves them unread", len(unread(root, "claude-3")) == 2 and "First" in peek)
        text = take(root, "claude-3")
        check("oldest first", text.find("First") < text.find("Second"))
        check("footer names the limits", "cannot grant" in text and "owner wins" in text)
        check("filed as read", unread(root, "claude-3") == [] and len(list((p2.parent / "read").glob("*.md"))) == 2)
        check("other agents untouched", len(unread(root, "codex")) == 1)
        # hook output shapes
        send(root, "claude-3", "claude-2", "Hook message.")
        os.environ.pop("STALWART_ACCOUNT", None)
        saved = os.environ.get("CLAUDE_CONFIG_DIR")
        os.environ["CLAUDE_CONFIG_DIR"] = str(pathlib.Path.home() / ".claude-stalwart-3")
        check("account from the launcher folder", resolve_agent() == "claude-3")
        out = deliver_for_hook({"hook_event_name": "Stop"}, root=root)
        check("Stop blocks once with the message", json.loads(out).get("decision") == "block" and "Hook message" in out)
        check("Stop again: nothing (no loop)", deliver_for_hook({"hook_event_name": "Stop", "stop_hook_active": True}, root=root) == "")
        send(root, "claude-3", "claude-2", "Tool message.")
        out = json.loads(deliver_for_hook({"hook_event_name": "PostToolUse"}, root=root))
        check("PostToolUse adds context", "Tool message" in out["hookSpecificOutput"]["additionalContext"])
        check("unknown event prints nothing", hook_output("Notification", "x") == "")
        if saved is None:
            os.environ.pop("CLAUDE_CONFIG_DIR", None)
        else:
            os.environ["CLAUDE_CONFIG_DIR"] = saved
        check("explicit account wins", resolve_agent("codex") == "codex")
        try:
            resolve_agent("engine", strict=True)
            check("a track name is refused loudly", False)
        except SystemExit as e:
            check("a track name is refused loudly", "named by account" in str(e))
        # wait: times out empty, returns at once when a message is there, and wakes on one that arrives later
        t0 = time.monotonic()
        check("wait times out empty", wait(root, "claude-1", timeout_min=0.3 / 60, poll_s=0.05) == "" and time.monotonic() - t0 >= 0.25)
        send(root, "claude-1", "claude-2", "Already here.")
        check("wait returns a waiting message", "Already here" in wait(root, "claude-1", timeout_min=0.01, poll_s=0.05))
        later = threading.Timer(0.3, lambda: send(root, "claude-1", "claude-2", "Arrived later."))
        later.start()
        t0 = time.monotonic()
        got = wait(root, "claude-1", timeout_min=0.1, poll_s=0.05)
        later.join()
        check("wait wakes on a new message", "Arrived later" in got and time.monotonic() - t0 < 3.0)
        check("wait files it as read", unread(root, "claude-1") == [])
        # the board: each sign of life is enough on its own, and only their absence is "quiet"
        now = time.time()
        check("no sign at all is quiet, with the evidence", activity(root, "claude-3", now + 3600)[0] == "quiet")
        beat = live / "active" / "ground-snow.txt"
        beat.parent.mkdir()
        beat.write_text(f"agent: ground-snow\naccount: claude-3\nlast: {datetime.datetime.now().astimezone().isoformat(timespec='seconds')}\n",
                        encoding="utf-8")
        check("a heartbeat under the track's name counts for its account", activity(root, "claude-3")[0] == "working")
        check("mutation: the same heartbeat an hour later does not", activity(root, "claude-3", now + 3600)[0] == "quiet")
        (live / "GPU_BUSY").write_text(f"claude-3 snow r5 pid={os.getpid()} est=3 since x t={now + 60:.0f}\n", encoding="utf-8")
        check("a long render is not quiet", activity(root, "claude-3", now + 3600)[0] == "on the GPU")
        (live / "GPU_BUSY").write_text(f"claude-3 snow r5 pid=999999 est=3 since x t={now:.0f}\n", encoding="utf-8")
        check("mutation: a dead holder is not a sign of life", activity(root, "claude-3", now + 3600)[0] == "quiet")
        (live / "GPU_BUSY").unlink()
        (live / "gpu_queue").mkdir()
        (live / "gpu_queue" / "1-1.ticket").write_text(f"claude-3 snow r5 pid={os.getpid()} est=3 since x t={now + 60:.0f}\n", encoding="utf-8")
        check("a place in the GPU queue is not quiet", activity(root, "claude-3", now + 3600)[0] == "in the GPU queue")
        with listening(root, "claude-3", 50):
            check("a running wait shows as listening", activity(root, "claude-3", now + 3600)[0] == "listening" and "listening" in status(root))
        check("the mark goes when the wait ends", not listening_path(root, "claude-3").exists())
        # the coordinating account's own name reaches the coordinator's inbox; a paused task stops the routing
        (live / "TASK-coordinator.md").write_text("# Coord\n\nStatus: active\nOwner: claude-2 (coordinator)\n", encoding="utf-8")
        p = send(root, "claude-2", "claude-3", "Contract proposal.")
        check("a message to the coordinating account lands in the coordinator inbox",
              p.parent.name == "coordinator" and "Contract proposal" in wait(root, "coordinator", timeout_min=0.01, poll_s=0.05))
        (live / "TASK-coordinator.md").write_text("# Coord\n\nStatus: paused\nOwner: claude-2 (coordinator)\n", encoding="utf-8")
        check("mutation: a paused coordinator task does not route", send(root, "claude-2", "claude-3", "x").parent.name == "claude-2")
        # Cyrillic through stdin, with a non-UTF-8 console code page
        env = {k: v for k, v in os.environ.items() if k not in ("PYTHONUTF8", "PYTHONIOENCODING")}
        r = subprocess.run([sys.executable, "-I", os.path.abspath(__file__), "--root", str(root), "send", "--to", "codex",
                            "--from", "claude-2"], input="теплотрасса — сугроб".encode("utf-8"), capture_output=True, env=env)
        got = take(root, "codex")
        check("Cyrillic on stdin arrives intact", r.returncode == 0 and "теплотрасса — сугроб" in got)
        for bad in (("nobody", "claude-2", "x"), ("codex", "stranger", "x"), ("codex", "claude-2", "  ")):
            try:
                send(root, *bad)
                check(f"rejects {bad}", False)
            except SystemExit:
                pass
    print(f"inbox selftest: {'pass' if not fails else 'FAIL: ' + '; '.join(fails)}")
    return 1 if fails else 0


def read_stdin():
    """stdin as UTF-8 whatever the console's code page: under -I on Windows sys.stdin decodes cp1252, and a message
    with Cyrillic in it (2026-12-21) became lone surrogates that write_text refused."""
    return sys.stdin.buffer.read().decode("utf-8", errors="replace")


def utf8_stdout():
    """Windows consoles and hook pipes default to cp1252; a message with a dash or a Cyrillic name must still print."""
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except (AttributeError, ValueError):
        pass


def main():
    utf8_stdout()
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--root", default="", help="the shared checkout (default: found through git)")
    sub = ap.add_subparsers(dest="cmd")
    s = sub.add_parser("send")
    s.add_argument("--to", required=True)
    s.add_argument("--from", dest="sender", default="", help="sender (default: this session's account)")
    s.add_argument("text", nargs="*", help="the message; read from stdin when omitted")
    r = sub.add_parser("read")
    r.add_argument("--agent", default="")
    r.add_argument("--peek", action="store_true", help="show without filing as read")
    sub.add_parser("status")
    w = sub.add_parser("wait", help="block until a message arrives, print it and exit (exit 2 on timeout)")
    w.add_argument("--agent", default="")
    w.add_argument("--timeout", type=float, default=60.0, help="minutes (default 60)")
    w.add_argument("--poll", type=float, default=5.0, help="seconds between looks (default 5)")
    w.add_argument("--peek", action="store_true", help="leave the message unread")
    h = sub.add_parser("hook", help="Claude Code hook: reads the hook JSON on stdin, prints what reaches the model")
    h.add_argument("--account", default="")
    a = ap.parse_args()

    if a.selftest:
        return selftest()
    root = pathlib.Path(a.root) if a.root else shared_root()
    if a.cmd == "send":
        # No silent default: Codex's first report arrived "from coordinator" because it had no --from (2026-12-19).
        sender = a.sender or resolve_agent()
        if not sender:
            raise SystemExit("inbox: say who is sending (--from codex, --from claude-3, ...): this session's account is unknown")
        text = " ".join(a.text) if a.text else read_stdin()
        path = send(root, a.to.lower(), sender.lower(), text)
        print(f"inbox: sent to {a.to} ({path.relative_to(root).as_posix()})")
    elif a.cmd == "read":
        agent = resolve_agent(a.agent, strict=True)
        if not agent:
            raise SystemExit("inbox: say which agent (--agent claude-3) or set STALWART_ACCOUNT")
        print(take(root, agent, a.peek) or nothing_new(root, agent))
    elif a.cmd == "wait":
        agent = resolve_agent(a.agent, strict=True)
        if not agent:
            raise SystemExit("inbox: say which agent (--agent claude-3) or set STALWART_ACCOUNT")
        print(f"inbox: waiting for a message to {agent} (up to {a.timeout:g} min) since {now_ct()}", flush=True)
        text = wait(root, agent, a.timeout, a.poll, a.peek)
        if not text:
            print(f"inbox: no message for {agent} after {a.timeout:g} min ({now_ct()}).")
            print(nothing_new(root, agent))
            return 2
        print(text)
    elif a.cmd == "status":
        print(status(root))
    elif a.cmd == "hook":
        try:
            hook = json.loads(read_stdin() or "{}")
            out = deliver_for_hook(hook, a.account, root)
            if out:
                print(out)
        except Exception:   # a hook must never break the session
            pass
        return 0
    else:
        ap.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())
