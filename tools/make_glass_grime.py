"""make_glass_grime.py - turn ambientCG SurfaceImperfections008 into texture set 21 (TEXSET_GLASS_GRIME).

ambientCG ships the glass grime overlay as Color, NormalGL and Opacity maps; a [textures] set wants
<name>_diff_2k.png, <name>_nor_gl_2k.png, <name>_arm_2k.png and an optional <name>_disp_2k.png. Rather than repack
channels, the files map one to one:

    Color    -> glass_imperfections_diff_2k.png    (dust colour)
    NormalGL -> glass_imperfections_nor_gl_2k.png  (cached as BC5 like every scan normal)
    Opacity  -> glass_imperfections_disp_2k.png    (the grime mask: the height slot, so it is cached as BC4 and read
                                                     with TexSetHeight(TEXSET_GLASS_GRIME, uv))
    (none)   -> glass_imperfections_arm_2k.png     (written here: flat AO 1, roughness 0.5, metal 0; ShadeGlass takes
                                                     its roughness from the mask, not from this map)

Run once after unpacking the archive (assets/third_party/polyhaven/CREDITS.md says how):

    python -I tools/make_glass_grime.py [--root <checkout>]

Standard library only. It copies and writes; it never deletes anything.
"""

import argparse
import pathlib
import shutil
import struct
import sys
import zlib

SRC = pathlib.Path("assets/third_party/ambientcg/SurfaceImperfections008")
DST = pathlib.Path("assets/third_party/ambientcg/glass_imperfections")
NAME = "glass_imperfections"
COPIES = {"Color": "diff", "NormalGL": "nor_gl", "Opacity": "disp"}
SIZE = 2048
ARM = bytes((255, 128, 0))   # AO 1, roughness ~0.5, metal 0


def png_rgb(width, height, rgb):
    """A flat RGB8 PNG: every row is filter 0 plus the same pixels, so it compresses to a few kilobytes."""
    row = b"\x00" + rgb * width
    raw = zlib.compress(row * height, 9)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", raw) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=str(pathlib.Path(__file__).resolve().parents[1]))
    a = ap.parse_args()
    root = pathlib.Path(a.root)
    src, dst = root / SRC, root / DST
    missing = [k for k in COPIES if not (src / f"SurfaceImperfections008_2K-PNG_{k}.png").exists()]
    if missing:
        print(f"make_glass_grime: missing {', '.join(missing)} in {src} (unpack SurfaceImperfections008_2K-PNG.zip first)")
        return 1
    dst.mkdir(parents=True, exist_ok=True)
    for k, slot in COPIES.items():
        shutil.copyfile(src / f"SurfaceImperfections008_2K-PNG_{k}.png", dst / f"{NAME}_{slot}_2k.png")
    (dst / f"{NAME}_arm_2k.png").write_bytes(png_rgb(SIZE, SIZE, ARM))
    print(f"make_glass_grime: wrote {NAME}_{{diff,nor_gl,disp,arm}}_2k.png to {DST.as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
