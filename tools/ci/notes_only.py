"""notes_only.py - tells CI whether a pull request changes nothing but notes, so build-test can skip the build.

    python -I tools/ci/notes_only.py             judge HEAD, GitHub's merge of a pull request into main
    python -I tools/ci/notes_only.py --selftest

Prints `notes_only=true` or `notes_only=false` (the form GITHUB_OUTPUT takes). Notes are the Markdown files under docs/
and handoff/ and the four at the top of the repository: no build step, shader or test tool reads them. Everything else
gets the full check, and so does every case this script cannot judge: no merge commit, a git error, an empty change.
Standard library only.
"""

import argparse
import pathlib
import subprocess
import sys
import tempfile

TOP_NOTES = {"AGENTS.md", "CLAUDE.md", "HANDOFF.md", "README.md"}
NOTE_DIRS = ("docs/", "handoff/")


def is_note(path):
    return path in TOP_NOTES or (path.startswith(NOTE_DIRS) and path.endswith(".md"))


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True).stdout.decode("utf-8")


def judge(root, head="HEAD"):
    """(notes only?, reason). The whole pull request is the difference between the merge and its first parent, main."""
    try:
        parents = git(root, "rev-list", "--parents", "-n", "1", head).split()[1:]
        if len(parents) != 2:
            return False, f"{head} has {len(parents)} parents, not the 2 of a pull request's merge"
        # --no-renames: a source file renamed to a note counts under both names
        paths = [p for p in git(root, "diff", "--name-only", "--no-renames", "-z", parents[0], head).split("\0") if p]
    except (subprocess.CalledProcessError, OSError, UnicodeDecodeError) as e:
        return False, f"git could not tell: {e}"
    if not paths:
        return False, "no changed files"
    other = [p for p in paths if not is_note(p)]
    return (False, f"{len(other)} of {len(paths)} files are not notes, first {other[0]!a}") if other else (
        True, f"all {len(paths)} changed files are notes")


def selftest():
    failures = 0

    def check(name, got, want):
        nonlocal failures
        ok = got[0] == want
        print(f"  {'ok  ' if ok else 'FAIL'} {name}: {got[1]}")
        failures += 0 if ok else 1

    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        base = {"src/a.cpp": "int a;\n" * 20, "docs/TEAM.md": "log\n", "docs/tracks.json": "{}\n", "HANDOFF.md": "state\n",
                "data/scene.cfg": "[a]\n", ".github/workflows/ci.yml": "name: ci\n", "assets/CREDITS.md": "credits\n"}

        def write(files):
            for path, text in files.items():
                f = root / path
                if text is None:
                    f.unlink()
                    continue
                f.parent.mkdir(parents=True, exist_ok=True)
                f.write_text(text, encoding="utf-8", newline="\n")

        def commit(message):
            git(root, "add", "-A")
            git(root, "-c", "user.name=selftest", "-c", "user.email=selftest@invalid", "-c", "commit.gpgsign=false",
                "commit", "-q", "--allow-empty", "-m", message)

        git(root, "init", "-q", "-b", "main")
        git(root, "config", "core.autocrlf", "false")
        write(base)
        commit("base")

        def merged(*commits, main_moves=None):
            """The merge GitHub would make of a branch with these commits, main having moved on or not."""
            git(root, "checkout", "-q", "-B", "topic", "main")
            for i, files in enumerate(commits):
                write(files)
                commit(f"topic {i}")
            git(root, "checkout", "-q", "--detach", "main")
            if main_moves:
                write(main_moves)
                commit("main moves")
            git(root, "-c", "user.name=selftest", "-c", "user.email=selftest@invalid", "-c", "commit.gpgsign=false",
                "merge", "-q", "--no-ff", "-m", "merge", "topic")
            return judge(root)

        check("notes only", merged({"docs/TEAM.md": "log 2\n", "HANDOFF.md": "state 2\n", "handoff/live/TASK-x.md": "x\n"}), True)
        check("notes, while main got code", merged({"HANDOFF.md": "s\n"}, main_moves={"src/a.cpp": "int b;\n"}), True)
        check("a note deleted", merged({"docs/TEAM.md": None}), True)
        check("notes and code", merged({"docs/TEAM.md": "log 2\n", "src/a.cpp": "int b;\n"}), False)
        check("code first, a note last", merged({"src/a.cpp": "int b;\n"}, {"docs/TEAM.md": "log 2\n"}), False)
        check("code deleted", merged({"src/a.cpp": None}), False)
        check("code renamed to a note", merged({"src/a.cpp": None, "docs/a.md": base["src/a.cpp"]}), False)
        check("scene settings", merged({"data/scene.cfg": "[b]\n"}), False)
        check("the track list in docs", merged({"docs/tracks.json": "[]\n"}), False)
        check("the check itself", merged({".github/workflows/ci.yml": "name: x\n"}), False)
        check("Markdown among the assets", merged({"assets/CREDITS.md": "c\n"}), False)
        check("a name with odd letters", merged({"src/\u0436 b.cpp": "int c;\n"}), False)
        check("nothing changed", merged({}), False)
        git(root, "checkout", "-q", "topic")
        check("not a merge", judge(root), False)
        check("no such commit", judge(root, "nowhere"), False)
    print(f"notes_only selftest: {failures} failed")
    return 1 if failures else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--selftest", action="store_true")
    if ap.parse_args().selftest:
        return selftest()
    yes, reason = judge(pathlib.Path(__file__).resolve().parents[2])
    print(f"notes_only: {reason}", file=sys.stderr)
    print(f"notes_only={'true' if yes else 'false'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
