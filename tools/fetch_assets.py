"""Download the third-party CC0 textures and sky listed in assets/manifest.json.

The files are not kept in git. Run from anywhere (Python 3 standard library only):

    python -I tools/fetch_assets.py            # download what is missing or damaged
    python -I tools/fetch_assets.py --check    # only verify, download nothing
    python -I tools/fetch_assets.py --record-headers   # after adding files: write each one's image size
        [--assets-root DIR]   # read the images from another checkout (a worktree has none)

Each file is checked against the MD5 recorded in the manifest. Only https://dl.polyhaven.org/
URLs are accepted. Files that already match are left alone. An entry with "made_by" instead of
"url" is made by a tool from a source the owner downloads by hand; its "how" says the steps.

Every image also records its header (width, height, and for PNG the bit depth and colour type),
so tools/assetcheck can replay startup's file checks in CI, where the assets are not present.
"""
import hashlib
import json
import os
import struct
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ALLOWED_PREFIX = "https://dl.polyhaven.org/"


def md5_of(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def image_header(path):
    """(width, height, bits, colour type) from a PNG's IHDR, (width, height, None, None) from a Radiance .hdr."""
    with open(path, "rb") as f:
        head = f.read(4096)
    if head[:8] == b"\x89PNG\r\n\x1a\n" and head[12:16] == b"IHDR":
        width, height = struct.unpack(">II", head[16:24])
        return width, height, head[24], head[25]
    if head.startswith(b"#?"):
        text = head.decode("latin-1")
        for line in text.split("\n")[1:]:
            parts = line.split()
            if len(parts) == 4 and parts[0] in ("-Y", "+Y") and parts[2] in ("+X", "-X"):
                return int(parts[3]), int(parts[1]), None, None
    raise ValueError(f"not a PNG or Radiance HDR: {path}")


def record_headers(manifest, assets_root):
    """Writes each present, verified image's header into its manifest entry. Returns the number of files not verified."""
    bad = 0
    for item in manifest["files"]:
        path = os.path.join(assets_root, *item["path"].split("/"))
        if not (os.path.isfile(path) and md5_of(path) == item["md5"]):
            print("SKIPPED (missing or damaged)", item["path"])
            bad += 1
            continue
        width, height, bits, colour = image_header(path)
        item["width"], item["height"] = width, height
        if bits is not None:
            item["bits"], item["color_type"] = bits, colour
        print(f"header   {item['path']}: {width}x{height}" + (f", {bits}-bit, colour type {colour}" if bits else ""))
    with open(os.path.join(ROOT, "assets", "manifest.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, indent=2, ensure_ascii=False)
        f.write("\n")
    return bad


def main():
    check_only = "--check" in sys.argv[1:]
    with open(os.path.join(ROOT, "assets", "manifest.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    if "--record-headers" in sys.argv[1:]:
        args = sys.argv[1:]
        assets_root = args[args.index("--assets-root") + 1] if "--assets-root" in args else ROOT
        bad = record_headers(manifest, os.path.abspath(assets_root))
        print(f"{bad} file(s) skipped" if bad else "headers recorded for every file")
        return 1 if bad else 0
    bad = 0
    for item in manifest["files"]:
        path = os.path.join(ROOT, *item["path"].split("/"))
        if os.path.isfile(path) and md5_of(path) == item["md5"]:
            print("ok      ", item["path"])
            continue
        if "made_by" in item:
            print("MAKE    ", item["path"], "-", item["how"])
            bad += 1
            continue
        if check_only:
            print("MISSING " if not os.path.isfile(path) else "DAMAGED ", item["path"])
            bad += 1
            continue
        if not item["url"].startswith(ALLOWED_PREFIX):
            print("REFUSED (unexpected host)", item["url"])
            bad += 1
            continue
        print("get     ", item["path"], f"({item['size'] / 1e6:.1f} MB)")
        req = urllib.request.Request(item["url"], headers={"User-Agent": "stalwart-asset-fetch/1.0"})
        with urllib.request.urlopen(req, timeout=300) as r:
            data = r.read()
        if hashlib.md5(data).hexdigest() != item["md5"]:
            print("FAILED checksum", item["path"])
            bad += 1
            continue
        os.makedirs(os.path.dirname(path), exist_ok=True)
        tmp = path + ".part"
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
    if bad:
        print(f"{bad} file(s) not OK")
        return 1
    print("all assets present and verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
