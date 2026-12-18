"""Check fixed-time rendering, with optional circuit-off and default baseline comparisons."""

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent / "review"))
from swreview import read_png, render


CIRCUITS = ("hero", "living", "street", "stairwell")
CIRCUIT_VIEWS = {
    "qa_gothic_streetlamp": ["--view", "qa_gothic_streetlamp"],
    "street_porch": ["--view", "street_porch"],
    "interior_living": ["--view", "interior_living"],
    "entrance_approach": ["--view", "entrance_approach"],
    "playground_lamp": ["--camera", "-23.8,3.8,-29.5,-26.81,7.66,-24.0,55"],
}
DEFAULT_VIEWS = (
    "shot0_t7", "shot1_t5.5", "shot2_t10.5", "shot3_t5.5", "shot4_t8",
    "hero_closeup", "qa_hero_from_ground", "interior_kitchen_sill", "interior_living_stenka",
    "street_porch", "entrance_approach", "street_overview", "qa_gothic_chandelier",
    "qa_gothic_streetlamp", "qa_gothic_facade_halo", "qa_gothic_canopy_top",
    "interior_living", "interior_kitchen_stove", "interior_living_armchair", "interior_kitchen_window",
)

# Other GPU clients fall outside this desktop allowlist, including another
# Stalwart capture. Check the process list for games even if WDDM hides them.
DESKTOP_APPS = {
    "explorer.exe", "windowsterminal.exe", "dwm.exe", "claude.exe", "shellhost.exe", "searchhost.exe",
    "startmenuexperiencehost.exe", "textinputhost.exe", "shellexperiencehost.exe",
    "lockapp.exe", "applicationframehost.exe", "systemsettings.exe", "crossdeviceresume.exe",
    "phoneexperiencehost.exe", "msedgewebview2.exe", "discord.exe", "steamwebhelper.exe",
    "uplaywebcore.exe", "lghub_system_tray.exe", "chatgpt.exe", "codex-computer-use-swift.exe",
    "chrome.exe", "msedge.exe",
}
GAMES = {"cs2.exe", "csgo.exe", "valorant-win64-shipping.exe", "fortniteclient-win64-shipping.exe"}


def gpu_clients():
    tasks = subprocess.check_output(["tasklist", "/FO", "CSV", "/NH"], text=True, timeout=30).lower()
    games = {game for game in GAMES if f'"{game}"' in tasks}
    gpu = subprocess.check_output(["nvidia-smi"], text=True, timeout=30).lower()
    clients = set(re.findall(r"([^\\/\s|]+\.exe)\s+(?:n/a|\d+\s*mib)\s*\|", gpu))
    return (clients - DESKTOP_APPS) | games


@contextmanager
def gpu_batch(marker, name):
    if marker is None:
        yield
        return
    token = f"codex-switch {os.getpid()} {name}\n"
    # Hang guard (owner, 2026-12-18): a wait that never ends is a failure. After STALWART_GPU_MAX_WAIT_MIN (default
    # 30) name the blocker and exit 3, so a background run ends and its owner is notified. --out resumes the run.
    limit_min = float(os.environ.get("STALWART_GPU_MAX_WAIT_MIN", "30"))
    since = time.time()
    while True:
        if time.time() - since > limit_min * 60.0:
            held = marker.read_text(encoding="utf-8", errors="replace").strip() if marker.exists() else "none"
            print(f"STALLED: waited over {limit_min:g} min for the GPU ({name}); GPU_BUSY: {held}; "
                  f"other clients: {sorted(gpu_clients())}. Exit 3; rerun with the same --out to resume.", flush=True)
            sys.exit(3)
        if not marker.exists() and not gpu_clients():
            try:
                with marker.open("x", encoding="utf-8") as lock:
                    lock.write(token)
                break
            except FileExistsError:
                pass
        print(f"Waiting for GPU: {name}", flush=True)
        time.sleep(10)
    try:
        yield
    finally:
        if marker.exists() and marker.read_text(encoding="utf-8") == token:
            marker.unlink()


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compare(first, second):
    a, b = sha256(first), sha256(second)
    result = {"identical": a == b, "sha256_first": a, "sha256_second": b, "max_channel_delta": 0}
    if a != b:
        wa, ha, ca, rows_a = read_png(first)
        wb, hb, cb, rows_b = read_png(second)
        if (wa, ha, ca) != (wb, hb, cb):
            raise ValueError("Compared PNGs use different pixel formats or dimensions")
        result["max_channel_delta"] = max(
            (abs(x - y) for row_a, row_b in zip(rows_a, rows_b) if row_a != row_b
             for x, y in zip(row_a, row_b)),
            default=0,
        )
    return result


