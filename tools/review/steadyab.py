"""steadyab.py - GPU cost of one build or setting against another, at full clocks, with the noise measured.

    python -I tools/gpu_lock.py run --who "<account> <track> <what>" --estimate 3 -- \
        python -I tools/review/steadyab.py --views street_entry,shot0_t6 --rounds 3 --out review/x/ab.json \
            base=build-a/stalwart.exe@--msaa@1 new=build-a/stalwart.exe@--msaa@4

A variant is NAME=EXE[@ARG@ARG...]. Every round starts each variant once and times all views from that one startup
(stalwart.exe --batch, --steady), with the order reversed every other round, so slow drift cancels.
For every view it prints each variant's median, the difference to the first variant, and the noise: the largest spread
seen for the same variant, between rounds or between the blocks of one run. A difference inside the noise is printed as
"within noise", never as a pass or a cost. --budget X exits 1 unless every difference plus its noise is <= X ms, or
2 when only the noise is too large to tell. Standard library only. Hold the GPU through tools/gpu_lock.py.
"""
import argparse
import json
import pathlib
import re
import statistics
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from swreview import parse_log  # noqa: E402

SPREAD = re.compile(r"steady timing: median of \d+ blocks, spread ([\d.]+) ms")


def parse_batch(text, names):
    """Per capture of a --batch log, in order: (pass GPU ms, block spread)."""
    out, block = {}, []
    names = list(names)
    for line in text.splitlines():
        block.append(line)
        m = SPREAD.search(line)
        if m:
            passes = {k: v["gpu"] for k, v in parse_log("\n".join(block))["passes"].items()}
            out[names[len(out)]] = (passes, float(m.group(1)))
            block = []
    if len(out) != len(names):
        raise SystemExit(f"steadyab: {len(out)} of {len(names)} views timed; see stalwart.log")
    return out


def view_line(view, time):
    m = re.fullmatch(r"shot(\d+)(?:_t([\d.]+))?", view)
    return f"--shot {m.group(1)} --time {m.group(2) or time}" if m else f"--view {view} --time {time}"


def run(exe, args, views, a, tmp):
    batch = tmp / "batch.txt"
    batch.write_text("".join(f'{view_line(v, a.time)} --steady {a.steady:g} --out "{(tmp / (v + ".png")).as_posix()}"\n'
                             for v in views), encoding="utf-8")
    cmd = [str(exe), "--batch", str(batch), "--width", str(a.width), "--height", str(a.height), *args]
    r = subprocess.run(cmd, cwd=exe.parent, capture_output=True, text=True, timeout=120 + 20 * len(views))
    log = (exe.parent / "stalwart.log").read_text(encoding="utf-8", errors="replace")
    if r.returncode:
        raise SystemExit(f"steadyab: {' '.join(cmd)} failed ({r.returncode})\n{log[-1500:]}")
    return parse_batch(log, views)


def judge(samples, base, name):
    """(median, difference to base, noise) of one view; samples[variant] = [(total, spread), ...] per round."""
    med = {n: statistics.median(t for t, _ in samples[n]) for n in (base, name)}
    noise = max(max(max(t for t, _ in samples[n]) - min(t for t, _ in samples[n]), max(s for _, s in samples[n]))
                for n in (base, name))
    return med[name], med[name] - med[base], noise


def selftest():
    s = {"a": [(2.00, 0.02), (2.03, 0.01)], "b": [(2.50, 0.02), (2.52, 0.03)], "c": [(2.02, 0.9), (2.04, 0.01)]}
    med, diff, noise = judge(s, "a", "b")
    ok = abs(diff - 0.495) < 1e-9 and abs(noise - 0.03) < 1e-9
    ok = ok and judge(s, "a", "c")[2] == 0.9   # one restless run makes the comparison noise, however close the medians
    log = "".join(f"[ 1.0]   scene        CPU 0.1  GPU {g}\n[ 1.0]   passes total CPU 0.1  GPU {g}\n"
                  f"[ 1.0] steady timing: median of 5 blocks, spread 0.0{i} ms\n" for i, g in ((1, 2.0), (2, 3.5)))
    log = log.replace("[ 1.0]   scene", "[ 1.0] Render pass averages in ms (9 sampled frames, CPU command recording)\n[ 1.0]   scene")
    got = parse_batch(log, ["x", "y"])
    ok = ok and got["x"][0]["passes total"] == 2.0 and got["y"] == ({"scene": 3.5, "passes total": 3.5}, 0.02)
    ok = ok and view_line("shot1_t5.5", 10.5) == "--shot 1 --time 5.5" and view_line("street_entry", 10.5) == "--view street_entry --time 10.5"
    print("steadyab selftest:", "pass" if ok else "FAIL")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("variants", nargs="*", help="NAME=EXE[@ARG...]; the first is the base")
    ap.add_argument("--views")
    ap.add_argument("--time", type=float, default=10.5)
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--steady", type=float, default=1.5, help="measured seconds per view (after 1 s of warm-up)")
    ap.add_argument("--width", type=int, default=1600)
    ap.add_argument("--height", type=int, default=900)
    ap.add_argument("--budget", type=float)
    ap.add_argument("--out", type=pathlib.Path)
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if len(a.variants) < 2 or not a.views:
        ap.error("give --views and at least two variants")
    variants = {}
    for v in a.variants:
        name, _, rest = v.partition("=")
        exe, *args = rest.split("@")
        variants[name] = (pathlib.Path(exe).resolve(), args)
    views = [v for v in a.views.split(",") if v]
    samples = {v: {n: [] for n in variants} for v in views}
    passes = {v: {n: [] for n in variants} for v in views}
    with tempfile.TemporaryDirectory() as t:
        for r in range(a.rounds):
            for name in (list(variants) if r % 2 == 0 else reversed(variants)):
                exe, args = variants[name]
                for v, (p, spread) in run(exe, args, views, a, pathlib.Path(t)).items():
                    samples[v][name].append((p["passes total"], spread))
                    passes[v][name].append(p)
    base = next(iter(variants))
    worst, unsure = 0, False
    print(f"GPU ms at {a.width}x{a.height}, {a.rounds} rounds of {a.steady:g} s; base = {base}")
    for v in views:
        text = f"  {v:28} {base} {judge(samples[v], base, base)[0]:.3f}"
        for name in list(variants)[1:]:
            med, diff, noise = judge(samples[v], base, name)
            text += f"   {name} {med:.3f} ({diff:+.3f}, noise {noise:.3f}{', within noise' if abs(diff) <= noise else ''})"
            if a.budget is not None and diff + noise > a.budget:
                worst, unsure = (1, unsure) if diff - noise > a.budget else (worst, True)
        print(text)
    if a.out:
        a.out.parent.mkdir(parents=True, exist_ok=True)
        a.out.write_text(json.dumps({"width": a.width, "height": a.height, "steady": a.steady, "samples": samples,
                                     "passes": passes}, indent=1) + "\n", encoding="utf-8")
    if a.budget is None:
        return 0
    code = 1 if worst else 2 if unsure else 0
    print(f"budget {a.budget:+g} ms: " + ("met", "EXCEEDED", "cannot tell: the noise is larger than the margin")[code])
    return code


if __name__ == "__main__":
    sys.exit(main())
