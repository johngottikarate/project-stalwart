"""Check handover mode output and write boundaries in a disposable Git repo.

Run from the repo root: python -I tools/handoff/check_modes.py
"""

import datetime
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile


HERE = pathlib.Path(__file__).resolve().parent
STATE = "handoff/live/STATE.md"
HEARTBEAT = "handoff/live/active/auditor.txt"
AUDITOR = ["--agent", "auditor", "--track", "audit", "--account", "codex"]
LATEST = "refs/checkpoints/latest"


def run(root, *args):
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(("GIT_", "STALWART_"))}
    env.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
    result = subprocess.run(args, cwd=root, env=env, check=True, capture_output=True,
                            encoding="utf-8", errors="replace")
    return result.stdout


def invoke(root, script, *args):
    command = (f"tools/handoff/{script}.py", *args)
    print("> python -I " + " ".join(command))
    return run(root, sys.executable, "-I", *command)


def file_state(root):
    return {p.relative_to(root).as_posix(): (p.stat().st_mtime_ns, hashlib.sha256(p.read_bytes()).hexdigest())
            for p in root.rglob("*") if p.is_file()}


def refs(root):
    return run(root, "git", "for-each-ref", "--format=%(refname) %(objectname)")


def changed(before, after):
    return {path for path in before.keys() | after.keys() if before.get(path) != after.get(path)}


def heartbeat_fields(root):
    fields = dict(line.split(": ", 1) for line in (root / HEARTBEAT).read_text(encoding="utf-8").splitlines())
    assert set(fields) == {"agent", "account", "track", "last", "pid"}, fields
    assert (fields["agent"], fields["account"], fields["track"]) == ("auditor", "codex", "audit"), fields
    assert datetime.datetime.fromisoformat(fields["last"]).tzinfo is not None, fields
    assert int(fields["pid"]) > 0, fields


def fixture(root):
    tools = root / "tools" / "handoff"
    tools.mkdir(parents=True)
    for script in ("resume.py", "checkpoint.py"):
        shutil.copyfile(HERE / script, tools / script)
    live = root / "handoff" / "live"
    live.mkdir(parents=True)
    (root / ".gitignore").write_text("handoff/live/\n__pycache__/\n", encoding="utf-8")
    (live / "TASK-demo.md").write_text("# Test task\n\nStatus: active\n\n## Next command\nContinue demo.\n",
                                      encoding="utf-8")
    (root / "docs").mkdir()
    (root / "docs/tracks.json").write_text(json.dumps({
        "tracks": {"demo": {"paths": ["fixture.txt"], "report": "docs/demo.md"}},
    }), encoding="utf-8")
    (root / "docs/demo.md").write_text("## Restart point\nResume fixture here.\n", encoding="utf-8")
    (root / "fixture.txt").write_text("base\n", encoding="utf-8")
    run(root, "git", "init", "-q")
    run(root, "git", "add", ".")
    run(root, "git", "-c", "user.name=Mode Check", "-c", "user.email=check@example.invalid",
        "commit", "-qm", "Fixture")
    run(root, "git", "config", "user.name", "Mode Check")
    run(root, "git", "config", "user.email", "check@example.invalid")
    (root / "fixture.txt").write_text("dirty fixture\n", encoding="utf-8")


def main():
    with tempfile.TemporaryDirectory(prefix="stalwart-handoff-") as directory:
        root = pathlib.Path(directory)
        fixture(root)

        before, before_refs = file_state(root), refs(root)
        invoke(root, "checkpoint", "--heartbeat-only", *AUDITOR)
        delta = changed(before, file_state(root))
        assert delta == {HEARTBEAT} and refs(root) == before_refs, delta
        heartbeat_fields(root)
        print("  PASS: only auditor.txt created, all five fields present, Git refs unchanged")

        # Check live output both with no saved state and with a stale saved state.
        for stale_state in (False, True):
            if stale_state:
                (root / STATE).write_text("STALE STATE SENTINEL\n", encoding="utf-8")
            before, before_refs = file_state(root), refs(root)
            output = invoke(root, "resume", "--read-only")
            for snippet in ("ACTIVE  auditor on codex", "===== handoff/live/TASK-demo.md =====",
                            "## Uncommitted changes by track", "fixture.txt",
                            "## Restart points of the tracks with changes", "Resume fixture here.",
                            "**Checkpoint:** none"):
                assert snippet in output, (snippet, output)
            assert "STALE STATE SENTINEL" not in output, output
            delta = changed(before, file_state(root))
            assert not delta and refs(root) == before_refs, delta
            state_case = "stale STATE.md" if stale_state else "no STATE.md"
            print(f"  PASS ({state_case}): live report complete, zero file/ref changes")

        output = invoke(root, "resume")
        saved = (root / STATE).read_text(encoding="utf-8")
        assert "===== handoff/live/STATE.md =====" in output and saved in output, output
        assert "by `resume`" in saved and "STALE STATE SENTINEL" not in saved, saved
        after_resume_refs = refs(root)
        assert LATEST in after_resume_refs and "refs/checkpoints/auto/" in after_resume_refs, after_resume_refs
        print("  PASS: default resume rewrote STATE.md and created checkpoint refs")

        # Force fresh content so default checkpoint has to update the latest ref.
        (root / "fixture.txt").write_text("second fixture edit\n", encoding="utf-8")
        (root / HEARTBEAT).write_text("old heartbeat\n", encoding="utf-8")
        output = invoke(root, "checkpoint", *AUDITOR)
        assert output.startswith("checkpoint:"), output
        assert refs(root) != after_resume_refs, refs(root)
        assert "by `auditor`" in (root / STATE).read_text(encoding="utf-8")
        heartbeat_fields(root)
        print("  PASS: default checkpoint refreshed the heartbeat and STATE.md and updated checkpoint refs")

        (root / HEARTBEAT).write_text("old heartbeat again\n", encoding="utf-8")
        before, before_refs = file_state(root), refs(root)
        invoke(root, "checkpoint", "--heartbeat-only", *AUDITOR)
        delta = changed(before, file_state(root))
        assert delta == {HEARTBEAT} and refs(root) == before_refs, delta
        heartbeat_fields(root)
        print("  PASS: heartbeat-only updated an existing heartbeat and preserved STATE.md and Git refs")

        before, before_refs = file_state(root), refs(root)
        output = invoke(root, "resume", "--read-only")
        latest = run(root, "git", "rev-parse", LATEST).strip()
        assert f"**Checkpoint:** `{LATEST}` = `{latest[:10]}`" in output, output
        delta = changed(before, file_state(root))
        assert not delta and refs(root) == before_refs, delta
        print("  PASS: read-only reported the existing checkpoint without refreshing it")


if __name__ == "__main__":
    main()
