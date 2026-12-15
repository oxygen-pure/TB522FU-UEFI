#!/usr/bin/env python3
"""List or replace a file inside a FAT32 image without mounting.

Usage:
  fat32.py list <image>
  fat32.py replace <image> <path-in-image> <local-file>

The ESP of this device is FAT32 with 4096-byte sectors, so mtools/mount do
not work on it; this script parses the BPB and the FAT directly and rewrites
the file (new cluster chain, FAT copies, directory entry).
"""
import hashlib
import struct
import sys


class Fat32:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "r+b")
        self.f.seek(0)
        b = self.f.read(4096)
        assert b[510:512] == b"\x55\xaa", "no FAT boot signature"
        self.bps = struct.unpack_from("<H", b, 11)[0]
        self.spc = b[13]
        self.rsvd = struct.unpack_from("<H", b, 14)[0]
        self.nfats = b[16]
        self.fatsz = struct.unpack_from("<I", b, 36)[0]
        self.root = struct.unpack_from("<I", b, 44)[0]
        self.csize = self.bps * self.spc
        self.fat_off = self.rsvd * self.bps
        self.data_off = (self.rsvd + self.nfats * self.fatsz) * self.bps
        self.total = (self.fatsz * self.bps) // 4
        self.f.seek(self.fat_off)
        raw = self.f.read(self.fatsz * self.bps)
        self.fat = list(struct.unpack("<%dI" % (len(raw) // 4), raw))
        self.f.seek(0, 2)
        self.size = self.f.tell()

    def clus_off(self, c):
        return self.data_off + (c - 2) * self.csize

    def read_clus(self, c):
        self.f.seek(self.clus_off(c))
        return self.f.read(self.csize)

    def chain(self, start):
        out, c = [], start
        while 2 <= c < 0x0FFFFFF8 and len(out) < self.total:
            out.append(c)
            c = self.fat[c] & 0x0FFFFFFF
        return out

    @staticmethod
    def lfn_name(parts):
        """Reassemble a long file name from its 0x0F LFN entries."""
        chars = {}
        for seq, raw in parts:
            for i in range(13):
                code = struct.unpack_from("<H", raw, i * 2)[0]
                if code in (0x0000, 0xFFFF):
                    continue
                chars[(seq & 0x1F) - 1] = chars.get((seq & 0x1F) - 1, "") + chr(code)
        if not chars:
            return ""
        return "".join(chars.get(i, "") for i in range(max(chars) + 1))

    def dir_entries(self, cl):
        """Yield (dir_offset, entry, long_name) for one directory cluster chain."""
        lfn = []
        for c in self.chain(cl):
            data = self.read_clus(c)
            for o in range(0, len(data), 32):
                e = data[o:o + 32]
                if len(e) < 32 or e[0] == 0:
                    return
                if e[0] == 0xE5:
                    lfn = []
                    continue
                if e[11] == 0x0F:
                    lfn.append((e[0], e[1:11] + e[14:26] + e[28:32]))
                    continue
                yield c, o, e, self.lfn_name(lfn)
                lfn = []

    def walk(self, path):
        parts = [p for p in path.replace("\\", "/").split("/") if p]
        cur = self.root
        for idx, part in enumerate(parts):
            found = None
            for cl, o, e, longname in self.dir_entries(cur):
                name = e[0:8].decode("latin1").rstrip()
                ext = e[8:11].decode("latin1").rstrip()
                short = name + ("." + ext if ext else "")
                if part.upper() not in (short.upper(), longname.upper()):
                    continue
                first = (struct.unpack_from("<H", e, 20)[0] << 16) | \
                        struct.unpack_from("<H", e, 26)[0]
                size = struct.unpack_from("<I", e, 28)[0]
                found = (cl, o, first, size, e[11] & 0x10)
                break
            if not found:
                return None
            if idx < len(parts) - 1:
                if not found[4]:
                    return None
                cur = found[2]
            else:
                return found
        return None

    def list(self):
        def rec(cl, prefix):
            for c, o, e, longname in self.dir_entries(cl):
                name = e[0:8].decode("latin1").rstrip()
                ext = e[8:11].decode("latin1").rstrip()
                full = name + ("." + ext if ext else "")
                if full in (".", ".."):
                    continue
                first = (struct.unpack_from("<H", e, 20)[0] << 16) | \
                        struct.unpack_from("<H", e, 26)[0]
                size = struct.unpack_from("<I", e, 28)[0]
                isdir = bool(e[11] & 0x10)
                label = longname if longname else full
                print("%s%s%s  %d  cluster=%d%s" % (
                    prefix, label, "/" if isdir else "", size, first,
                    "" if label == full else "  [%s]" % full))
                if isdir:
                    rec(first, prefix + label + "/")
        rec(self.root, "/")

    def alloc(self, n):
        free = [i for i in range(2, self.total) if (self.fat[i] & 0x0FFFFFFF) == 0]
        if len(free) < n:
            raise SystemExit("not enough free clusters: need %d, have %d" % (n, len(free)))
        return free[:n]

    def write_fat(self):
        raw = struct.pack("<%dI" % len(self.fat), *self.fat)
        for i in range(self.nfats):
            self.f.seek(self.fat_off + i * self.fatsz * self.bps)
            self.f.write(raw)

    def replace(self, path, local):
        ent = self.walk(path)
        if not ent:
            raise SystemExit("not found in image: " + path)
        cl, off, first, size, isdir = ent
        if isdir:
            raise SystemExit("is a directory")
        data = open(local, "rb").read()
        n = (len(data) + self.csize - 1) // self.csize
        new = self.alloc(n) if n else []
        for i, c in enumerate(new):
            self.fat[c] = (new[i + 1] if i + 1 < n else 0x0FFFFFFF)
            chunk = data[i * self.csize:(i + 1) * self.csize]
            self.f.seek(self.clus_off(c))
            self.f.write(chunk + b"\0" * (self.csize - len(chunk)))
        for c in self.chain(first):
            self.fat[c] = 0
        # update directory entry: first cluster + size
        e = bytearray(self.read_clus(cl)[off:off + 32])
        struct.pack_into("<H", e, 20, (new[0] >> 16) if new else 0)
        struct.pack_into("<H", e, 26, (new[0] & 0xFFFF) if new else 0)
        struct.pack_into("<I", e, 28, len(data))
        self.f.seek(self.clus_off(cl) + off)
        self.f.write(e)
        self.write_fat()
        self.f.flush()
        # verify
        ent2 = self.walk(path)
        out = b""
        for c in self.chain(ent2[2]):
            out += self.read_clus(c)
        out = out[:len(data)]
        if hashlib.sha256(out).digest() != hashlib.sha256(data).digest():
            raise SystemExit("verify FAILED after replace")
        print("replaced %s: %d B, %d clusters (old chain %d)" % (path, len(data), n, len(self.chain(first)) if first else 0))


if __name__ == "__main__":
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    img = sys.argv[2]
    fs = Fat32(img)
    cmd = sys.argv[1]
    if cmd == "list":
        fs.list()
    elif cmd == "replace":
        fs.replace(sys.argv[3], sys.argv[4])
    elif cmd == "extract":
        ent = fs.walk(sys.argv[3])
        if not ent:
            raise SystemExit("not found in image: " + sys.argv[3])
        first, size = ent[2], ent[3]
        out = b""
        for c in fs.chain(first):
            out += fs.read_clus(c)
        out = out[:size]
        open(sys.argv[4], "wb").write(out)
        print("extracted %s: %d B" % (sys.argv[3], len(out)))
    else:
        raise SystemExit("unknown command")
