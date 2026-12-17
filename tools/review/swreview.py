"""Shared helpers for the Stalwart review tools (standard library only, run the tools with ``python -I``).

- ``Ini``: the same INI dialect as ``src/config.cpp`` (``;`` or ``#`` comments, ``[section]``, ``key = value``).
- ``render``: one hidden-window capture through the engine's inspection options, with the log kept per capture.
- ``parse_log``: per-pass CPU/GPU milliseconds and scene statistics from ``stalwart.log``.
- ``read_png`` / ``write_png``: 8-bit greyscale/RGB/RGBA PNG decoding and RGB encoding with zlib.
- ``Camera``: the engine's camera (``XMMatrixLookAtLH`` + ``XMMatrixPerspectiveFovLH``, +Y up) for projecting points.
"""

from __future__ import annotations

import hashlib
import json
import math
import re
import shutil
import struct
import subprocess
import zlib
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


# --------------------------------------------------------------------------------------------- INI
class Ini:
    """Reader for data/scene.cfg and data/realism_limits.cfg, matching sw::Config (last duplicate key wins)."""

    def __init__(self, path: Path):
        self.path = Path(path)
        self.sections: list[tuple[str, list[tuple[str, str]]]] = [("", [])]
        for number, raw in enumerate(self.path.read_text(encoding="utf-8").splitlines(), 1):
            line = re.split(r"[;#]", raw, maxsplit=1)[0].strip()
            if not line:
                continue
            if line.startswith("["):
                if not line.endswith("]"):
                    raise ValueError(f"{path}:{number}: bad section")
                self.sections.append((line[1:-1].strip(), []))
                continue
            if "=" not in line:
                raise ValueError(f"{path}:{number}: expected key = value")
            key, value = line.split("=", 1)
            self.sections[-1][1].append((key.strip(), value.strip()))

    def get(self, section: str, key: str, default=None):
        for name, kv in self.sections:
            if name == section:
                for k, v in reversed(kv):
                    if k == key:
                        return v
        return default

    def num(self, section: str, key: str, default: float = 0.0) -> float:
        v = self.get(section, key)
        return float(v) if v is not None else default

    def int(self, section: str, key: str, default: int = 0) -> int:
        v = self.get(section, key)
        return int(float(v)) if v is not None else default

    def floats(self, section: str, key: str) -> list[float]:
        v = self.get(section, key)
        return [float(x) for x in v.split(",") if x.strip()] if v else []

    def with_prefix(self, prefix: str) -> list[str]:
        return [name for name, _ in self.sections if name.startswith(prefix)]


# --------------------------------------------------------------------------------------------- engine
@dataclass
class Capture:
    name: str
    png: Path
    args: list[str]
    seconds: float = 0.0
    sha256: str = ""
    log: dict = field(default_factory=dict)


def load_capture(png: Path, args: list[str]) -> Capture:
    """A capture rendered earlier (PNG plus its kept log), for re-analysis without rendering."""
    data = Path(png).read_bytes()
    cap = Capture(Path(png).stem, Path(png), args, 0.0, hashlib.sha256(data).hexdigest())
    log = Path(png).with_suffix(".log")
    cap.log = parse_log(log.read_text(encoding="utf-8", errors="replace")) if log.exists() else {}
    return cap


def find_exe(build: str | None) -> Path:
    candidates = [Path(build)] if build else [ROOT / "build-qa", ROOT / "build-resume", ROOT / "build"]
    for c in candidates:
        exe = c if c.suffix == ".exe" else c / "stalwart.exe"
        if exe.exists():
            return exe.resolve()
    raise SystemExit(f"stalwart.exe not found in {', '.join(str(c) for c in candidates)}")


def render(exe: Path, out_png: Path, args: list[str], width: int, height: int, warmup: int,
           timeout: float = 120.0) -> Capture:
    """Render one frame. The engine is a GUI app; subprocess waits for it and returns its exit code."""
    import time

    out_png.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(exe), *args, "--out", str(out_png), "--width", str(width), "--height", str(height),
           "--warmup", str(warmup)]
    t0 = time.perf_counter()
    result = subprocess.run(cmd, cwd=exe.parent, capture_output=True, text=True, timeout=timeout)
    seconds = time.perf_counter() - t0
    log_path = exe.parent / "stalwart.log"
    if result.returncode != 0:
        tail = log_path.read_text(encoding="utf-8", errors="replace")[-2000:] if log_path.exists() else ""
        raise RuntimeError(f"stalwart.exe failed ({result.returncode}): {' '.join(cmd)}\n{result.stderr}\n{tail}")
    data = out_png.read_bytes()
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise RuntimeError(f"not a PNG: {out_png}")
    kept_log = out_png.with_suffix(".log")
    shutil.copyfile(log_path, kept_log)
    cap = Capture(out_png.stem, out_png, args, seconds, hashlib.sha256(data).hexdigest())
    cap.log = parse_log(kept_log.read_text(encoding="utf-8", errors="replace"))
    return cap


