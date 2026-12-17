"""Render the Stalwart review capture set into review/qa/<label>/ (standard library only, run with python -I).

  python -I tools/review/captures.py --label baseline-2026-12-16 [--build build-qa] [--sets views,shots,lateral,walk]
                                     [--width 1280 --height 720 --warmup 5] [--no-pixel]

Sets (folders under review/qa/<label>/):
  views        every [view.*] inspection camera in data/scene.cfg (hero close-ups, entrance, and the [view.qa_*] views)
  shots        the Director's five shots at the reference times used in HANDOFF.md
  lateral      a LATERAL MOVEMENT sweep: [capture] lateral_count cameras on a line lateral_distance metres outside
               the hero window, spanning lateral_span metres, all aimed at the window (hero lamp on); writes
               sweep.json with each frame's projected glass corners for tools/review/pixelcheck.py
  walk         walking-height captures (eye [capture] walk_eye_height) every walk_step metres along the street route:
               the street track's "walk" layout path that ends at entrance_2 if BuildScene provides one, else a
               straight fallback line from the courtyard edge to the entrance_2 porch (noted in the contact sheet)
  determinism  the same views rendered twice (different warm-up counts): file bytes must match

Outputs: PNG + the engine log per capture, timings.json (per-capture CPU/GPU pass ms parsed from stalwart.log, SHA-256,
camera), pixel.json (luminance sanity and the lateral parallax analysis), and index.html (the contact sheet).
Markers and layout paths come from ``layoutcheck --export`` (tools/layoutcheck.cpp) built next to stalwart.exe.
Exit code: 0 when every capture rendered and the determinism pairs match, 1 otherwise.
"""

from __future__ import annotations

import argparse
import datetime
import html
import json
import math
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pixelcheck  # noqa: E402
import swreview as sr  # noqa: E402

SHOT_TIMES = [7.0, 5.5, 10.5, 5.5, 8.0]  # HANDOFF.md reference times per Director shot


def git_head() -> str:
    try:
        r = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=sr.ROOT, capture_output=True, text=True, timeout=20)
        s = subprocess.run(["git", "status", "--short"], cwd=sr.ROOT, capture_output=True, text=True, timeout=20)
        dirty = len([line for line in s.stdout.splitlines() if line.strip()])
        return f"{r.stdout.strip()} (+{dirty} uncommitted paths)" if dirty else r.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return "unknown"


def export_scene(exe: Path, out: Path) -> dict:
    tool = exe.parent / "layoutcheck.exe"
    if not tool.exists():
        raise SystemExit(f"{tool} not found: build it with tools\\build.cmd {exe.parent.name} layoutcheck")
    subprocess.run([str(tool), "--export", str(out)], cwd=exe.parent, capture_output=True, text=True, timeout=600)
    if not out.exists():
        raise SystemExit("layoutcheck --export wrote nothing")
    return json.loads(out.read_text(encoding="utf-8"))


def marker(scene: dict, name: str) -> dict:
    for m in scene["markers"]:
        if m["name"] == name:
            return m
    raise SystemExit(f"marker {name} not found")


def add(a, b, s=1.0):
    return (a[0] + b[0] * s, a[1] + b[1] * s, a[2] + b[2] * s)


def street_route(scene: dict, limits: sr.Ini):
    """The street track's walk path to entrance_2, or a straight fallback from the courtyard edge."""
    ent = marker(scene, "entrance_2")
    best = None
    for p in scene.get("layoutPaths", []):
        if p["kind"] != "walk" or len(p["points"]) < 2:
            continue
        end = p["points"][-1]
        d = math.hypot(end[0] - ent["pos"][0], end[2] - ent["pos"][2])
        if d < 4.0 and (best is None or "entrance_2" in p["name"] or len(p["points"]) > len(best["points"])):
            best = p
    if best:
        return [tuple(pt) for pt in best["points"]], f"layout path '{best['name']}'"
    e = ent["pos"]
    return [(e[0] - 6.0, 0.0, -38.0), (e[0], 0.0, e[2] - 3.0)], "FALLBACK straight line (no street-track walk path yet)"


