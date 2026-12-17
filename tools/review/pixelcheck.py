"""Pixel-level checks on Stalwart captures (standard library only: python -I tools/review/pixelcheck.py ...).

  pixelcheck.py stats a.png [b.png ...]          luminance range sanity per image (clipped / crushed fractions)
  pixelcheck.py sweep review/qa/<label>/lateral/sweep.json
                                                 rectifies the hero window's glass opening in every frame of a
                                                 lateral sweep and measures how the view behind it moves

The sweep test answers "is the area behind the window a flat card?". Each frame's glass opening is warped onto
the glass plane (a homography from the projected window corners). Anything painted on the glass plane stays put
in that rectified image; content at depth d behind the glass moves with the camera by delta * d / (D + d), where
delta is the camera's lateral step and D its distance to the glass. The best horizontal shift between frames
therefore gives an apparent depth per horizontal band (sill clutter near the bottom, back wall higher up), and
the residual after that shift measures layering and disocclusion (one plane leaves almost no residual).
Exit code: 1 when a sweep reads as a flat card or an image is clipped beyond [pixel] limits, else 0.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import swreview as sr  # noqa: E402

GRID_W, GRID_H = 150, 145  # rectified grid: 1 cell = 1 cm of a 1.5 x 1.45 m window


def image_stats(path: Path) -> dict:
    w, h, ch, rows = sr.read_png(path)
    lum = [v for row in sr.luma(rows, ch, w, step=2) for v in row]
    lum.sort()
    n = len(lum)
    clipped = sum(1 for r in rows[::2] for i in range(0, w * ch, ch * 2)
                  if ch >= 3 and r[i] >= 254 and r[i + 1] >= 254 and r[i + 2] >= 254) / n
    return {"width": w, "height": h, "mean": round(sum(lum) / n, 2), "p01": round(lum[n // 100], 2),
            "p50": round(lum[n // 2], 2), "p99": round(lum[n * 99 // 100], 2), "clipped": round(clipped, 5),
            "crushed": round(sum(1 for v in lum if v < 2.0) / n, 5)}


def homography(quad):
    """3x3 matrix mapping the unit square (0,0),(1,0),(1,1),(0,1) to the quad's four points (Heckbert)."""
    (x0, y0), (x1, y1), (x2, y2), (x3, y3) = quad
    dx1, dx2, dy1, dy2 = x1 - x2, x3 - x2, y1 - y2, y3 - y2
    sx, sy = x0 - x1 + x2 - x3, y0 - y1 + y2 - y3
    den = dx1 * dy2 - dx2 * dy1
    g = (sx * dy2 - dx2 * sy) / den
    hh = (dx1 * sy - sx * dy1) / den
    return (x1 - x0 + g * x1, x3 - x0 + hh * x3, x0, y1 - y0 + g * y1, y3 - y0 + hh * y3, y0, g, hh)


def rectify(rows, ch, w, h, quad, gw=GRID_W, gh=GRID_H):
    a, b, c, d, e, f, g, hh = homography(quad)
    if ch >= 3:
        lum_rows = [[0.2126 * r[k] + 0.7152 * r[k + 1] + 0.0722 * r[k + 2] for k in range(0, w * ch, ch)] for r in rows]
    else:
        lum_rows = [[float(v) for v in r] for r in rows]
    out = []
    for j in range(gh):
        v = (j + 0.5) / gh
        line = []
        for i in range(gw):
            u = (i + 0.5) / gw
            den = g * u + hh * v + 1
            x, y = (a * u + b * v + c) / den, (d * u + e * v + f) / den
            xi, yi = min(max(int(x), 0), w - 2), min(max(int(y), 0), h - 2)
            fx, fy = min(max(x - xi, 0.0), 1.0), min(max(y - yi, 0.0), 1.0)
            r0, r1 = lum_rows[yi], lum_rows[yi + 1]
            top = r0[xi] * (1 - fx) + r0[xi + 1] * fx
            bot = r1[xi] * (1 - fx) + r1[xi + 1] * fx
            line.append(top * (1 - fy) + bot * fy)
        out.append(line)
    return out


def masked_columns(gw):
    # Skip the outer frame (6 %) and the central mullion (44-56 %), which sit on the glass plane.
    return [i for i in range(gw) if 0.06 * gw <= i < 0.94 * gw and not 0.44 * gw <= i < 0.56 * gw]