_PASS = re.compile(r"^\[\s*[\d.]+\]\s+(\S.*?)\s+CPU ([\d.]+)\s+GPU ([\d.]+|unavailable)\s*$")


def parse_log(text: str) -> dict:
    """Per-pass CPU/GPU ms of the last 'Render pass averages' block plus scene and adapter facts."""
    out: dict = {"passes": {}, "frames": 0}
    for line in text.splitlines():
        if "Render pass averages" in line:
            out["passes"] = {}
            m = re.search(r"\((\d+) sampled frames", line)
            out["frames"] = int(m.group(1)) if m else 0
            continue
        m = _PASS.match(line)
        if m:
            gpu = None if m.group(3) == "unavailable" else float(m.group(3))
            out["passes"][m.group(1)] = {"cpu": float(m.group(2)), "gpu": gpu}
            continue
        m = re.search(r"CPU frame submission ([\d.]+) ms/frame", line)
        if m:
            out["cpu_frame_ms"] = float(m.group(1))
        m = re.search(r"BuildScene: (\d+) vertices, (\d+) triangles, (\d+) lights, (\d+) markers in (\d+) ms", line)
        if m:
            out["scene"] = {"vertices": int(m.group(1)), "triangles": int(m.group(2)), "lights": int(m.group(3)),
                            "markers": int(m.group(4)), "build_ms": int(m.group(5))}
        m = re.search(r"adapter: (.+?), (\d+) MB VRAM", line)
        if m:
            out["adapter"] = m.group(1)
        m = re.search(r"startup complete in (\d+) ms", line)
        if m:
            out["startup_ms"] = int(m.group(1))
    return out


# --------------------------------------------------------------------------------------------- PNG
def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png(path: Path, max_rows: int | None = None):
    """Returns (width, height, channels, rows) with rows as bytearrays of width*channels 8-bit samples."""
    data = Path(path).read_bytes()
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"{path}: not a PNG")
    pos, idat = 8, []
    width = height = depth = ctype = interlace = 0
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    if depth != 8 or interlace or ctype not in (0, 2, 6):
        raise ValueError(f"{path}: only 8-bit non-interlaced grey/RGB/RGBA PNGs are supported")
    ch = {0: 1, 2: 3, 6: 4}[ctype]
    raw = zlib.decompress(b"".join(idat))
    stride = width * ch
    rows, prev = [], bytearray(stride)
    nrows = height if max_rows is None else min(height, max_rows)
    for y in range(nrows):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if f == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                left = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                if i >= ch:
                    line[i] = (line[i] + _paeth(line[i - ch], prev[i], prev[i - ch])) & 255
                else:
                    line[i] = (line[i] + prev[i]) & 255
        rows.append(line)
        prev = line
    return width, height, ch, rows


def write_png(path: Path, width: int, height: int, rgb_rows) -> None:
    """Writes 8-bit RGB rows (bytes-like of width*3) as a PNG with filter 0."""
    raw = b"".join(b"\x00" + bytes(r) for r in rgb_rows)

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def luma(rows, ch: int, width: int, step: int = 1) -> list[list[float]]:
    """Rec.709 luma (0-255) of every step-th pixel of every step-th row."""
    out = []
    for r in rows[::step]:
        out.append([0.2126 * r[i] + 0.7152 * r[i + 1] + 0.0722 * r[i + 2] if ch >= 3 else float(r[i])
                    for i in range(0, width * ch, ch * step)])
    return out


# --------------------------------------------------------------------------------------------- camera
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _norm(a):
    length = math.sqrt(_dot(a, a))
    return (a[0] / length, a[1] / length, a[2] / length)


@dataclass
class Camera:
    eye: tuple
    target: tuple
    fov: float = 50.0

    def arg(self) -> str:
        return ",".join(f"{v:.4f}" for v in (*self.eye, *self.target)) + f",{self.fov:g}"

    def project(self, p, width: int, height: int):
        """World point -> (x, y) pixel and view depth, the same as the engine's view-projection."""
        z = _norm(_sub(self.target, self.eye))
        x = _norm(_cross((0.0, 1.0, 0.0), z))
        y = _cross(z, x)
        d = _sub(p, self.eye)
        vx, vy, vz = _dot(d, x), _dot(d, y), _dot(d, z)
        f = 1.0 / math.tan(math.radians(self.fov) / 2)
        ndc_x = f * vx / ((width / height) * vz)
        ndc_y = f * vy / vz
        return ((ndc_x + 1) * 0.5 * width, (1 - ndc_y) * 0.5 * height, vz)


def save_json(path: Path, obj) -> None:
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text(json.dumps(obj, indent=2, sort_keys=True) + "\n", encoding="utf-8")
