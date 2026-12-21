#!/usr/bin/env python3
"""Replace a file in a FAT32 ESP image, freeing the old chain before allocating.

The stock tools/fat32.py replace() allocates the new chain before freeing the
old one; replacing the ~700 MB /sources/boot.wim needs the old clusters first.
This script reuses tools/fat32.py's parser and verifies the readback SHA-256.

Usage: fat32_replace_first.py <image> <path-in-image> <local-file>
"""
import hashlib
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(REPO / "tools"))
from fat32 import Fat32  # noqa: E402


def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: fat32_replace_first.py <image> <path-in-image> <local-file>")
    img, path, local = sys.argv[1:4]
    fs = Fat32(img)
    ent = fs.walk(path)
    if not ent:
        raise SystemExit("not found in image: " + path)
    cl, off, first, size, isdir = ent
    if isdir:
        raise SystemExit("is a directory: " + path)
    data = Path(local).read_bytes()
    n = (len(data) + fs.csize - 1) // fs.csize

    old = fs.chain(first) if first >= 2 else []
    for c in old:
        fs.fat[c] = 0

    new = fs.alloc(n) if n else []
    for i, c in enumerate(new):
        fs.fat[c] = new[i + 1] if i + 1 < n else 0x0FFFFFFF
        chunk = data[i * fs.csize:(i + 1) * fs.csize]
        fs.f.seek(fs.clus_off(c))
        fs.f.write(chunk + b"\0" * (fs.csize - len(chunk)))

    e = bytearray(fs.read_clus(cl)[off:off + 32])
    struct.pack_into("<H", e, 20, (new[0] >> 16) if new else 0)
    struct.pack_into("<H", e, 26, (new[0] & 0xFFFF) if new else 0)
    struct.pack_into("<I", e, 28, len(data))
    fs.f.seek(fs.clus_off(cl) + off)
    fs.f.write(e)
    fs.write_fat()
    fs.f.flush()

    ent2 = fs.walk(path)
    out = b""
    for c in fs.chain(ent2[2]):
        out += fs.read_clus(c)
    out = out[:ent2[3]]
    if hashlib.sha256(out).digest() != hashlib.sha256(data).digest():
        raise SystemExit("verify FAILED after replace")
    print("replaced %s: %d B, %d clusters (old chain freed: %d)" %
          (path, len(data), n, len(old)))


if __name__ == "__main__":
    main()
