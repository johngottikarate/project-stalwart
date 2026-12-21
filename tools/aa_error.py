"""aa_error.py - how far a capture is from the ideal anti-aliased picture (stalwart.exe --jitter-average N).

    python -I tools/aa_error.py REFERENCE.png CAPTURE.png [CAPTURE.png ...] [--json out.json] [--max-ratio 0.5]
    python -I tools/aa_error.py --selftest

The reference is the mean of N sub-pixel shifted frames (src/engine/aa_reference.h). For every capture this prints, in
8-bit code values:
  all    root mean square error over the whole picture
  edge   the same over the edge pixels: where the reference changes by more than EDGE_STEP to a neighbour. The mask comes
         from the reference alone, so every capture is judged on the same pixels
  bad    share of edge pixels more than BAD_STEP away (a step or a dash you can see)
List the picture without anti-aliasing first. Every later capture is then split into what its method touched and what
it left alone (within SAME_STEP of the first picture):
  moved  edge error where the method changed the pixel: silhouettes, for multisampling
  left   edge error where it did nothing: a hard edge drawn inside a shader, which more samples per pixel cannot fix
  share  how much of the capture's squared edge error is in `left`. High: filter the shader, do not add samples
--max-ratio R fails (exit 1) unless the last capture's edge error is at most R times the first capture's, and
--max-moved R the same for the moved pixels alone. Film grain is part of both pictures and fixed by --time, so it cancels.
Standard library only.
"""
import argparse
import json
import math
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent / "review"))
from swreview import read_png  # noqa: E402

EDGE_STEP = 24
BAD_STEP = 24
SAME_STEP = 2


def luma_rows(rows, channels):
    return [[(54 * r[i] + 183 * r[i + 1] + 19 * r[i + 2]) >> 8 for i in range(0, len(r), channels)] for r in rows]


def edge_mask(luma):
    mask = []
    for y, row in enumerate(luma):
        down = luma[y + 1] if y + 1 < len(luma) else row
        right = row[1:] + row[-1:]
        step = [abs(a - b) > EDGE_STEP or abs(a - c) > EDGE_STEP for a, b, c in zip(row, right, down)]
        mask.append(step)
    return mask


def measure(ref, cap, mask):
    total = edge = 0
    edges = bad = pixels = 0
    for ra, rb, rm in zip(ref, cap, mask):
        for a, b, m in zip(ra, rb, rm):
            d = a - b
            total += d * d
            if m:
                edges += 1
                edge += d * d
                bad += abs(d) > BAD_STEP
        pixels += len(ra)
    return {"all": math.sqrt(total / pixels), "edge": math.sqrt(edge / max(1, edges)), "bad": bad / max(1, edges),
            "edge_share": edges / pixels}


def split(ref, base, cap, mask):
    """[pixels, base squared error, capture squared error] of the edge pixels the method moved and of those it left."""
    moved, left = [0, 0, 0], [0, 0, 0]
    for rr, rb, rc, rm in zip(ref, base, cap, mask):
        for r, b, c, m in zip(rr, rb, rc, rm):
            if m:
                t = left if abs(b - c) <= SAME_STEP else moved
                t[0] += 1
                t[1] += (r - b) ** 2
                t[2] += (r - c) ** 2
    rms = lambda t, i: math.sqrt(t[i] / max(1, t[0]))
    return {"moved_px": moved[0], "moved_before": rms(moved, 1), "moved_after": rms(moved, 2), "left_px": left[0],
            "left_error": rms(left, 2), "left_share": left[2] / max(1, left[2] + moved[2])}


def selftest():
    # Two vertical edges: a silhouette at x = 8 that the method softens to the reference, a shader edge at x = 24 it misses.
    def row(a, b):
        return [200] * 8 + [a] + [40] * 15 + [b] + [200] * 7
    ref, base, cap = [row(120, 120)] * 4, [row(40, 40)] * 4, [row(120, 40)] * 4
    mask = edge_mask(ref)
    s = split(ref, base, cap, mask)
    ok = s["moved_px"] == 4 and s["moved_before"] == 80.0 and s["moved_after"] == 0.0 and s["left_share"] == 1.0
    ok = ok and measure(ref, ref, mask)["edge"] == 0.0 and measure(ref, base, mask)["bad"] > 0.0
    ok = ok and split(ref, base, base, mask)["moved_px"] == 0   # a method that does nothing gets no credit
    ok = ok and luma_rows([bytes((255, 255, 255, 255))], 4) == [[255]]
    print("aa_error selftest:", "pass" if ok else "FAIL")
    return 0 if ok else 1


def main():
    if sys.argv[1:] == ["--selftest"]:
        return selftest()
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("reference", type=pathlib.Path)
    ap.add_argument("captures", type=pathlib.Path, nargs="+")
    ap.add_argument("--json", type=pathlib.Path)
    ap.add_argument("--max-ratio", type=float)
    ap.add_argument("--max-moved", type=float)
    a = ap.parse_args()
    w, h, channels, rows = read_png(a.reference)
    ref = luma_rows(rows, channels)
    mask = edge_mask(ref)
    results = {}
    base = None
    for path in a.captures:
        cw, ch, cc, crows = read_png(path)
        if (cw, ch) != (w, h):
            raise SystemExit(f"aa_error: {path} is {cw}x{ch}, the reference {w}x{h}")
        cap = luma_rows(crows, cc)
        r = results[path.stem] = measure(ref, cap, mask)
        print(f"{path.stem:40} all {r['all']:6.2f}  edge {r['edge']:6.2f}  bad {100 * r['bad']:5.1f} %"
              f"  (edges {100 * r['edge_share']:.1f} % of the picture)")
        if base is None:
            base = cap
        else:
            r.update(split(ref, base, cap, mask))
            print(f"{'':40} moved {r['moved_before']:.1f} -> {r['moved_after']:.1f} on {r['moved_px']} px, left "
                  f"{r['left_error']:.1f} on {r['left_px']} px: {100 * r['left_share']:.0f} % of the error is inside shaders")
    if a.json:
        a.json.write_text(json.dumps(results, indent=1) + "\n", encoding="utf-8")
    first, last = results[a.captures[0].stem], results[a.captures[-1].stem]
    failed = 0
    for name, limit, ratio in (("edge error", a.max_ratio, last["edge"] / max(first["edge"], 1e-9)),
                               ("moved pixels", a.max_moved, last.get("moved_after", 0) / max(last.get("moved_before", 0), 1e-9))):
        if limit is not None:
            print(f"{name} ratio {ratio:.2f} (limit {limit:g})")
            failed |= ratio > limit
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