def shift_profile(A, B, rows_range, max_shift=40):
    """Mean |A[u - k] - B[u]| over the masked columns of the given rows, for k in -max_shift..max_shift."""
    gw = len(A[0])
    cols = masked_columns(gw)
    prof = {}
    for k in range(-max_shift, max_shift + 1):
        tot, n = 0.0, 0
        for j in rows_range:
            ra, rb = A[j], B[j]
            for u in cols:
                if 0 <= u - k < gw:
                    tot += abs(ra[u - k] - rb[u])
                    n += 1
        prof[k] = tot / max(n, 1)
    return prof


def layers(prof, min_sep=6):
    """Global minimum of the profile and the deepest-separated other local minimum (a second depth layer)."""
    k1 = min(prof, key=lambda k: (prof[k], abs(k)))
    cands = [k for k in prof if abs(k - k1) >= min_sep and k - 1 in prof and k + 1 in prof
             and prof[k] <= prof[k - 1] and prof[k] <= prof[k + 1]]
    k2 = min(cands, key=lambda k: (prof[k], abs(k))) if cands else None
    return k1, k2


def sweep(meta_path: Path, limits: sr.Ini) -> dict:
    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    base = meta_path.parent
    grids = []
    for fr in meta["frames"]:
        w, h, ch, rows = sr.read_png(base / fr["png"])
        grids.append(rectify(rows, ch, w, h, fr["quad"]))
    win_w = meta["window_width"]
    cell = win_w / GRID_W
    D = meta["distance"]
    bands = [("top", range(int(0.08 * GRID_H), int(0.35 * GRID_H))),
             ("middle", range(int(0.35 * GRID_H), int(0.65 * GRID_H))),
             ("bottom", range(int(0.65 * GRID_H), int(0.92 * GRID_H)))]
    def depth_of(k, delta):
        s = k * cell
        return round(s * D / (delta - s), 2) if abs(delta - s) > 1e-6 and s * delta > 0 else 0.0

    pairs = []
    for i in range(len(grids) - 1):
        delta = meta["frames"][i + 1]["offset"] - meta["frames"][i]["offset"]
        entry = {"from": meta["frames"][i]["png"], "to": meta["frames"][i + 1]["png"], "delta_m": round(delta, 3), "bands": {}}
        for name, rr in bands:
            prof = shift_profile(grids[i], grids[i + 1], rr)
            k1, k2 = layers(prof)
            entry["bands"][name] = {"shift_cells": k1, "apparent_depth_m": depth_of(k1, delta),
                                    "second_shift_cells": k2,
                                    "second_depth_m": depth_of(k2, delta) if k2 is not None else None,
                                    "mad_at_zero": round(prof[0], 2), "mad_after_shift": round(prof[k1], 2),
                                    "mad_second": round(prof[k2], 2) if k2 is not None else None}
        pairs.append(entry)
    # Summary over pairs: change at zero shift (flat card -> ~0), median apparent depths per band.
    summary = {}
    for name, _ in bands:
        def med(key):
            vals = sorted(p["bands"][name][key] for p in pairs if p["bands"][name][key] is not None)
            return vals[len(vals) // 2] if vals else None
        summary[name] = {"median_mad_at_zero": med("mad_at_zero"), "median_apparent_depth_m": med("apparent_depth_m"),
                         "median_residual": med("mad_after_shift"), "median_second_depth_m": med("second_depth_m")}
    flat_max = limits.num("pixel", "flat_card_max_diff", 4.0)
    flat = all(v["median_mad_at_zero"] < flat_max for v in summary.values())
    return {"frames": len(grids), "distance_m": D, "pairs": pairs, "summary": summary, "flat_card": flat,
            "flat_card_max_diff": flat_max}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    st = sub.add_parser("stats")
    st.add_argument("png", nargs="+", type=Path)
    sw = sub.add_parser("sweep")
    sw.add_argument("meta", type=Path)
    ap.add_argument("--limits", type=Path, default=sr.ROOT / "data" / "realism_limits.cfg")
    args = ap.parse_args()
    limits = sr.Ini(args.limits)
    if args.cmd == "stats":
        bad = 0
        for p in args.png:
            s = image_stats(p)
            clipped = s["clipped"] > limits.num("pixel", "clipped_max_fraction", 0.02)
            bad += clipped
            print(f"{p}: {json.dumps(s, sort_keys=True)}{'  CLIPPED' if clipped else ''}")
        return 1 if bad else 0
    res = sweep(args.meta, limits)
    print(json.dumps(res["summary"], indent=2, sort_keys=True))
    print("flat card" if res["flat_card"] else "depth behind the glass detected")
    return 1 if res["flat_card"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