def resample(points, step):
    out = [points[0]]
    carry = 0.0
    for a, b in zip(points, points[1:]):
        seg = math.dist((a[0], a[2]), (b[0], b[2]))
        t = step - carry
        while t <= seg + 1e-6:
            f = t / seg
            out.append((a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f))
            t += step
        carry = seg - (t - step)
    if math.dist(out[-1], points[-1]) > 0.5:
        out.append(points[-1])
    return out


def plan(scene: dict, cfg: sr.Ini, limits: sr.Ini, sets: list[str]):
    """List of (set, name, engine args, extra metadata)."""
    jobs = []
    if "views" in sets:
        for sec in cfg.with_prefix("view."):
            jobs.append(("views", sec[5:], ["--view", sec[5:]], {}))
    if "shots" in sets:
        for i, t in enumerate(SHOT_TIMES):
            jobs.append(("shots", f"shot{i}_t{t:g}", ["--shot", str(i), "--time", f"{t:g}"], {}))
    if "lateral" in sets:
        m = marker(scene, "hero_window")
        pos, n = tuple(m["pos"]), tuple(m["normal"])
        fwd = (-n[0], -n[1], -n[2])
        right = sr._norm(sr._cross((0.0, 1.0, 0.0), fwd))
        count = limits.int("capture", "lateral_count", 9)
        span = limits.num("capture", "lateral_span", 4.0)
        dist = limits.num("capture", "lateral_distance", 2.0)
        ww, wh = limits.num("pixel", "window_width", 1.5), limits.num("pixel", "window_height", 1.45)
        corners = [add(add(pos, right, -ww / 2), (0, 1, 0), wh / 2), add(add(pos, right, ww / 2), (0, 1, 0), wh / 2),
                   add(add(pos, right, ww / 2), (0, 1, 0), -wh / 2), add(add(pos, right, -ww / 2), (0, 1, 0), -wh / 2)]
        for i in range(count):
            off = -span / 2 + span * i / max(count - 1, 1)
            cam = sr.Camera(add(add(pos, n, dist), right, off), pos, 50.0)
            jobs.append(("lateral", f"lateral_{i:02d}", ["--camera", cam.arg(), "--hero", "1"],
                         {"camera": cam, "offset": off, "corners": corners, "distance": dist, "window": (ww, wh)}))
    if "walk" in sets:
        route, source = street_route(scene, limits)
        eye_h = limits.num("capture", "walk_eye_height", 1.6)
        ent = tuple(marker(scene, "entrance_2")["pos"])
        pts = resample(route, limits.num("capture", "walk_step", 3.0))
        for i, p in enumerate(pts):
            nxt = pts[min(i + 2, len(pts) - 1)]
            if math.dist((p[0], p[2]), (ent[0], ent[2])) < 8.0 or nxt == p:
                target = (ent[0], ent[1] + 0.2, ent[2])
            else:
                target = (nxt[0], p[1] + eye_h - 0.15, nxt[2])
            cam = sr.Camera((p[0], p[1] + eye_h, p[2]), target, 60.0)
            jobs.append(("walk", f"walk_{i:02d}", ["--camera", cam.arg()], {"camera": cam, "route": source}))
    return jobs


