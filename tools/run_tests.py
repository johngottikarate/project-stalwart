"""run_tests.py - run every registered test tool (tools/tests.cfg) from a build folder.

    python -I tools/run_tests.py build-resume            all tests with ci = 1
    python -I tools/run_tests.py build-resume --all      also the local-only ones (ci = 0)
    python -I tools/run_tests.py build-resume aotest     just the named tests

Exit code 0 only if every selected test exists, exits with 0 and finishes within its timeout.
Standard library only. The same script runs locally and on GitHub's Windows runner.
"""
import argparse
import configparser
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
REGISTRY = ROOT / "tools" / "tests.cfg"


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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build_dir")
    ap.add_argument("names", nargs="*", help="run only these tests")
    ap.add_argument("--all", action="store_true", help="include tests marked ci = 0")
    a = ap.parse_args()

    build = (ROOT / a.build_dir).resolve() if not pathlib.Path(a.build_dir).is_absolute() else pathlib.Path(a.build_dir)
    tests = load_registry()
    unknown = [n for n in a.names if n not in tests]
    if unknown:
        print(f"run_tests: not in tools/tests.cfg: {', '.join(unknown)}")
        return 2
    selected = a.names or [n for n, t in tests.items() if t["ci"] or a.all]

    failures = []
    for name in selected:
        t = tests[name]
        exe = build / f"{name}.exe"
        if not exe.exists():
            failures.append(name)
            print(f"FAIL  {name}: {exe} not built")
            continue
        t0 = time.monotonic()
        try:
            r = subprocess.run([str(exe), *t["args"]], cwd=build, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, errors="replace", timeout=t["timeout"])
            code, out = r.returncode, r.stdout.strip()
        except subprocess.TimeoutExpired:
            code, out = None, f"timed out after {t['timeout']} s"
        dt = time.monotonic() - t0
        last = out.splitlines()[-1] if out else ""
        if code == 0:
            print(f"ok    {name} ({dt:.1f} s): {last}")
        else:
            failures.append(name)
            print(f"FAIL  {name} (exit {code}, {dt:.1f} s)")
            for line in out.splitlines()[-40:]:
                print(f"      {line}")
    print(f"run_tests: {len(selected) - len(failures)}/{len(selected)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
