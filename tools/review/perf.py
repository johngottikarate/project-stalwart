"""Per-pass CPU/GPU timing of Stalwart captures against a saved baseline (standard library only, python -I).

  python -I tools/review/perf.py [--build build-qa] [--runs N] [--warmup 30] [--shots LIST]
                                 [--baseline review/qa/baseline_perf.json] [--save-baseline] [--out result.json]
                                 [--threshold-pct P] [--threshold-ms M]

Each shot is rendered N times ([perf] runs) with --warmup frames; the engine averages every frame after the first
and logs per-pass CPU recording and GPU execution ms to stalwart.log. This tool keeps the median, min and max of
those per-run averages per pass, then compares the medians with the baseline. A pass regresses when its GPU (or
CPU) median grows by more than --threshold-pct ([perf] regression_pct) AND by more than --threshold-ms ([perf]
regression_abs_ms). The GPU total of every shot is also compared with [perf] gpu_total_warn_ms (a heuristic Series S
budget, warning only). Exit code 1 on any regression, else 0. --save-baseline writes the current result as the
baseline instead of comparing.

Shot list syntax (comma separated): view:NAME, shot:INDEX@SECONDS, camera:ex;ey;ez;tx;ty;tz[;fov]
Default: shot:0@7,shot:2@10.5,view:hero_closeup,view:entrance_approach,view:qa_hero_from_ground
"""

from __future__ import annotations

import argparse
import datetime
import statistics
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import swreview as sr  # noqa: E402

DEFAULT_SHOTS = "shot:0@7,shot:2@10.5,view:hero_closeup,view:entrance_approach,view:qa_hero_from_ground"


def shot_args(spec: str) -> list[str]:
    kind, _, value = spec.partition(":")
    if kind == "view":
        return ["--view", value]
    if kind == "shot":
        index, _, t = value.partition("@")
        return ["--shot", index, "--time", t or "0"]
    if kind == "camera":
        return ["--camera", value.replace(";", ",")]
    raise SystemExit(f"bad shot spec {spec!r}")


def measure(exe: Path, specs: list[str], runs: int, warmup: int, width: int, height: int) -> dict:
    result: dict = {}
    meta: dict = {}
    with tempfile.TemporaryDirectory(prefix="perf-", dir=exe.parent) as tmp:
        for spec in specs:
            per_pass: dict[str, dict[str, list[float]]] = {}
            frames = []
            for run in range(runs):
                cap = sr.render(exe, Path(tmp) / f"r{run}.png", shot_args(spec), width, height, warmup)
                meta.setdefault("adapter", cap.log.get("adapter"))
                meta.setdefault("scene", cap.log.get("scene"))
                for name, v in cap.log["passes"].items():
                    d = per_pass.setdefault(name, {"cpu": [], "gpu": []})
                    d["cpu"].append(v["cpu"])
                    if v["gpu"] is not None:
                        d["gpu"].append(v["gpu"])
                if cap.log.get("cpu_frame_ms") is not None:
                    frames.append(cap.log["cpu_frame_ms"])
            entry = {}
            for name, d in per_pass.items():
                entry[name] = {k: {"median": round(statistics.median(vals), 4), "min": round(min(vals), 4),
                                   "max": round(max(vals), 4)} for k, vals in d.items() if vals}
            if frames:
                entry["cpu frame submission"] = {"cpu": {"median": round(statistics.median(frames), 4),
                                                         "min": round(min(frames), 4), "max": round(max(frames), 4)}}
            result[spec] = entry
            total = entry.get("passes total", {}).get("gpu", {})
            print(f"{spec}: GPU total median {total.get('median')} ms (min {total.get('min')}, max {total.get('max')})")
    return {"meta": meta, "shots": result}


