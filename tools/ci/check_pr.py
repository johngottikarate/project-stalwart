"""check_pr.py - the pull-request rules of docs/WORKFLOW.md, checked mechanically.

    python -I tools/ci/check_pr.py --title "[interior] Model the kitchen"          committed work vs origin/main
    python -I tools/ci/check_pr.py --track street --head WORKTREE                   uncommitted work, before committing
    python -I tools/ci/check_pr.py --title "..." --base origin/main --head HEAD     what CI runs

Checks:
  1. track    the title starts with [track] naming a track in docs/tracks.json (or --track is given)
  2. owner    every changed file, and every changed section of a sectioned INI file, belongs to that track
              or to the shared list (coordinator may change anything)
  3. report   a change outside the shared files updates the track's report (coordinator: HANDOFF.md), and a
              track report answers the three ingenuity questions under '## Ingenuity' once each, with
              evidence: a `code` name, where the shortcut breaks, a number or test (docs/WORKFLOW.md)
  4. tests    every tools/<name>.cpp has a [test.<name>] section in tools/tests.cfg, and vice versa
  5. credit   every commit names who wrote it: a Co-Authored-By:, AI-Agent: or Human-Only: trailer;
             an AI commit should also name its account (Agent-Account: claude-1 | claude-2 | claude-3 | codex),
             reported as a warning for now
  6. size     no added file over the size limit (assets and captures stay out of git)
  7. sources  a visual track ('references': true in tracks.json) cites real-world research in its report:
              a References / Sources / Research heading and at least 3 distinct links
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
# The owner's AI accounts, by nickname only (the repo is public: never an email or a real account name).
ACCOUNTS = ("claude-1", "claude-2", "claude-3", "codex")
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
_LABEL = re.compile(r"^\s*(?:[-*]\s*)?\**\s*(reuse|shortcut|how did they)\b", re.I)
# Proof: a number with a unit or count noun ("0.06 s", "84/84", "255 checks", "3.7 %"), or a named file, tool or test in `code`.
_NUMBER = re.compile(r"\d[\d,.]*\s?(?:/\s?\d+|%|‰|×|ms|s|m|mm|cm|m²|m/s|fps|px|k|kb|mb|"
                     r"checks?|tests?|parts?|joints?|pieces?|contacts?|triangles?|vertices|faces?|frames?|lights?|"
                     r"seeks?|samples?|boxes|paths?|stones?|inlets?)(?![a-z])", re.I)
_CODE = re.compile(r"`[^`\s][^`]*`")
_BREAKS = re.compile(r"\b(?:break|breaks|broke|fail|fails|avoid|avoided|limit|limits|limited|instead of|"
                     r"only (?:works|holds|exact)|not (?:modelled|modeled|covered|handled))\b", re.I)
_NONE_YET = re.compile(r"\b(?:nothing(?: yet| here)?|not (?:yet )?(?:measured|tested|timed))\b", re.I)


def ingenuity_answers(report_text):
    """{question: [answer text, ...]} from the report's '## Ingenuity' section; None if there is no section.

    An answer starts at a line that begins with its label (optionally bulleted or bold) and runs until the
    next label or the end of the section, so an answer may wrap over several lines."""
    m = re.search(r"(?ms)^##\s+Ingenuity\b[^\n]*\n(.*?)(?=^##\s|\Z)", report_text)
    if not m:
        return None
    answers, current = {q: [] for q in INGENUITY_QUESTIONS}, None
    for line in m.group(1).splitlines():
        lm = _LABEL.match(line)
        if lm:
            current = lm.group(1).lower()
            answers[current].append(line[lm.end():])
        elif current and line.strip():
            answers[current][-1] += " " + line.strip()
    return answers


MIN_SOURCES = 3


def cited_sources(report_text):
    """Distinct real-world links a report cites, or 0 when it has no research heading at all (a '##' or '###'
    heading naming References, Sources or Research, e.g. '## 1. Research' or '### Armchair references').
    Links may sit in any section: tracks cite where each source changed the design."""
    if not re.search(r"(?mi)^#{2,3}\s+.*\b(references?|sources?|research)\b", report_text):
        return 0
    return len({u.rstrip(".,;:") for u in re.findall(r"https?://[^\s)>\]]+", report_text)})


def ingenuity_gaps(report_text):
    """What the '## Ingenuity' section of a track report still lacks, as short reasons (empty when it passes).

    Each question is answered exactly once, in at least 12 words; a later pass rewrites the answer rather than
    appending a second one. The answers must show their evidence (docs/WORKFLOW.md "How we build"):
      reuse         names the reusable data or interface as `code` (a file, type, tool or key)
      shortcut      says where the approach breaks, or which shortcut was avoided
      how did they  proves it with a number or a named `test`, or says plainly "nothing yet" and names a follow-up"""
    answers = ingenuity_answers(report_text)
    if answers is None:
        return ["no '## Ingenuity' section"]
    gaps = []
    for q in INGENUITY_QUESTIONS:
        texts = answers[q]
        if not texts:
            gaps.append(f"'{q}' is not answered")
            continue
        if len(texts) > 1:
            gaps.append(f"'{q}' is answered {len(texts)} times; merge them into one answer")
        text = " ".join(texts)
        if len(re.findall(r"\w+", text)) < 12:
            gaps.append(f"'{q}' needs at least 12 words")
        if q == "reuse" and not _CODE.search(text):
            gaps.append("'reuse' must name the reusable file, type, tool or key in `code`")
        if q == "shortcut" and not _BREAKS.search(text):
            gaps.append("'shortcut' must say where it breaks, or which shortcut was avoided")
        if q == "how did they" and not (_NUMBER.search(text) or _CODE.search(text)
                                        or (_NONE_YET.search(text) and "follow-up" in text.lower())):
            gaps.append("'how did they' needs proof (a number or a named `test`), or 'nothing yet' plus a follow-up")
    return gaps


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
    warnings = []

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
            report_text = read_at(head_rev, t["report"]) or ""
            for gap in ingenuity_gaps(report_text):
                problems.append(f"ingenuity: {t['report']}: {gap} (docs/WORKFLOW.md \"How we build\")")
            # 7. sources: visual work rests on cited real-world research (HANDOFF "References first")
            if t.get("references"):
                n = cited_sources(report_text)
                if n < MIN_SOURCES:
                    problems.append(f"sources: {t['report']} cites {n} real-world source(s) (a References, Sources or Research "
                                    f"heading and links); a visual track needs at least {MIN_SOURCES}, "
                                    "each with what it told you (HANDOFF \"References first\")")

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
            lines = [ln.strip() for ln in body.splitlines()]
            if any(ln.lower().startswith("human-only:") for ln in lines):
                continue
            acct = [ln.split(":", 1)[1].strip().split()[0].lower() for ln in lines
                    if ln.lower().startswith("agent-account:") and ln.split(":", 1)[1].strip()]
            if not acct:
                warnings.append(f"account: commit {sha} has no Agent-Account: trailer ({' | '.join(ACCOUNTS)})")
            elif acct[0] not in ACCOUNTS:
                warnings.append(f"account: commit {sha} names unknown account '{acct[0]}' ({' | '.join(ACCOUNTS)})")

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
    for w in warnings:
        print(f"  WARN {w}")
    for p in problems:
        print(f"  FAIL {p}")
    print("check_pr: OK" if not problems else f"check_pr: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
