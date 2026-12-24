#!/usr/bin/env python3
"""Reset Android A/B slot metadata on the LUN4 boot GPT.

The stock Lenovo UEFI treats our custom boot_a as an unverified boot: AVB hash
verification fails, so the bootloader decrements the slot retry count on every
boot and marks slot _a unbootable after ~7 starts.  `edl.py setactiveslot a`
early-returns when _a is already marked active (and swaps partition types), so
it cannot repair the retry/successful bits.

This helper reads the LUN4 GPT through EDL, marks every *_a partition active,
marks boot_a active + successful with max retries (0x7f in attribute bits
48..55), clears the inactive bit on *_b, recomputes both GPT CRCs and writes
the primary/backup GPT back via EDL, then verifies the readback.

Usage:
  fix_boot_slot.py <path-to-tools/edl.sh> <work-dir> [--slot a]
"""
import argparse
import binascii
import os
import struct
import subprocess
import sys

SECTOR = 4096
BOOT_SUCCESS_FLAGS = 0x007F000000000000  # prio=3, active, retry=7, successful=1, unbootable=0
ACTIVE_BIT = 0x0004000000000000         # EFI_PARTITION_ATTR bit 50
NUM_ATTR_BYTE = 48                      # slot metadata is in bits 48..55


def run_edl(edl, args, timeout=120):
    cmd = [edl] + args
    print("  $", " ".join(cmd), flush=True)
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, timeout=timeout)
    if proc.returncode != 0:
        sys.stdout.write(proc.stdout)
        raise SystemExit(f"EDL command failed rc={proc.returncode}: {' '.join(cmd)}")
    return proc.stdout


def read_lun4(edl, work, lba, sectors, name):
    path = os.path.join(work, name)
    if os.path.exists(path):
        os.unlink(path)
    run_edl(edl, ["rs", str(lba), str(sectors), path, "--lun=4"])
    data = open(path, "rb").read()
    want = sectors * SECTOR
    if len(data) != want:
        raise SystemExit(f"short EDL read {name}: {len(data)} != {want}")
    return data


def write_lun4(edl, work, lba, name, data):
    path = os.path.join(work, name)
    open(path, "wb").write(data)
    run_edl(edl, ["ws", str(lba), path, "--lun=4"])


def parse_header(data, off, label):
    if data[off:off + 8] != b"EFI PART":
        raise SystemExit(f"{label}: missing EFI PART signature")
    hsz = struct.unpack_from("<I", data, off + 12)[0]
    if hsz < 92 or hsz > SECTOR:
        raise SystemExit(f"{label}: bad header size {hsz}")
    cur_lba, backup_lba = struct.unpack_from("<QQ", data, off + 24)
    ent_lba = struct.unpack_from("<Q", data, off + 72)[0]
    num, esz, ent_crc = struct.unpack_from("<III", data, off + 80)
    crc_stored = struct.unpack_from("<I", data, off + 16)[0]
    hdr = bytearray(data[off:off + hsz])
    struct.pack_into("<I", hdr, 16, 0)
    crc_calc = binascii.crc32(bytes(hdr)) & 0xFFFFFFFF
    if crc_stored and crc_stored != crc_calc:
        raise SystemExit(f"{label}: header CRC mismatch {crc_stored:#x} != {crc_calc:#x}")
    if num == 0 or esz < 128 or esz > SECTOR or (num * esz) > 1024 * 1024:
        raise SystemExit(f"{label}: bad GPT geometry num={num} esz={esz}")
    return {
        "hsz": hsz, "cur": cur_lba, "backup": backup_lba, "ent_lba": ent_lba,
        "num": num, "esz": esz, "ent_crc": ent_crc, "off": off,
    }


def partition_entries(data, num, esz):
    out = []
    for i in range(num):
        eo = i * esz
        e = data[eo:eo + esz]
        if len(e) < esz or e[0:16] == b"\x00" * 16:
            continue
        name = e[56:128].decode("utf-16le", "replace").split("\x00")[0]
        out.append((i, name, eo))
    return out


def patch_entries(data, num, esz, slot):
    patched = []
    names = {name for _, name, _ in partition_entries(data, num, esz)}
    active = "a" if slot == "a" else "b"
    inactive = "b" if slot == "a" else "a"
    for i, name, eo in partition_entries(data, num, esz):
        flags = struct.unpack_from("<Q", data, eo + NUM_ATTR_BYTE)[0]
        new = flags
        if name == f"boot_{active}":
            new = BOOT_SUCCESS_FLAGS
        elif name.endswith("_" + active):
            # The corresponding _b partition must exist for this to be a slot pair.
            if name[:-1] + inactive in names:
                new = flags | ACTIVE_BIT
        elif name.endswith("_" + inactive):
            if name[:-1] + active in names:
                new = flags & ~ACTIVE_BIT
        if new != flags:
            struct.pack_into("<Q", data, eo + NUM_ATTR_BYTE, new)
            patched.append((name, flags, new))
    if not any(name == f"boot_{active}" for name, _, _ in patched):
        # If boot_a already has the desired value, still verify it.
        for _, name, eo in partition_entries(data, num, esz):
            if name == f"boot_{active}":
                got = struct.unpack_from("<Q", data, eo + NUM_ATTR_BYTE)[0]
                if got != BOOT_SUCCESS_FLAGS:
                    raise SystemExit(f"boot_{active} not patched (flags={got:#x})")
    return patched


