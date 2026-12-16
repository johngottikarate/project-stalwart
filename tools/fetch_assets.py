"""Download the third-party CC0 textures and sky listed in assets/manifest.json.

The files are not kept in git. Run from anywhere (Python 3 standard library only):

    python -I tools/fetch_assets.py            # download what is missing or damaged
    python -I tools/fetch_assets.py --check    # only verify, download nothing

Each file is checked against the MD5 recorded in the manifest. Only https://dl.polyhaven.org/
URLs are accepted. Files that already match are left alone.
"""
import hashlib
import json
import os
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


def main():
    check_only = "--check" in sys.argv[1:]
    with open(os.path.join(ROOT, "assets", "manifest.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    bad = 0
    for item in manifest["files"]:
        path = os.path.join(ROOT, *item["path"].split("/"))
        if os.path.isfile(path) and md5_of(path) == item["md5"]:
            print("ok      ", item["path"])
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
