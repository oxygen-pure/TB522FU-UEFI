#!/usr/bin/env python3
"""Patch the Erhai WOA Adreno 830 UMD (a830_umd_arm64.dll) to cut per-device memory.

The script does NOT contain any vendor binary. Point it at your own
`a830_umd_arm64.dll` (26.12.4.137, 1,282,712 B, sha256
0e87782894a67d01b646f0dbaebd13bd5dc857afdd6a939b5e6afc1aacd1f36c)
and sign the patched image with your own test certificate before deploying.

What it changes (2026-12-22, Windows 11 26300 cleanroom verified):
  * Two Vulkan descriptor pools created per D3D11 device start at maxSets=8192
    with ~1.24M descriptor slots -> 2 x 0x4B80000 = 151 MiB of GPU memory.
    Reduce maxSets and the seven descriptor counts proportionally (default
    512 sets -> 2 x 0x4B8000 = 9.4 MiB), keeping the per-set descriptor
    capacities identical (sampler/UBO/SSBO/UAV/etc).
  * The UMD memory-slab allocator in a830_umd_arm64.dll (function at RVA
    0xA450C) hands out 32 MiB VkDeviceMemory slabs to small (<=8 MiB) buffer
    and image allocations. Change the slab size from 32 MiB to 8 MiB
    (0x2000000 -> 0x800000, two movz instructions); new slabs are still
    allocated on demand when the current slab is full.

Result on a cleanroom 26300 device (empty D3D11CreateDevice, no window):
  216 MiB per device -> ~27 MiB fixed overhead (2 descriptor pools + 2 slabs);
  fresh-boot commit charge 8.27 GB -> ~5.18 GB (free 6.4 -> 9.2 GB).
DWM/Explorer/Notepad verified; heavy 3D/game workloads not stress-tested.

IMPORTANT deployment notes:
  * Sign the patched DLL (osslsigncode etc.) and replace the DriverStore copy.
  * Keep the ACL readable by BUILTIN\\Users and ALL APPLICATION PACKAGES
    (RX). DWM runs outside the interactive user and fails to load a DLL whose
    ACL only allows SYSTEM/Administrators -> black screen with backlight and
    repeated dwm.exe crashes in dwmcore.dll (exception 0x889800b0). Applying
    `icacls <dll> /grant *S-1-5-32-545:(RX) *S-1-15-2-1:(RX)` to the staged
    file before moving it into DriverStore works.
  * Regenerate the driver package catalog after changing the DLL.

Usage:
  python3 patch_a830_umd_memory.py a830_umd_arm64.dll -o a830_umd_arm64_patched.dll
  python3 patch_a830_umd_memory.py a830_umd_arm64.dll -o ... --sets 1024
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

STOCK_SHA256 = "0e87782894a67d01b646f0dbaebd13bd5dc857afdd6a939b5e6afc1aacd1f36c"
DEFAULT_SETS = 512
PER_SET_COUNTS = [1, 15, 16, 64, 32, 8, 16]  # types: 8,6,0,2,4,3,5
DEFAULT_SLAB_MB = 8

# file offsets (RVA - 0x1000 + raw 0x400 for .text, .rdata raw 0xf3800/VA 0xf5000)
DESC_TEMPLATE_FILE_OFF = 0x10B988
MAXSETS_FILE_OFF = 0x10BCB8
SLAB_INSN_OFFS = [
    (0xA39E8, 0x52A04009, 0x52A01009, "slab max check: mov w9,#0x2000000 -> #0x800000"),
    (0xA3A08, 0x52A04014, 0x52A01014, "slab initial size: mov w20,#0x2000000 -> #0x800000"),
]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", type=Path, help="stock a830_umd_arm64.dll (26.12.4.137)")
    ap.add_argument("-o", "--output", type=Path, required=True)
    ap.add_argument("--sets", type=int, default=DEFAULT_SETS, help="descriptor sets per pool (default 512)")
    ap.add_argument("--slab-mb", type=int, default=DEFAULT_SLAB_MB, choices=(8, 16, 32),
                    help="UMD memory slab size in MiB (default 8; max single request is 8 MiB)")
    ap.add_argument("--allow-other-stock", action="store_true")
    args = ap.parse_args()

    data = bytearray(args.input.read_bytes())
    sha = hashlib.sha256(data).hexdigest()
    print(f"input : {args.input} ({len(data)} bytes) sha256={sha}")
    if sha != STOCK_SHA256 and not args.allow_other_stock:
        print("error: input does not match the tested stock a830_umd_arm64.dll hash", file=sys.stderr)
        print(f"       expected {STOCK_SHA256}; pass --allow-other-stock to override", file=sys.stderr)
        return 2
    if len(data) != 1282712:
        print(f"error: expected 1282712 bytes, got {len(data)}", file=sys.stderr)
        return 2

    # 1) descriptor pool sizes (maxSets + 7 descriptor counts)
    if not (1 <= args.sets <= 8192 and 8192 % args.sets == 0):
        print("error: --sets must divide 8192 (1..8192)", file=sys.stderr)
        return 2
    scale = 8192 // args.sets
    old_counts = [1 << 13, 0x1E000, 0x20000, 0x80000, 0x40000, 0x10000, 0x20000]
    assert [c // 8192 for c in old_counts] == PER_SET_COUNTS
    for i, c in enumerate(old_counts):
        off = DESC_TEMPLATE_FILE_OFF + i * 8 + 4
        cur = struct.unpack_from("<I", data, off)[0]
        if cur != c:
            print(f"error: descriptor count {i} at 0x{off:x}: expected 0x{c:x}, found 0x{cur:x}", file=sys.stderr)
            return 1
        newc = PER_SET_COUNTS[i] * args.sets
        struct.pack_into("<I", data, off, newc)
        print(f"pool count[{i}] 0x{cur:x} -> 0x{newc:x}")
    if struct.unpack_from("<I", data, MAXSETS_FILE_OFF)[0] != 0x2000:
        print("error: maxSets field mismatch", file=sys.stderr)
        return 1
    struct.pack_into("<I", data, MAXSETS_FILE_OFF, args.sets)
    print(f"maxSets 0x2000 -> 0x{args.sets:x}")

    # 2) slab allocator size constants (only the two movz words; compare max must stay >= 8 MiB)
    if args.slab_mb != DEFAULT_SLAB_MB:
        # 0x2000000 = 0x200 << 16; 0x1000000 = 0x100<<16; 0x800000 = 0x80<<16
        imm16 = {8: 0x80, 16: 0x100, 32: 0x200}[args.slab_mb]
        w_word = 0x52800000 | (1 << 21) | (imm16 << 5) | 9   # movz w9, #imm16, lsl #16
        w_word20 = 0x52800000 | (1 << 21) | (imm16 << 5) | 20  # movz w20, #imm16, lsl #16
        slab_patch = [(SLAB_INSN_OFFS[0][0], 0x52A04009, w_word, "slab max check"),
                      (SLAB_INSN_OFFS[1][0], 0x52A04014, w_word20, "slab initial size")]
    else:
        slab_patch = [(o, old, new, note) for o, old, new, note in SLAB_INSN_OFFS]
    for off, old, new, note in slab_patch:
        cur = struct.unpack_from("<I", data, off)[0]
        if cur != old:
            print(f"error: slab instruction at 0x{off:x}: expected 0x{old:08x}, found 0x{cur:08x} ({note})", file=sys.stderr)
            return 1
        struct.pack_into("<I", data, off, new)
        print(f"{note}: 0x{old:08x} -> 0x{new:08x}")

    args.output.write_bytes(data)
    out_sha = hashlib.sha256(data).hexdigest()
    print(f"output: {args.output} ({len(data)} bytes) sha256={out_sha}")
    if args.sets == DEFAULT_SETS and args.slab_mb == DEFAULT_SLAB_MB:
        if out_sha == "67142ba91fdd68a87002543f97ad27871201a450563f6788b816eb2890ad35b1":
            print("matches tested pre-sign body hash (signed test image sha256 f9d6d2c1..., 1,282,584 B)")
        else:
            print("note: output differs from the tested hash")
    print("next: sign with your own test certificate; keep Users/ALL APPLICATION PACKAGES RX ACL;")
    print("      replace the DriverStore DLL (pending rename works at next boot for user-mode DLL);")
    print("      regenerate the package catalog.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
