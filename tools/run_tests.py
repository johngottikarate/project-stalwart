"""run_tests.py - run every registered test tool (tools/tests.cfg) from a build folder.

    python -I tools/run_tests.py build-resume            all tests with ci = 1
    python -I tools/run_tests.py build-resume --all      also the local-only ones (ci = 0)
    python -I tools/run_tests.py build-resume aotest     just the named tests
    python -I tools/run_tests.py build-resume --jobs 1   one after another (the default on machines under 16 threads)

Exit code 0 only if every selected test exists, exits with 0 and finishes within its timeout.
Tests are separate processes with their own temporary files, so up to three run side by side, slowest first; results
are printed in registry order. Standard library only. The same script runs locally and on GitHub's Windows runner.
"""
import argparse
import concurrent.futures
import configparser
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
REGISTRY = ROOT / "tools" / "tests.cfg"
SLOW_FIRST = ("streettest", "albedotest", "layoutcheck", "lighttest", "geomtest")   # 18 to 28 s each; the rest take under 7


def load_registry(path=REGISTRY):
    """Returns {name: {"args": [...], "timeout": int, "ci": bool, "why": str}} in file order."""
    cp = configparser.ConfigParser(inline_comment_prefixes=(";",), comment_prefixes=(";", "#"))
    cp.read(path, encoding="utf-8")
    tests = {}
    for section in cp.sections():
        if not section.startswith("test."):
            continue
        s = cp[section]
        tests[section[len("test."):]] = {
            "args": s.get("args", "").split(),
            "timeout": s.getint("timeout", 300),
            "ci": s.getboolean("ci", True),
            "why": s.get("why", ""),
        }
    return tests


def run_one(build, name, t):
    """Returns (passed, report text)."""
    exe = build / f"{name}.exe"
    if not exe.exists():
        return False, f"FAIL  {name}: {exe} not built"
    t0 = time.monotonic()
    try:
        r = subprocess.run([str(exe), *t["args"]], cwd=build, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, errors="replace", timeout=t["timeout"])
        code, out = r.returncode, r.stdout.strip()
    except subprocess.TimeoutExpired:
        code, out = None, f"timed out after {t['timeout']} s"
    dt = time.monotonic() - t0
    lines = out.splitlines()
    if code == 0:
        return True, f"ok    {name} ({dt:.1f} s): {lines[-1] if lines else ''}"
    return False, "\n".join([f"FAIL  {name} (exit {code}, {dt:.1f} s)", *(f"      {line}" for line in lines[-40:])])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build_dir")
    ap.add_argument("names", nargs="*", help="run only these tests")
    ap.add_argument("--all", action="store_true", help="include tests marked ci = 0")
    ap.add_argument("--jobs", type=int, default=3 if (os.cpu_count() or 1) >= 16 else 1, help="tests at a time")
    a = ap.parse_args()

    build = (ROOT / a.build_dir).resolve() if not pathlib.Path(a.build_dir).is_absolute() else pathlib.Path(a.build_dir)
    tests = load_registry()
    unknown = [n for n in a.names if n not in tests]
    if unknown:
        print(f"run_tests: not in tools/tests.cfg: {', '.join(unknown)}")
        return 2
    selected = a.names or [n for n, t in tests.items() if t["ci"] or a.all]

    failures = []
    with concurrent.futures.ThreadPoolExecutor(max(1, a.jobs)) as pool:
        order = sorted(selected, key=lambda n: SLOW_FIRST.index(n) if n in SLOW_FIRST else len(SLOW_FIRST)) \
            if a.jobs > 1 else selected
        running = {n: pool.submit(run_one, build, n, tests[n]) for n in order}
        for name in selected:
            passed, report = running[name].result()
            print(report, flush=True)
            if not passed:
                failures.append(name)
    print(f"run_tests: {len(selected) - len(failures)}/{len(selected)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
