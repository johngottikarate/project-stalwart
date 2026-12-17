"""check_pr.py - the pull-request rules of docs/WORKFLOW.md, checked mechanically.

    python -I tools/ci/check_pr.py --title "[interior] Model the kitchen"          committed work vs origin/main
    python -I tools/ci/check_pr.py --track street --head WORKTREE                   uncommitted work, before committing
    python -I tools/ci/check_pr.py --title "..." --base origin/main --head HEAD     what CI runs

Checks:
  1. track    the title starts with [track] naming a track in docs/tracks.json (or --track is given)
  2. owner    every changed file, and every changed section of a sectioned INI file, belongs to that track
              or to the shared list (coordinator may change anything)
  3. report   a change outside the shared files updates the track's report (coordinator: HANDOFF.md), and a
              track report answers the three ingenuity questions under '## Ingenuity' (docs/WORKFLOW.md)
  4. tests    every tools/<name>.cpp has a [test.<name>] section in tools/tests.cfg, and vice versa
  5. credit   every commit names who wrote it: a Co-Authored-By:, AI-Agent: or Human-Only: trailer
  6. size     no added file over the size limit (assets and captures stay out of git)
Exit code 0 when all pass. Standard library only.
"""
import argparse
import configparser
import fnmatch
import json
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
TRACKS_FILE = "docs/tracks.json"
TESTS_FILE = "tools/tests.cfg"
MAX_FILE_BYTES = 2 * 1024 * 1024
CREDIT_TRAILERS = ("co-authored-by:", "ai-agent:", "human-only:")
SECTION_RE = re.compile(r"^\s*\[([^\]]+)\]")


def git(*args, check=True):
    r = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if check and r.returncode != 0:
        raise SystemExit(f"check_pr: git {' '.join(args)} failed: {r.stderr.strip()}")
    return r.stdout