def view_args(view):
    if view.startswith("shot"):
        shot, seconds = view[4:].split("_t")
        return ["--shot", shot, "--time", seconds]
    return ["--view", view, "--time", "10.5"]


def run_comparisons(args, exe, output, marker):
    report = output / "comparisons.json"
    results = json.loads(report.read_text(encoding="utf-8")) if report.exists() else {}
    jobs = []
    if args.circuits:
        for circuit in CIRCUITS:
            for name, camera in CIRCUIT_VIEWS.items():
                view = camera + ["--time", "10.5"]
                jobs.append((f"{circuit}/{name}", exe, view + ["--switch", f"{circuit}=0"],
                             exe, view + ["--drop-circuit", circuit]))
    if args.baseline:
        baseline = args.baseline.resolve(strict=True)
        jobs.extend((f"default/{name}", baseline, view_args(name), exe, view_args(name)) for name in DEFAULT_VIEWS)
    for name, exe_a, flags_a, exe_b, flags_b in jobs:
        if name not in results:
            first = output / name / "first.png"
            second = output / name / "second.png"
            with gpu_batch(marker, name):
                render(exe_a, first, flags_a, 1600, 900, 5, timeout=240)
                render(exe_b, second, flags_b, 1600, 900, 5, timeout=240)
            results[name] = compare(first, second)
            report.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
        result = results[name]
        detail = "byte-identical" if result["identical"] else f"max channel delta {result['max_channel_delta']}"
        print(f"{name}: {detail}", flush=True)
    return all(results[name]["identical"] for name, *_ in jobs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--circuits", action="store_true", help="compare all four switches with dropped sources")
    parser.add_argument("--baseline", type=Path, help="compare default switches with this main executable")
    parser.add_argument("--out", type=Path, help="capture folder, also used to resume completed comparisons")
    parser.add_argument("--gate-root", type=Path, help="shared checkout that owns handoff/live/GPU_BUSY")
    args = parser.parse_args()
    exe = args.executable.resolve(strict=True)
    marker = args.gate_root.resolve(strict=True) / "handoff/live/GPU_BUSY" if args.gate_root else None
    if (args.circuits or args.baseline) and marker is None:
        parser.error("circuit and baseline comparisons require --gate-root")
    output = args.out.resolve() if args.out else Path(tempfile.mkdtemp(prefix="render-test-", dir=exe.parent))
    output.mkdir(parents=True, exist_ok=True)
    print(f"Captures: {output}", flush=True)
    if args.circuits or args.baseline:
        return 0 if run_comparisons(args, exe, output, marker) else 1
    view = ["--shot", "2", "--time", "10.5"]
    first, second = output / "warmup-2.png", output / "warmup-5.png"
    with gpu_batch(marker, "capture warmup comparison"):
        render(exe, first, view, 1280, 720, 2)
        render(exe, second, view, 1280, 720, 5)
    result = compare(first, second)
    if not result["identical"]:
        parser.exit(1, f"Different PNGs at the same scene time: {result}\n")
    print(f"Fixed-time render is identical with 2 and 5 warm-up frames: {result['sha256_first']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
