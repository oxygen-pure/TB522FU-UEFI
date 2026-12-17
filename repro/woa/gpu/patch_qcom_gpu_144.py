#!/usr/bin/env python3
"""Patch a user-supplied Erhai qcom_gpu.sys (26.12.4.137) for fixed 144 Hz.

The script does NOT contain any vendor binary. Point it at your own
qcom_gpu.sys extracted from the Erhai WOA driver package:
    python3 patch_qcom_gpu_144.py qcom_gpu.sys -o qcom_gpu_144_unsigned.sys

Expected stock file: 220,808 bytes, sha256
72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892
Patched unsigned output: 220,808 bytes, sha256
668e787f71f7af3376d2679d086a97f230bb1f5ac366ce60c8084b193ad2495d.

Note: the tested signed image was 220,688 bytes (signature size differs from
the stock signed image); this script only modifies the PE body and does
not sign. Sign the result with your own test certificate (e.g.
osslsigncode / signtool) and install by replacing the DriverStore copy of the
existing qcom_gpu.inf_arm64_908dc0619f860d86 driver (see README).

All offsets below are raw file offsets in the stock qcom_gpu.sys:
    raw = RVA - 0xC00   (PE .text: VA 0x140001000 -> file 0x400)
The .rdata refresh table VA 0x140031858 -> raw 0x2FE58.
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

STOCK_SHA256 = "72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892"
PATCHED_BODY_SHA256 = "668e787f71f7af3376d2679d086a97f230bb1f5ac366ce60c8084b193ad2495d"

# original -> patched 32-bit little-endian words
PATCHES = {
    # QueryAdapterInfo descriptor2: pixelclock = pixels * 144, no 10 kHz rounding
    0x161C0: (0xCB0C0DAC, 0x8B0C11A8),  # add x8, x13, x12, lsl #4
    0x161E4: (0xD34BFD8C, 0xD503201F),  # nop (skip /10000)
    0x161E8: (0x9B0D7D88, 0xD503201F),  # nop (skip *10000)
    # StartDevice internal refresh ctx+0x924 = 144; compare/set 144
    0x28708: (0x52800F09, 0x52801209),  # mov w9, #0x90
    0x13B88: (0x7101E01F, 0x7102401F),  # cmp w0, #0x90
    0x13B94: (0x52800F01, 0x52801201),  # mov w1, #0x90
    # Refresh setter: allow 60..156 and skip the 60/72/90/120 bitmask check
    0x111CC: (0x7100F11F, 0x7101811F),  # cmp w8, #0x60
    0x11204: (0x54001420, 0xD503201F),  # nop (was b.eq error)
    # Critical: display-state fallback returns success for 144 too
    0x11460: (0x1A8803F8, 0x2A1F03F8),  # mov w24, wzr
    # Exact 144.0000 Hz in the two timing helpers (no 10 kHz rounding)
    0x154E4: (0x9BCE7DAD, 0xD503201F),  # nop umulh in 0x160a0
    0x154E8: (0xD34BFDAD, 0xD503201F),  # nop lsr
    0x154EC: (0x9B097DA9, 0xAA0D03E9),  # mov x9, x13
    0x15550: (0x9BCE7D29, 0xD503201F),  # nop umulh in 0x1610c
    0x15554: (0xD34BFD29, 0xD503201F),  # nop lsr
    0x15558: (0x9B0A7D29, 0xD503201F),  # nop mul *10000
}

TABLE_OFFSET = 0x2FE58  # .rdata VA 0x140031858, four little-endian u32 values
TABLE_OLD = [120, 90, 72, 60]
TABLE_NEW = [144, 120, 90, 60]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", type=Path, help="stock qcom_gpu.sys (26.12.4.137)")
    ap.add_argument("-o", "--output", type=Path, required=True, help="output unsigned qcom_gpu.sys")
    ap.add_argument("--allow-other-stock", action="store_true", help="allow a different input hash (offsets still checked)")
    args = ap.parse_args()

    data = bytearray(args.input.read_bytes())
    in_sha = hashlib.sha256(data).hexdigest()
    print(f"input : {args.input} ({len(data)} bytes) sha256={in_sha}")
    if in_sha != STOCK_SHA256 and not args.allow_other_stock:
        print("error: input does not match the tested stock qcom_gpu.sys hash", file=sys.stderr)
        print(f"       expected {STOCK_SHA256}; pass --allow-other-stock to override", file=sys.stderr)
        return 2

    for off, (old, new) in PATCHES.items():
        cur = struct.unpack_from("<I", data, off)[0]
        if cur != old:
            print(f"error: offset 0x{off:x}: expected 0x{old:08x}, found 0x{cur:08x}", file=sys.stderr)
            return 1
        struct.pack_into("<I", data, off, new)

    cur_table = [struct.unpack_from("<I", data, TABLE_OFFSET + 4 * i)[0] for i in range(4)]
    if cur_table != TABLE_OLD:
        print(f"error: refresh table at 0x{TABLE_OFFSET:x}: expected {TABLE_OLD}, found {cur_table}", file=sys.stderr)
        return 1
    for i, v in enumerate(TABLE_NEW):
        struct.pack_into("<I", data, TABLE_OFFSET + 4 * i, v)

    args.output.write_bytes(data)
    out_sha = hashlib.sha256(data).hexdigest()
    print(f"output: {args.output} ({len(data)} bytes) sha256={out_sha}")
    if out_sha == PATCHED_BODY_SHA256:
        print("matches the tested patched body hash")
    else:
        print(f"note: body hash differs from tested 144v8 ({PATCHED_BODY_SHA256})")
    print("next: sign with your test certificate, then install via in-place")
    print("      DriverStore replacement (README.md section 144Hz); reboot twice.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())