def read_at(rev, path):
    """File text at a revision ('WORKTREE' = on disk), or None if it does not exist there."""
    if rev == "WORKTREE":
        p = ROOT / path
        return p.read_text(encoding="utf-8", errors="replace") if p.is_file() else None
    r = subprocess.run(["git", "show", f"{rev}:{path}"], cwd=ROOT, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    return r.stdout if r.returncode == 0 else None


def ini_sections(text):
    """{section name: its raw lines}; text before the first header is section ''."""
    out, name = {"": []}, ""
    for line in (text or "").splitlines():
        m = SECTION_RE.match(line)
        if m:
            name = m.group(1).strip()
            out.setdefault(name, [])
        out[name].append(line.rstrip())
    # Blank lines and comments just above a header introduce that header's section, so they do not
    # count as part of the section before it (appending a commented section must not "change" its neighbour).
    for body in out.values():
        while body and (not body[-1].strip() or body[-1].lstrip().startswith((";", "#"))):
            body.pop()
    return out


def changed_sections(base_text, head_text):
    a, b = ini_sections(base_text), ini_sections(head_text)
    return sorted(s for s in set(a) | set(b) if a.get(s) != b.get(s))


INGENUITY_QUESTIONS = ("reuse", "shortcut", "how did they")


def ingenuity_gaps(report_text):
    """The ingenuity questions a track report leaves unanswered under its '## Ingenuity' heading.

    Each question needs a non-empty line that names it: what data others can reuse, which shortcut was
    avoided or taken and why, and what would make someone ask "how did they do that"."""
    m = re.search(r"(?ms)^##\s+Ingenuity\b[^\n]*\n(.*?)(?=^##\s|\Z)", report_text)
    if not m:
        return list(INGENUITY_QUESTIONS)
    body = [ln.lower() for ln in m.group(1).splitlines() if ln.strip()]
    return [q for q in INGENUITY_QUESTIONS if not any(q in ln and len(ln.split()) >= 6 for ln in body)]


def matches(path, patterns):
    return any(fnmatch.fnmatchcase(path, p) for p in patterns)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--title", default="", help="pull request title, starting with [track]")
    ap.add_argument("--track", default="", help="track name instead of a title")
    ap.add_argument("--base", default="origin/main")
    ap.add_argument("--head", default="HEAD", help="a revision, or WORKTREE for uncommitted work")
    a = ap.parse_args()

    spec = json.loads((ROOT / TRACKS_FILE).read_text(encoding="utf-8"))
    tracks, shared = spec["tracks"], spec["shared"]["paths"]
    sectioned = sorted({f for t in tracks.values() for f in t.get("sections", {}) if f != "*"})
    problems = []

    # 1. track
    track = a.track
    if not track:
        m = re.match(r"^\s*\[([A-Za-z0-9_-]+)\]", a.title)
        track = m.group(1).lower() if m else ""
    if track not in tracks:
        problems.append(f"track: start the PR title with one of [{'], ['.join(tracks)}] (got {a.title or track!r})")
        track = None

    # Changed files
    worktree = a.head == "WORKTREE"
    merge_base = git("merge-base", a.base, "HEAD" if worktree else a.head).strip()
    if worktree:
        files = git("diff", "--name-only", "--no-renames", merge_base).split()
        files += git("ls-files", "--others", "--exclude-standard").split()
    else:
        files = git("diff", "--name-only", "--no-renames", merge_base, a.head).split()
    files = sorted(set(files))
    head_rev = "WORKTREE" if worktree else a.head

    # 2. owner, 3. report
    if track:
        t = tracks[track]
        outside = []
        substantive = False
        for f in files:
            if matches(f, shared):
                continue
            substantive = True
            if f in sectioned:
                own = [pats for key, pats in t.get("sections", {}).items() if fnmatch.fnmatchcase(f, key)]
                own = [p for pats in own for p in pats]
                for s in changed_sections(read_at(merge_base, f), read_at(head_rev, f)):
                    if not matches(s, own):
                        outside.append(f"{f} [{s or 'preamble'}]")
            elif not matches(f, t.get("paths", [])):
                outside.append(f)
        for o in outside:
            owners = [n for n, tt in tracks.items() if n != "coordinator" and matches(o.split(" [")[0], tt.get("paths", []))]
            hint = f" (owned by {', '.join(owners)})" if owners else ""
            problems.append(f"owner: '{track}' does not own {o}{hint}; split the PR or ask the coordinator")
        if substantive and t.get("report") and t["report"] not in files:
            problems.append(f"report: update {t['report']} (what changed, verification, restart point)")
        elif substantive and t.get("report", "").startswith("docs/agent-reports/"):
            missing = ingenuity_gaps(read_at(head_rev, t["report"]) or "")
            if missing:
                problems.append(f"report: {t['report']} needs a '## Ingenuity' section answering {missing} (docs/WORKFLOW.md)")

    # 4. tests
    reg = configparser.ConfigParser(inline_comment_prefixes=(";",), comment_prefixes=(";", "#"))
    reg.read_string(read_at(head_rev, TESTS_FILE) or "")
    registered = {s[len("test."):] for s in reg.sections() if s.startswith("test.")}
    if worktree:
        tools = {p.stem for p in (ROOT / "tools").glob("*.cpp")}
    else:
        tools = {pathlib.PurePosixPath(p).stem for p in git("ls-tree", "--name-only", a.head, "tools/").split()
                 if p.endswith(".cpp")}
    for name in sorted(tools - registered):
        problems.append(f"tests: tools/{name}.cpp has no [test.{name}] section in {TESTS_FILE}")
    for name in sorted(registered - tools):
        problems.append(f"tests: [test.{name}] in {TESTS_FILE} has no tools/{name}.cpp")

    # 5. credit
    if not worktree:
        log = git("log", "--no-merges", "--format=%h%x00%B%x1e", f"{merge_base}..{a.head}")
        for entry in filter(None, (e.strip() for e in log.split("\x1e"))):
            sha, _, body = entry.partition("\x00")
            if not any(line.strip().lower().startswith(CREDIT_TRAILERS) for line in body.splitlines()):
                problems.append(f"credit: commit {sha} needs a Co-Authored-By:, AI-Agent: or Human-Only: trailer")

    # 6. size
    for f in files:
        p = ROOT / f
        size = p.stat().st_size if worktree and p.is_file() else None
        if not worktree:
            out = git("cat-file", "-s", f"{a.head}:{f}", check=False).strip()
            size = int(out) if out.isdigit() else None
        if size and size > MAX_FILE_BYTES:
            problems.append(f"size: {f} is {size / 1048576:.1f} MB; keep assets and captures out of git")

    print(f"check_pr: track {track or '?'}, {len(files)} changed file(s) since {merge_base[:9]}")
    for p in problems:
        print(f"  FAIL {p}")
    print("check_pr: OK" if not problems else f"check_pr: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