def compare(cur: dict, base: dict, pct: float, abs_ms: float, gpu_warn: float) -> int:
    regressions = 0
    print(f"\n{'shot':44s} {'pass':22s} {'base med':>9s} {'now med':>9s} {'now min':>8s} {'now max':>8s} {'delta':>8s}")
    for spec, passes in cur["shots"].items():
        bpasses = base.get("shots", {}).get(spec)
        for name, kinds in passes.items():
            for kind, v in kinds.items():
                b = (bpasses or {}).get(name, {}).get(kind)
                label = f"{name} {kind.upper()}"
                if b is None:
                    print(f"{spec:44s} {label:22s} {'-':>9s} {v['median']:9.3f} {v['min']:8.3f} {v['max']:8.3f}   (new)")
                    continue
                delta = v["median"] - b["median"]
                flag = delta > abs_ms and v["median"] > b["median"] * (1 + pct / 100.0)
                regressions += 1 if flag else 0
                print(f"{spec:44s} {label:22s} {b['median']:9.3f} {v['median']:9.3f} {v['min']:8.3f} {v['max']:8.3f} "
                      f"{delta:+8.3f}{'  REGRESSION' if flag else ''}")
        total = passes.get("passes total", {}).get("gpu", {}).get("median")
        if total is not None and total > gpu_warn:
            print(f"warning: {spec} GPU total {total:.3f} ms exceeds the heuristic budget {gpu_warn:.2f} ms")
    for key in ("adapter", "scene"):
        if base.get("meta", {}).get(key) != cur["meta"].get(key):
            print(f"note: {key} differs from the baseline: {base.get('meta', {}).get(key)} -> {cur['meta'].get(key)}")
    return regressions


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build")
    ap.add_argument("--runs", type=int)
    ap.add_argument("--warmup", type=int, default=30)
    ap.add_argument("--width", type=int)
    ap.add_argument("--height", type=int)
    ap.add_argument("--shots", default=DEFAULT_SHOTS)
    ap.add_argument("--baseline", type=Path, default=sr.ROOT / "review" / "qa" / "baseline_perf.json")
    ap.add_argument("--save-baseline", action="store_true")
    ap.add_argument("--out", type=Path, help="also write this run's result here")
    ap.add_argument("--threshold-pct", type=float)
    ap.add_argument("--threshold-ms", type=float)
    args = ap.parse_args()

    limits = sr.Ini(sr.ROOT / "data" / "realism_limits.cfg")
    exe = sr.find_exe(args.build)
    runs = args.runs or limits.int("perf", "runs", 5)
    width = args.width or limits.int("capture", "width", 1280)
    height = args.height or limits.int("capture", "height", 720)
    specs = [s.strip() for s in args.shots.split(",") if s.strip()]
    cur = measure(exe, specs, runs, args.warmup, width, height)
    cur["meta"].update({"date": datetime.date.today().isoformat(), "runs": runs, "warmup": args.warmup,
                        "width": width, "height": height, "exe": str(exe), "build": "RelWithDebInfo, SW_DEV_STUBS=OFF"})
    if args.out:
        sr.save_json(args.out, cur)
    if args.save_baseline:
        sr.save_json(args.baseline, cur)
        print(f"baseline saved: {args.baseline}")
        return 0
    # review/ is gitignored; a fresh checkout falls back to the tracked copy of the first baseline (RTX 5070).
    tracked = sr.ROOT / "tools" / "review" / "baseline_perf_2026-12-16_rtx5070.json"
    if not args.baseline.exists() and tracked.exists():
        print(f"no baseline at {args.baseline}; comparing with the tracked {tracked.name} (other GPUs: --save-baseline)")
        args.baseline = tracked
    if not args.baseline.exists():
        print(f"no baseline at {args.baseline}; run with --save-baseline first")
        return 1
    import json

    base = json.loads(args.baseline.read_text(encoding="utf-8"))
    pct = args.threshold_pct if args.threshold_pct is not None else limits.num("perf", "regression_pct", 15)
    abs_ms = args.threshold_ms if args.threshold_ms is not None else limits.num("perf", "regression_abs_ms", 0.05)
    n = compare(cur, base, pct, abs_ms, limits.num("perf", "gpu_total_warn_ms", 2.2))
    print(f"\nperf: {n} regressions (threshold +{pct:g} % and +{abs_ms:g} ms)")
    return 1 if n else 0


if __name__ == "__main__":
    raise SystemExit(main())
