#!/usr/bin/env python3
"""Replace/extract files in the 4K-sector FAT32 ESP image, extending chains.

Extends tools/fat32.py with an in-place replace_extend() that reuses the old
cluster chain and only allocates extra clusters, so a 615 MB boot.wim can be
replaced with a larger WIM inside a 1 GiB ESP without needing a second copy.

Usage:
  fat32_ext.py list <img>
  fat32_ext.py extract <img> <path-in-image> <local-out>
  fat32_ext.py replace <img> <path-in-image> <local-file>
"""
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "..", "..", "..", "tools"))
from fat32 import Fat32  # noqa: E402


class Fat32Ext(Fat32):
    def replace_extend(self, path, local):
        ent = self.walk(path)
        if not ent:
            raise SystemExit("not found in image: " + path)
        cl, off, first, size, isdir = ent
        if isdir:
            raise SystemExit("is a directory")
        data = open(local, "rb").read()
        n = (len(data) + self.csize - 1) // self.csize
        old = self.chain(first) if first else []
        if n <= len(old):
            chain = old[:n]
            for c in old[n:]:
                self.fat[c] = 0
            if n == 0:
                first = 0
        else:
            need = n - len(old)
            extra = self.alloc(need)
            chain = old + extra
            first = chain[0]
        if n:
            for i, c in enumerate(chain):
                self.fat[c] = (chain[i + 1] if i + 1 < n else 0x0FFFFFFF)
                chunk = data[i * self.csize:(i + 1) * self.csize]
                self.f.seek(self.clus_off(c))
                self.f.write(chunk + b"\0" * (self.csize - len(chunk)))
        e = bytearray(self.read_clus(cl)[off:off + 32])
        struct.pack_into("<H", e, 20, (first >> 16) if first else 0)
        struct.pack_into("<H", e, 26, (first & 0xFFFF) if first else 0)
        struct.pack_into("<I", e, 28, len(data))
        self.f.seek(self.clus_off(cl) + off)
        self.f.write(e)
        self.write_fat()
        self.f.flush()
        ent2 = self.walk(path)
        if not ent2:
            raise SystemExit("verify FAILED: entry vanished after replace")
        h = hashlib.sha256()
        remain = len(data)
        for c in self.chain(ent2[2]):
            chunk = self.read_clus(c)
            if remain <= len(chunk):
                h.update(chunk[:remain])
                remain = 0
                break
            h.update(chunk)
            remain -= len(chunk)
        if remain or h.hexdigest() != hashlib.sha256(data).hexdigest():
            raise SystemExit("verify FAILED after replace_extend")
        print("replaced-extend %s: %d B, %d clusters (old chain %d)" %
              (path, len(data), n, len(old)))


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    fs = Fat32Ext(sys.argv[2])
    if cmd == "list":
        fs.list()
    elif cmd == "replace":
        if len(sys.argv) != 5:
            raise SystemExit("usage: fat32_ext.py replace <img> <path> <file>")
        fs.replace_extend(sys.argv[3], sys.argv[4])
    elif cmd == "extract":
        if len(sys.argv) != 5:
            raise SystemExit("usage: fat32_ext.py extract <img> <path> <out>")
        ent = fs.walk(sys.argv[3])
        if not ent:
            raise SystemExit("not found in image: " + sys.argv[3])
        with open(sys.argv[4], "wb") as fout:
            remain = ent[3]
            for c in fs.chain(ent[2]):
                chunk = fs.read_clus(c)
                if remain <= len(chunk):
                    fout.write(chunk[:remain])
                    remain = 0
                    break
                fout.write(chunk)
                remain -= len(chunk)
            print("extracted %d" % (ent[3] - remain))
    else:
        raise SystemExit("unknown cmd: " + cmd)


if __name__ == "__main__":
    main()