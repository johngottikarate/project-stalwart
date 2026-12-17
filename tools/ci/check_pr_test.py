"""check_pr_test.py - focused test for tools/ci/check_pr.py (the policy rules CI enforces).

    python -I tools/ci/check_pr_test.py

The ingenuity cases are taken from real reports: answers that only fill in the form must fail, answers that
carry their evidence must pass. Standard library only; exit code 0 when every check passes.
"""

import importlib.util
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("check_pr", ROOT / "tools" / "ci" / "check_pr.py")
cp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cp)

failures = 0


def check(name, ok, detail=""):
    global failures
    print(f"  {'ok  ' if ok else 'FAIL'} {name}" + (f": {detail}" if detail and not ok else ""))
    failures += 0 if ok else 1


def gaps(body):
    return cp.ingenuity_gaps("# Report\n\n## Ingenuity\n\n" + body + "\n## Next\n")


def has(gap_list, words):
    return any(all(w in g for w in words) for g in gap_list)


print("ingenuity: form-filling fails")
form = gaps(
    "- **Reuse** — fullscreen transitions and ordinary window resizes use the same swapchain resize and resource lifetime code.\n"
    "- **Shortcut** — the monitor fills via a borderless window, so the display mode remains under the desktop compositor.\n"
    "- **How did they** — the room stays live as the camera output fills the monitor, then returns to the same placement.\n")
check("reuse without a `code` name", has(form, ["'reuse'", "code"]), form)
check("shortcut without where it breaks", has(form, ["'shortcut'", "breaks"]), form)
check("how-did-they without proof", has(form, ["'how did they'", "proof"]), form)

dup = gaps(
    "- **Reuse** — `meshcheck` contacts seed the physics joint graph for every piece of furniture in the flat.\n"
    "- **Shortcut** — fabric is a rounded box; it breaks when cushions should sag or deform under weight.\n"
    "- **How did they** — `interiortest` passes 255 checks over 23 chair parts and 37 declared joints.\n"
    "- **Reuse** — the pillow primitive can be reused for other soft props across the whole interior track.\n")
check("a question answered twice", has(dup, ["'reuse'", "2 times"]), dup)
check("missing section", cp.ingenuity_gaps("# Report\n\n## Restart point\n") == ["no '## Ingenuity' section"])
short = gaps("- **Reuse:** `x` here.\n- **Shortcut:** avoided.\n- **How did they:** 3 ms.\n")
check("one-line answers under 12 words", has(short, ["'reuse'", "12 words"]) and has(short, ["'shortcut'", "12 words"]), short)

print("ingenuity: evidence passes")
qa = gaps(
    "- **Reuse:** meshcheck's pieces and contacts are the seed of the physics joint graph. Get it with\n"
    "  `meshcheck --contacts out.json` (472 pieces and 899 contacts today).\n"
    "- **Shortcut:** I avoided AABB-only contact. Open edges are checked by samples, which breaks when an\n"
    "  omitted face is covered only along its rim.\n"
    "- **How did they:** a 0.3 s test turns \"you can see through the chair\" into a list with names and coordinates.\n")
check("multi-line answers with evidence", qa == [], qa)
honest = gaps(
    "- **Reuse** — F11 goes through the same `Renderer::Resize` path as an ordinary window resize, so there is one lifetime.\n"
    "- **Shortcut** — a borderless window instead of exclusive fullscreen; it breaks when a weak GPU needs a lower display mode.\n"
    "- **How did they** — nothing yet in this feature; follow-up: render scaling so 4K monitors keep the frame budget.\n")
check("honest 'nothing yet' with a follow-up", honest == [], honest)
plain_label = gaps(
    "Reuse: `StreetPlan` heights are analytic, so any system can ask the ground height at a point exactly.\n"
    "Shortcut: turning radii are derived, not sourced; the truck path breaks if the real radius exceeds 8 m.\n"
    "How did they: 19 storm inlets sit at the exact low points of the gutter profile and `streettest` checks it.\n")
check("labels without bullets or bold", plain_label == [], plain_label)

print("every track report")
import json  # noqa: E402
for name, track in json.loads((ROOT / "docs" / "tracks.json").read_text(encoding="utf-8"))["tracks"].items():
    report = track.get("report", "")
    if report.startswith("docs/agent-reports/"):
        path = ROOT / report
        g = cp.ingenuity_gaps(path.read_text(encoding="utf-8")) if path.is_file() else ["report missing"]
        check(f"{name}: {report}", g == [], "; ".join(g))

print("ini sections")
base = "[test.squaretest]\nargs = --x\nci = 1\n"
check("appending a commented section changes only it",
      cp.changed_sections(base, base + "\n; Owned by qa.\n[test.layoutcheck]\nci = 1\n") == ["test.layoutcheck"])
check("editing a key changes its section", cp.changed_sections(base, base.replace("--x", "--y")) == ["test.squaretest"])

print(f"check_pr_test: {'pass' if failures == 0 else 'FAIL'} ({failures} failing checks)")
sys.exit(1 if failures else 0)
