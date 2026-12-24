#!/usr/bin/env python3
"""List or replace a file inside a FAT32 image without mounting.

Usage:
  fat32.py list <image>
  fat32.py extract <image> <path-in-image> <local-file>
  fat32.py replace <image> <path-in-image> <local-file>
  fat32.py add <image> <path-in-image> <local-file>
  fat32.py mkdir <image> <path-in-image>
  fat32.py copy-tree <image> <local-dir> <path-in-image>

The ESP of this device is FAT32 with 4096-byte sectors, so mtools/mount do
not work on it; this script parses the BPB and the FAT directly and rewrites
files/directories (new cluster chain, FAT copies, VFAT long-name entries).
"""
import hashlib
import os
import struct
import sys
import time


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
        self.max_cluster = min(self.total, (self.size - self.data_off) // self.csize + 2)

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
        free = [i for i in range(2, self.max_cluster) if (self.fat[i] & 0x0FFFFFFF) == 0]
        if len(free) < n:
            raise SystemExit("not enough free clusters: need %d, have %d" % (n, len(free)))
        return free[:n]

    def write_fat(self):
        raw = struct.pack("<%dI" % len(self.fat), *self.fat)
        for i in range(self.nfats):
            self.f.seek(self.fat_off + i * self.fatsz * self.bps)
            self.f.write(raw)
        # Update FSInfo free-cluster count when the FSInfo sector is present.
        self.f.seek(48)
        fsinfo_sec = struct.unpack("<H", self.f.read(2))[0]
        if fsinfo_sec:
            off = fsinfo_sec * self.bps
            self.f.seek(off)
            fs = bytearray(self.f.read(512))
            if len(fs) == 512 and fs[0:4] == b"RRaA" and fs[484:488] == b"rrAa":
                free = sum(1 for x in self.fat[2:self.max_cluster] if (x & 0x0FFFFFFF) == 0)
                first_free = next((i for i in range(2, self.max_cluster) if (self.fat[i] & 0x0FFFFFFF) == 0), 0xFFFFFFFF)
                struct.pack_into("<I", fs, 488, free)
                struct.pack_into("<I", fs, 492, first_free)
                self.f.seek(off)
                self.f.write(fs)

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
        chunks = []
        for c in self.chain(ent2[2]):
            chunks.append(self.read_clus(c))
        out = b"".join(chunks)[:len(data)]
        if hashlib.sha256(out).digest() != hashlib.sha256(data).digest():
            raise SystemExit("verify FAILED after replace")
        print("replaced %s: %d B, %d clusters (old chain %d)" % (path, len(data), n, len(self.chain(first)) if first else 0))

    # --- directory/file creation (VFAT LFN + 8.3 short names) ---

    @staticmethod
    def _short_ok(text, maxlen):
        allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()_-@^`{}~"
        return 1 <= len(text) <= maxlen and all(c in allowed for c in text)

    def _short_name(self, name, used):
        if "." in name[1:]:
            base, ext = name.rsplit(".", 1)
        else:
            base, ext = name, ""
        ub, ue = base.upper(), ext.upper()
        if (ub and self._short_ok(ub, 8) and (ue == "" or self._short_ok(ue, 3))
                and not name.startswith(".")):
            short = ub + (("." + ue) if ue else "")
            if short not in used:
                return ub.ljust(8).encode("ascii") + ue.ljust(3).encode("ascii"), short
        sb = "".join(c for c in ub if c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()_-@^`{}~")
        se = "".join(c for c in ue if c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()_-@^`{}~")[:3]
        if not sb:
            sb = "FILE"
        for n in range(1, 10000):
            suffix = "~%d" % n
            b = sb[:max(1, 8 - len(suffix))] + suffix
            short = b + (("." + se) if se else "")
            if short not in used:
                return b.ljust(8).encode("ascii") + se.ljust(3).encode("ascii"), short
        raise SystemExit("cannot allocate 8.3 short name for " + name)

    @staticmethod
    def _lfn_checksum(short11):
        c = 0
        for b in short11:
            c = (((c & 1) << 7) + (c >> 1) + b) & 0xFF
        return c

    @staticmethod
    def _lfn_entries(name, short11):
        chars = [ord(ch) for ch in name]
        if len(chars) > 255:
            raise SystemExit("name too long: " + name)
        chars.append(0)  # terminator
        if len(chars) % 13:
            chars.extend([0xFFFF] * (13 - (len(chars) % 13)))
        total = len(chars) // 13
        ck = Fat32._lfn_checksum(short11)
        out = []
        for seq in range(total, 0, -1):
            chunk = chars[(seq - 1) * 13:seq * 13]
            raw = b"".join(struct.pack("<H", c) for c in chunk)
            e = bytearray(32)
            e[0] = seq | (0x40 if seq == total else 0)
            e[1:11] = raw[0:10]
            e[11] = 0x0F
            e[12] = 0
            e[13] = ck
            e[14:26] = raw[10:22]
            e[26:28] = b"\0\0"
            e[28:32] = raw[22:26]
            out.append(bytes(e))
        return out

    def _find_in_dir(self, dir_cl, name):
        up = name.upper()
        for cl, o, e, longname in self.dir_entries(dir_cl):
            short = e[0:8].decode("latin1").rstrip() + (
                "." + e[8:11].decode("latin1").rstrip() if e[8:11].strip() else "")
            if up == short.upper() or (longname and up == longname.upper()):
                first = (struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0]
                size = struct.unpack_from("<I", e, 28)[0]
                return cl, o, first, size, bool(e[11] & 0x10)
        return None

    def _dir_cluster(self, path):
        cur = self.root
        for part in [p for p in path.replace("\\", "/").split("/") if p]:
            ent = self._find_in_dir(cur, part)
            if not ent:
                raise SystemExit("path component not found: " + part)
            if not ent[4]:
                raise SystemExit("not a directory: " + part)
            cur = ent[2]
        return cur

    def _alloc_chain(self, n, zero=False):
        if n <= 0:
            return []
        cl = self.alloc(n)
        for i, c in enumerate(cl):
            self.fat[c] = (cl[i + 1] if i + 1 < n else 0x0FFFFFFF)
            if zero:
                self.f.seek(self.clus_off(c))
                self.f.write(b"\0" * self.csize)
        return cl

    def _dir_slots(self, dir_cl, count):
        """Return count contiguous free logical directory slots, growing dir if needed."""
        def collect():
            slots = []
            end_seen = False
            for c in self.chain(dir_cl):
                self.f.seek(self.clus_off(c))
                data = self.f.read(self.csize)
                for o in range(0, self.csize, 32):
                    e = data[o:o + 32]
                    if end_seen or e[0] in (0x00, 0xE5):
                        slots.append((c, o))
                        if e[0] == 0x00:
                            end_seen = True
            return slots
        while True:
            slots = collect()
            for i in range(0, max(0, len(slots) - count + 1)):
                chunk = slots[i:i + count]
                # verify logical contiguity (next slot is same cluster +32 or next cluster offset 0)
                ok = True
                for a, b in zip(chunk, chunk[1:]):
                    if not ((a[0] == b[0] and b[1] == a[1] + 32) or (b[1] == 0 and b[0] != a[0])):
                        ok = False
                        break
                if ok:
                    # ensure one terminator slot exists after the run
                    nxt = slots[i + count] if i + count < len(slots) else None
                    if nxt is None:
                        nc = self._alloc_chain(1, zero=True)[0]
                        last = self.chain(dir_cl)[-1]
                        self.fat[last] = nc
                    return chunk
            # no room: add a zeroed cluster to the directory chain
            nc = self._alloc_chain(1, zero=True)[0]
            last = self.chain(dir_cl)[-1]
            self.fat[last] = nc

    def _write_slots(self, slots, entries):
        for (cl, o), raw in zip(slots, entries):
            self.f.seek(self.clus_off(cl) + o)
            self.f.write(raw)

    def _make_short_entry(self, short11, attr, first_cluster, size, ts=None):
        if ts is None:
            ts = time.time()
        t = time.localtime(ts)
        year = max(1980, min(2107, t.tm_year))
        date = ((year - 1980) << 9) | (t.tm_mon << 5) | t.tm_mday
        tm = (t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec // 2)
        e = bytearray(32)
        e[0:11] = short11
        e[11] = attr
        e[12] = 0
        e[13] = 0
        struct.pack_into("<H", e, 14, 0)
        struct.pack_into("<H", e, 16, tm)
        struct.pack_into("<H", e, 18, date)
        struct.pack_into("<H", e, 20, (first_cluster >> 16) & 0xFFFF)
        struct.pack_into("<H", e, 22, tm)
        struct.pack_into("<H", e, 24, date)
        struct.pack_into("<H", e, 26, first_cluster & 0xFFFF)
        struct.pack_into("<I", e, 28, size)
        return bytes(e)

    def _create_entry(self, dir_cl, name, attr, first_cluster, size):
        ex = self._find_in_dir(dir_cl, name)
        if ex:
            raise SystemExit("entry already exists: " + name)
        used = set()
        for cl, o, e, longname in self.dir_entries(dir_cl):
            used.add((e[0:8].decode("latin1").rstrip() + "." + e[8:11].decode("latin1").rstrip()).upper())
        short11, short_disp = self._short_name(name, used)
        entries = []
        if name != short_disp or name != name.upper():
            entries.extend(self._lfn_entries(name, short11))
        entries.append(self._make_short_entry(short11, attr, first_cluster, size))
        slots = self._dir_slots(dir_cl, len(entries))
        self._write_slots(slots, entries)

    def mkdir(self, path):
        parts = [p for p in path.replace("\\", "/").split("/") if p]
        cur = self.root
        for part in parts:
            ent = self._find_in_dir(cur, part)
            if ent:
                if not ent[4]:
                    raise SystemExit("exists as file: " + part)
                cur = ent[2]
            else:
                cl = self._alloc_chain(1, zero=True)[0]
                dot = self._make_short_entry(b".          ", 0x10, cl, 0)
                dotdot = self._make_short_entry(b"..         ", 0x10,
                                                0 if cur == self.root else cur, 0)
                self.f.seek(self.clus_off(cl))
                self.f.write(dot + dotdot)
                self._create_entry(cur, part, 0x10, cl, 0)
                cur = cl
        self.write_fat()
        self.f.flush()
        os.fsync(self.f.fileno())

    def _read_file(self, path):
        ent = self.walk(path)
        if not ent:
            raise SystemExit("not found in image: " + path)
        if ent[4]:
            raise SystemExit("is a directory: " + path)
        chunks = [self.read_clus(c) for c in self.chain(ent[2])]
        return b"".join(chunks)[:ent[3]]

    def add(self, path, local):
        path = "/" + path.replace("\\", "/").strip("/")
        if self.walk(path):
            self.replace(path, local)
            return
        parent, name = path.rsplit("/", 1)
        dir_cl = self._dir_cluster(parent)
        data = open(local, "rb").read()
        n = (len(data) + self.csize - 1) // self.csize
        chain = self._alloc_chain(n) if n else []
        for i, c in enumerate(chain):
            chunk = data[i * self.csize:(i + 1) * self.csize]
            self.f.seek(self.clus_off(c))
            self.f.write(chunk + b"\0" * (self.csize - len(chunk)))
        self._create_entry(dir_cl, name, 0x20, chain[0] if chain else 0, len(data))
        self.write_fat()
        self.f.flush()
        os.fsync(self.f.fileno())
        out = self._read_file(path)
        if hashlib.sha256(out).digest() != hashlib.sha256(data).digest():
            raise SystemExit("verify FAILED after add: " + path)
        print("added %s: %d B, %d clusters" % (path, len(data), n))

    def copy_tree(self, local_dir, dest_dir):
        dest_dir = "/" + dest_dir.replace("\\", "/").strip("/")
        self.mkdir(dest_dir)
        files = 0
        dirs = 0
        for root, dnames, fnames in os.walk(local_dir):
            dnames.sort()
            rel = os.path.relpath(root, local_dir)
            base = dest_dir if rel == "." else dest_dir.rstrip("/") + "/" + rel.replace(os.sep, "/")
            if rel != ".":
                self.mkdir(base)
                dirs += 1
            for fn in sorted(fnames):
                self.add(base + "/" + fn, os.path.join(root, fn))
                files += 1
        print("copied tree %s -> %s: %d files, %d dirs" % (local_dir, dest_dir, files, dirs))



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
        data = fs._read_file(sys.argv[3])
        open(sys.argv[4], "wb").write(data)
        print("extracted %s: %d B" % (sys.argv[3], len(data)))
    elif cmd == "mkdir":
        fs.mkdir(sys.argv[3])
        print("mkdir " + sys.argv[3])
    elif cmd == "add":
        fs.add(sys.argv[3], sys.argv[4])
    elif cmd == "copy-tree":
        fs.copy_tree(sys.argv[3], sys.argv[4])
    else:
        raise SystemExit("unknown command")
