"""Check that the same Director shot renders identically at different warm-up counts."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile


def capture(exe, output, warmup):
    subprocess.run(
        [
            str(exe), "--shot", "2", "--time", "10.5", "--width", "1280",
            "--height", "720", "--warmup", str(warmup), "--out", str(output),
        ],
        cwd=exe.parent,
        check=True,
        timeout=60,
    )
    image = output.read_bytes()
    if not image.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"Expected a PNG image at {output}")
    return hashlib.sha256(image).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path, help="Path to the built stalwart.exe")
    args = parser.parse_args()
    exe = args.executable.resolve(strict=True)
    output_dir = Path(tempfile.mkdtemp(prefix="render-test-", dir=exe.parent))
    first = capture(exe, output_dir / "warmup-2.png", 2)
    second = capture(exe, output_dir / "warmup-5.png", 5)
    print(f"Captures: {output_dir}")
    if first != second:
        parser.exit(1, f"Different PNGs at the same scene time: {first} and {second}\n")
    print(f"Fixed-time render is identical with 2 and 5 warm-up frames: {first}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