def contact_sheet(out_dir: Path, label: str, meta: dict, records: list[dict], pixel: dict) -> None:
    parts = [f"<!doctype html><meta charset='utf-8'><title>Stalwart QA {html.escape(label)}</title>",
             "<style>body{font:13px sans-serif;background:#1b1c1e;color:#ddd;margin:16px}figure{display:inline-block;"
             "margin:4px;vertical-align:top;width:330px}img{width:320px;border:1px solid #444}figcaption{font-size:11px}"
             "h2{border-bottom:1px solid #555}code{color:#9cf}table{border-collapse:collapse}td,th{padding:2px 8px;"
             "border:1px solid #444}</style>",
             f"<h1>Stalwart QA captures: {html.escape(label)}</h1>",
             "<p>" + html.escape(json.dumps(meta, sort_keys=True)) + "</p>"]
    current = None
    for r in records:
        if r["set"] != current:
            current = r["set"]
            parts.append(f"<h2>{html.escape(current)}</h2>")
            if current == "walk" and r.get("route"):
                parts.append(f"<p>route: {html.escape(r['route'])}</p>")
        total = r["passes"].get("passes total", {})
        cap = (f"<b>{html.escape(r['name'])}</b> GPU {total.get('gpu', '?')} ms / CPU rec {total.get('cpu', '?')} ms"
               f"<br><code>{html.escape(' '.join(r['args']))}</code>")
        if r.get("stats"):
            s = r["stats"]
            cap += f"<br>luma mean {s['mean']} p01 {s['p01']} p99 {s['p99']} clipped {s['clipped']}"
        parts.append(f"<figure><a href='{r['png']}'><img src='{r['png']}'></a><figcaption>{cap}</figcaption></figure>")
    if pixel.get("lateral"):
        parts.append("<h2>lateral parallax (pixelcheck sweep)</h2><table><tr><th>band</th><th>median change at zero shift"
                     "</th><th>median apparent depth (m)</th><th>median residual after shift</th></tr>")
        for band, v in pixel["lateral"]["summary"].items():
            parts.append(f"<tr><td>{band}</td><td>{v['median_mad_at_zero']}</td><td>{v['median_apparent_depth_m']}</td>"
                         f"<td>{v['median_residual']}</td></tr>")
        parts.append(f"</table><p>flat card: {pixel['lateral']['flat_card']}</p>")
    if pixel.get("determinism"):
        parts.append("<h2>determinism</h2><ul>" + "".join(
            f"<li>{html.escape(d['name'])}: {'identical' if d['identical'] else 'DIFFERENT'} ({d['a'][:16]} / {d['b'][:16]})</li>"
            for d in pixel["determinism"]) + "</ul>")
    (out_dir / "index.html").write_text("\n".join(parts) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--label", required=True, help="folder name under review/qa/")
    ap.add_argument("--build", help="build folder or stalwart.exe (default build-qa)")
    ap.add_argument("--sets", default="views,shots,lateral,walk,determinism")
    ap.add_argument("--width", type=int)
    ap.add_argument("--height", type=int)
    ap.add_argument("--warmup", type=int)
    ap.add_argument("--no-pixel", action="store_true", help="skip PNG decoding (luminance stats, parallax)")
    ap.add_argument("--reanalyse", action="store_true",
                    help="do not render: re-read the PNGs and logs already in review/qa/<label>/ and rebuild the JSON and HTML")
    args = ap.parse_args()

    exe = sr.find_exe(args.build)
    cfg = sr.Ini(sr.ROOT / "data" / "scene.cfg")
    limits = sr.Ini(sr.ROOT / "data" / "realism_limits.cfg")
    width = args.width or limits.int("capture", "width", 1280)
    height = args.height or limits.int("capture", "height", 720)
    warmup = args.warmup or limits.int("capture", "warmup", 5)
    sets = [s.strip() for s in args.sets.split(",") if s.strip()]
    out_dir = sr.ROOT / "review" / "qa" / args.label
    out_dir.mkdir(parents=True, exist_ok=True)

    export = out_dir / "scene_export.json"
    scene = json.loads(export.read_text(encoding="utf-8")) if args.reanalyse and export.exists() else export_scene(exe, export)
    jobs = plan(scene, cfg, limits, sets)
    records, failures = [], 0
    pixel: dict = {}
    for set_name, name, eargs, extra in jobs:
        png = out_dir / set_name / f"{name}.png"
        try:
            cap = sr.load_capture(png, eargs) if args.reanalyse else sr.render(exe, png, eargs, width, height, warmup)
        except (RuntimeError, OSError, subprocess.SubprocessError) as exc:
            print(f"FAILED {set_name}/{name}: {exc}")
            failures += 1
            continue
        rec = {"set": set_name, "name": name, "png": f"{set_name}/{name}.png", "args": eargs, "sha256": cap.sha256,
               "seconds": round(cap.seconds, 2), "passes": cap.log.get("passes", {}), "frames": cap.log.get("frames"),
               "cpu_frame_ms": cap.log.get("cpu_frame_ms")}
        if "camera" in extra:
            c = extra["camera"]
            rec["camera"] = {"eye": [round(v, 4) for v in c.eye], "target": [round(v, 4) for v in c.target], "fov": c.fov}
        if "route" in extra:
            rec["route"] = extra["route"]
        if not args.no_pixel:
            rec["stats"] = pixelcheck.image_stats(png)
        if set_name == "lateral":
            rec["_lateral"] = extra
        records.append(rec)
        total = rec["passes"].get("passes total", {})
        print(f"{set_name}/{name}: GPU {total.get('gpu')} ms, {cap.seconds:.1f} s, {cap.sha256[:12]}")
        log = cap.log
        pixel.setdefault("_meta", {"adapter": log.get("adapter"), "scene": log.get("scene")})

    # Determinism: the hero close-up and the first lateral camera, each at two warm-up counts.
    if "determinism" in sets:
        pixel["determinism"] = []
        probes = [("hero_closeup", ["--view", "hero_closeup"])]
        lat = [r for r in records if r["set"] == "lateral"]
        if lat:
            probes.append(("lateral_00", lat[0]["args"]))
        for name, eargs in probes:
            try:
                pa, pb = out_dir / "determinism" / f"{name}_w2.png", out_dir / "determinism" / f"{name}_w{warmup + 2}.png"
                if args.reanalyse:
                    a, b = sr.load_capture(pa, eargs), sr.load_capture(pb, eargs)
                else:
                    a = sr.render(exe, pa, eargs, width, height, 2)
                    b = sr.render(exe, pb, eargs, width, height, warmup + 2)
            except (RuntimeError, OSError, subprocess.SubprocessError) as exc:
                print(f"FAILED determinism {name}: {exc}")
                failures += 1
                continue
            same = a.sha256 == b.sha256
            failures += 0 if same else 1
            pixel["determinism"].append({"name": name, "identical": same, "a": a.sha256, "b": b.sha256})
            print(f"determinism {name}: {'identical' if same else 'DIFFERENT'}")

    # Lateral parallax analysis.
    lat = [r for r in records if r["set"] == "lateral"]
    if lat:
        frames = []
        for r in lat:
            ex = r.pop("_lateral")
            cam = ex["camera"]
            quad = [cam.project(p, width, height)[:2] for p in ex["corners"]]
            frames.append({"png": Path(r["png"]).name, "offset": ex["offset"], "quad": [[round(x, 3), round(y, 3)] for x, y in quad]})
        meta = {"window_width": ex["window"][0], "window_height": ex["window"][1], "distance": ex["distance"],
                "frames": frames}
        sr.save_json(out_dir / "lateral" / "sweep.json", meta)
        if not args.no_pixel:
            pixel["lateral"] = pixelcheck.sweep(out_dir / "lateral" / "sweep.json", limits)
            print("lateral parallax:", json.dumps(pixel["lateral"]["summary"], sort_keys=True))
    for r in records:
        r.pop("_lateral", None)

    meta = {"label": args.label, "date": datetime.date.today().isoformat(), "commit": git_head(), "exe": str(exe),
            "width": width, "height": height, "warmup": warmup, **pixel.pop("_meta", {})}
    sr.save_json(out_dir / "timings.json", {"meta": meta, "captures": records})
    sr.save_json(out_dir / "pixel.json", pixel)
    contact_sheet(out_dir, args.label, meta, records, pixel)
    print(f"{len(records)} captures in {out_dir} (contact sheet index.html); {failures} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