def fix_crc(entry_data, hdr_data, hdr, label):
    ent_crc = binascii.crc32(entry_data) & 0xFFFFFFFF
    struct.pack_into("<I", hdr_data, hdr["off"] + 88, ent_crc)
    struct.pack_into("<I", hdr_data, hdr["off"] + 16, 0)
    hsz = hdr["hsz"]
    hdr_crc = binascii.crc32(bytes(hdr_data[hdr["off"]:hdr["off"] + hsz])) & 0xFFFFFFFF
    struct.pack_into("<I", hdr_data, hdr["off"] + 16, hdr_crc)
    print(f"  {label}: entries_crc={ent_crc:#x} header_crc={hdr_crc:#x}")
    return ent_crc, hdr_crc


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("edl", help="path to tools/edl.sh")
    ap.add_argument("work", help="work directory for scratch files")
    ap.add_argument("--slot", choices=("a", "b"), default="a")
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    os.makedirs(work, exist_ok=True)
    edl = os.path.abspath(a.edl)

    print(f"[slot] reading LUN4 GPT via {edl}")
    p_raw = read_lun4(edl, work, 0, 6, "lun4_gpt_primary_raw.bin")
    p_hdr = parse_header(p_raw, SECTOR, "LUN4 primary GPT")
    p_ent_bytes = p_hdr["num"] * p_hdr["esz"]
    p_ent_sectors = (p_ent_bytes + SECTOR - 1) // SECTOR
    p_ent_off = p_hdr["ent_lba"] * SECTOR
    if p_ent_off + p_ent_sectors * SECTOR > len(p_raw):
        raise SystemExit("primary entry table outside read window")
    p_entries = bytearray(p_raw[p_ent_off:p_ent_off + p_ent_bytes])

    b_hdr_raw = read_lun4(edl, work, p_hdr["backup"], 1, "lun4_gpt_backup_hdr_raw.bin")
    b_hdr = parse_header(b_hdr_raw, 0, "LUN4 backup GPT")
    if (b_hdr["num"], b_hdr["esz"]) != (p_hdr["num"], p_hdr["esz"]):
        raise SystemExit("primary/backup GPT geometry mismatch")
    b_entries = bytearray(read_lun4(edl, work, b_hdr["ent_lba"], p_ent_sectors,
                                    "lun4_gpt_backup_entries_raw.bin")[:p_ent_bytes])

    # Patch both copies identically.
    pp = patch_entries(p_entries, p_hdr["num"], p_hdr["esz"], a.slot)
    bp = patch_entries(b_entries, p_hdr["num"], p_hdr["esz"], a.slot)
    if not pp and not bp:
        print("  slot metadata already correct; verifying/rewriting CRCs")
    print("  primary patched:", ", ".join(f"{n}:{o:#x}->{v:#x}" for n, o, v in pp) or "(none)")
    print("  backup  patched:", ", ".join(f"{n}:{o:#x}->{v:#x}" for n, o, v in bp) or "(none)")

    p_hdr_data = bytearray(p_raw)
    fix_crc(p_entries, p_hdr_data, p_hdr, "primary")
    b_hdr_data = bytearray(b_hdr_raw)
    fix_crc(b_entries, b_hdr_data, b_hdr, "backup")

    p_hdr_sector = p_hdr_data[p_hdr["off"]:p_hdr["off"] + SECTOR]
    b_hdr_sector = b_hdr_data[b_hdr["off"]:b_hdr["off"] + SECTOR]
    if len(p_hdr_sector) != SECTOR or len(b_hdr_sector) != SECTOR:
        raise SystemExit("header sector slice failed")

    print("[slot] writing LUN4 GPT (primary entries/header, backup entries/header)")
    write_lun4(edl, work, p_hdr["ent_lba"], "lun4_p_entries_patched.bin", bytes(p_entries))
    write_lun4(edl, work, 1, "lun4_p_header_patched.bin", bytes(p_hdr_sector))
    write_lun4(edl, work, b_hdr["ent_lba"], "lun4_b_entries_patched.bin", bytes(b_entries))
    write_lun4(edl, work, p_hdr["backup"], "lun4_b_header_patched.bin", bytes(b_hdr_sector))

    # Read back and verify CRCs + boot_a flags.
    p_ver = read_lun4(edl, work, 0, 6, "lun4_gpt_primary_verify.bin")
    vh = parse_header(p_ver, SECTOR, "LUN4 primary GPT verify")
    voff = vh["ent_lba"] * SECTOR
    v_ent = p_ver[voff:voff + p_ent_bytes]
    calc = binascii.crc32(v_ent) & 0xFFFFFFFF
    if calc != vh["ent_crc"]:
        raise SystemExit(f"verify primary entries CRC mismatch {calc:#x} != {vh['ent_crc']:#x}")
    b_ver_hdr = read_lun4(edl, work, p_hdr["backup"], 1, "lun4_gpt_backup_hdr_verify.bin")
    bvh = parse_header(b_ver_hdr, 0, "LUN4 backup GPT verify")
    b_ver_ent = read_lun4(edl, work, bvh["ent_lba"], p_ent_sectors,
                          "lun4_gpt_backup_entries_verify.bin")[:p_ent_bytes]
    if (binascii.crc32(b_ver_ent) & 0xFFFFFFFF) != bvh["ent_crc"]:
        raise SystemExit("verify backup entries CRC mismatch")
    target = f"boot_{a.slot}"
    for label, data in (("primary", v_ent), ("backup", b_ver_ent)):
        flags = None
        for _, name, eo in partition_entries(data, vh["num"], vh["esz"]):
            if name == target:
                flags = struct.unpack_from("<Q", data, eo + NUM_ATTR_BYTE)[0]
                break
        if flags != BOOT_SUCCESS_FLAGS:
            raise SystemExit(f"verify {label} {target} flags={flags!r} != {BOOT_SUCCESS_FLAGS:#x}")
        print(f"  verify {label} {target} flags={flags:#x} OK")
    print("BOOT_SLOT_OK")


if __name__ == "__main__":
    main()
