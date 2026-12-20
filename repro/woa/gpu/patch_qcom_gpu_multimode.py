#!/usr/bin/env python3
"""Patch a user-supplied Erhai qcom_gpu.sys (26.12.4.137) for five refresh modes.

The script does NOT contain any vendor binary. Point it at your own
qcom_gpu.sys extracted from the Erhai WOA driver package:
    python3 patch_qcom_gpu_multimode.py qcom_gpu.sys -o qcom_gpu_144v14_unsigned.sys

This is the multi-mode (30/60/90/120/144) evolution of the fixed-144 v8 patch:
  * exposes all five 3840x2560 modes to Windows and accepts rates 30..156;
  * keeps the exact 144.0000 Hz pixel-clock math and setter fallback fixes;
  * adds 30 Hz timing/validation helpers in the .text tail cave (RVA 0x300c4);
  * grows .text VirtualSize to 0x2f200 so the cave is mapped executable.

Expected stock file: 220,808 bytes, sha256
72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892
Patched unsigned output: 220,808 bytes, sha256
7e43a24b94bb4b3b7c8bd6dbb070ea6eff4615475fee0a7c5b778a30d263c8bd

Note: the tested signed image was 220,696 bytes (signature size differs);
this script only modifies the PE body and does not sign. Sign with your own
test certificate and install via the in-place DriverStore replacement in
README.md. This multi-mode driver is paired with mojito_refresh.sys and
Mojito Refresh.exe for hardware refresh switching; Windows Settings native
refresh changing is still broken (see ../refresh/README.md).

All offsets below are raw file offsets in the stock qcom_gpu.sys:
    raw = RVA - 0xC00   (PE .text: VA 0x140001000 -> file 0x400)
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

STOCK_SHA256 = "72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892"
PATCHED_SHA256 = "7e43a24b94bb4b3b7c8bd6dbb070ea6eff4615475fee0a7c5b778a30d263c8bd"

# (raw offset, stock 32-bit word, patched 32-bit word, purpose)
WORD_PATCHES = [
    (0x111C4, 0x5100F028, 0x51007828, "setter range lower bound 60 -> 30 (sub w8,w1,#0x1e)"),
    (0x111CC, 0x7100F11F, 0x7101F91F, "setter range upper bound 0x60 -> 0x7e (30..156)"),
    (0x11204, 0x54001420, 0xD503201F, "setter: nop the 60/72/90/120 bitmask reject branch"),
    (0x11460, 0x1A8803F8, 0x2A1F03F8, "setter fallback: mov w24,wzr (return success for any allowed rate)"),
    (0x11834, 0xF81E0FFE, 0x52800020, "DisplayStateReady-like guard: mov w0,#1"),
    (0x11838, 0xA9014FF4, 0xD65F03C0, "... then ret (expose all five modes during enumeration)"),
    (0x13B88, 0x7101E01F, 0x7102401F, "mode validation compare 120 -> 144 (cmp w0,#0x90)"),
    (0x13B94, 0x52800F01, 0x52801201, "mode validation default 120 -> 144 (mov w1,#0x90)"),
    (0x154E4, 0x9BCE7DAD, 0xD503201F, "exact pixel clock: nop umulh in 0x160a0"),
    (0x154E8, 0xD34BFDAD, 0xD503201F, "exact pixel clock: nop lsr in 0x160a0"),
    (0x154EC, 0x9B097DA9, 0xAA0D03E9, "exact pixel clock: mov x9,x13 in 0x160a0"),
    (0x15550, 0x9BCE7D29, 0xD503201F, "exact pixel clock: nop umulh in 0x1610c"),
    (0x15554, 0xD34BFD29, 0xD503201F, "exact pixel clock: nop lsr in 0x1610c"),
    (0x15558, 0x9B0A7D29, 0xD503201F, "exact pixel clock: nop mul *10000 in 0x1610c"),
    (0x161C0, 0xCB0C0DAC, 0x8B0C11A8, "QueryAdapterInfo descriptor: pixelclock = pixels * 144 (add x8,x13,x12,lsl #4)"),
    (0x161E4, 0xD34BFD8C, 0xD503201F, "QueryAdapterInfo: nop /10000 rounding"),
    (0x161E8, 0x9B0D7D88, 0xD503201F, "QueryAdapterInfo: nop *10000 rounding"),
    (0x28708, 0x52800F09, 0x52801209, "StartDevice ctx+0x924 default 120 -> 144"),
    (0x28B78, 0x97FFA32F, 0x14001A53, "30 Hz validation: branch to helper at cave 0x300c4"),
    (0x28F14, 0xAA1403E0, 0x14001981, "30 Hz commit path: branch to helper at cave 0x30118"),
    (0x29EE0, 0xF0000028, 0xD0000028, "mode table adrp -> cave table page 0x140030000"),
    (0x29EE4, 0x91216108, 0x9106B108, "mode table add -> +0x1ac (five rates 144/120/90/60/30)"),
    (0x29F70, 0x52800088, 0x528000A8, "mode count 4 -> 5"),
    (0x2A1C0, 0x97FF9D9D, 0x140014CB, "30 Hz check: branch to helper at cave 0x300ec"),
    (0x2FE58, 0x00000078, 0x00000090, "refresh table entry 0: 120 -> 144"),
    (0x2FE5C, 0x0000005A, 0x00000078, "refresh table entry 1: 90 -> 120"),
    (0x2FE60, 0x00000048, 0x0000005A, "refresh table entry 2: 72 -> 90"),
]

# .text VirtualSize at PE section header: 0x2f0c4 -> 0x2f200 (includes cave)
HEADER_PATCHES = [
    (0x188, b"\xc4\xf0", b"\x00\xf2", "PE .text VirtualSize 0x2f0c4 -> 0x2f200"),
]

# Zero-filled tail of .text raw section (RVA 0x300c4..0x301c0): 30 Hz helpers + rate table [144,120,90,60,30]
CAVE_OFFSET = 0x2F4C4
CAVE_BYTES = bytes.fromhex("c8038052097d189b2a0309cb290119eb29818a9a8a0c8052297d0a9b3f0118eb69e6fc54a5e5ff17c0038052087cb49ba90208cb080115eb0881899a890c8052087d099b1f0114ebe965fd54e0031f2a2debff17e80358a9e1e30591ffbf00f9081540f900013fd640e2fc371f2003d5f7bf40f9e00314aac1038052e8230091d797ff97e0220091e12300910207805243fbff97e8bf40f9e00314aa094140b929751e1229011f32094100b95c8fff97e1bf40f91f1c0072090380520a018052284040b94901891a086518120801092ae90358a9284000b9281940f900013fd6c0ddfc375de6ff1790000000780000005a0000003c0000001e000000")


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

    for off, old, new, note in HEADER_PATCHES:
        if data[off:off+len(old)] != old:
            print(f"error: header offset 0x{off:x}: expected {old.hex()}, found {data[off:off+len(old)].hex()}", file=sys.stderr)
            return 1
        data[off:off+len(new)] = new

    for off, oldw, neww, note in WORD_PATCHES:
        cur = struct.unpack_from("<I", data, off)[0]
        if cur != oldw:
            print(f"error: offset 0x{off:x}: expected 0x{oldw:08x}, found 0x{cur:08x} ({note})", file=sys.stderr)
            return 1
        struct.pack_into("<I", data, off, neww)

    cave_end = CAVE_OFFSET + len(CAVE_BYTES)
    if any(data[CAVE_OFFSET:cave_end]):
        print(f"error: cave range 0x{CAVE_OFFSET:x}..0x{cave_end:x} is not zero in stock", file=sys.stderr)
        return 1
    data[CAVE_OFFSET:cave_end] = CAVE_BYTES

    args.output.write_bytes(data)
    out_sha = hashlib.sha256(data).hexdigest()
    print(f"output: {args.output} ({len(data)} bytes) sha256={out_sha}")
    if out_sha == PATCHED_SHA256:
        print("matches the tested multi-mode body hash")
    else:
        print("note: body hash differs from the tested multi-mode image")
    print("next: sign with your test certificate, then install via in-place")
    print("      DriverStore replacement (README.md); reboot twice.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
