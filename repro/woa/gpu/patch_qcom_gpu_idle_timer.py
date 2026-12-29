#!/usr/bin/env python3
"""Stop qcom_gpu.sys from holding the system timer at 0.5 ms.

Stock qcom_gpu.sys (26.12.4.137) calls ExSetTimerResolution(5000, TRUE) in
StartDevice on both its normal and error paths and only releases it in the
cleanup path when the stored return value is nonzero.  That keeps Windows
at 0.5 ms timer resolution for the whole session (powercfg /energy flags the
0.5 ms timer request even when nxbt is idle).

The two calls are `blr x8` at raw offsets 0x2578c and 0x25874 (RVA 0x2638c
and 0x26474; raw = RVA - 0xC00).  Replacing each with `mov w0, wzr` leaves
the following `str w0, [x19, #2292]` storing 0, so the driver never raises
the timer request and the cleanup path's `if (state != 0) release` check is
skipped as well.  No other instruction or PE data changes.

Input: the stock 220,808-byte qcom_gpu.sys (sha256
72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892) or the
unsigned output of patch_qcom_gpu_multimode.py (144v14, sha256
7e43a24b94bb4b3b7c8bd6dbb070ea6eff4615475fee0a7c5b778a30d263c8bd).
For the normal 30/60/90/120/144 build, run multimode first and this script
on its unsigned output, then sign the result with the test certificate.
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

STOCK_SHA256 = "72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892"
MULTIMODE_SHA256 = "7e43a24b94bb4b3b7c8bd6dbb070ea6eff4615475fee0a7c5b778a30d263c8bd"
KNOWN_INPUTS = {STOCK_SHA256, MULTIMODE_SHA256}

PATCHES = {
    0x2578C: (0xD63F0100, 0x2A1F03E0, "StartDevice normal path: blr x8 -> mov w0, wzr"),
    0x25874: (0xD63F0100, 0x2A1F03E0, "StartDevice error path: blr x8 -> mov w0, wzr"),
}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", type=Path, help="stock or multimode-patched qcom_gpu.sys")
    ap.add_argument("-o", "--output", type=Path, required=True, help="output unsigned qcom_gpu.sys")
    ap.add_argument("--allow-other-input", action="store_true",
                    help="allow a different input hash (offsets are still verified)")
    args = ap.parse_args()

    data = bytearray(args.input.read_bytes())
    in_sha = hashlib.sha256(data).hexdigest()
    print(f"input : {args.input} ({len(data)} bytes) sha256={in_sha}")
    if in_sha not in KNOWN_INPUTS and not args.allow_other_input:
        print("error: input does not match the tested stock or 144v14 multimode hash", file=sys.stderr)
        print(f"       expected one of {sorted(KNOWN_INPUTS)}; pass --allow-other-input to override",
              file=sys.stderr)
        return 2

    for off, (old, new, note) in PATCHES.items():
        cur = struct.unpack_from("<I", data, off)[0]
        if cur != old:
            print(f"error: offset 0x{off:x}: expected 0x{old:08x}, found 0x{cur:08x} ({note})",
                  file=sys.stderr)
            return 1
        struct.pack_into("<I", data, off, new)

    # Sanity-check that the stored state is still written to ctx+2292 and
    # that the cleanup release site is intact.
    if struct.unpack_from("<I", data, 0x25790)[0] != 0xB908F660:
        print("error: unexpected instruction at 0x25790 (expected str w0, [x19, #2292])",
              file=sys.stderr)
        return 1
    if struct.unpack_from("<I", data, 0x25878)[0] != 0xB908F660:
        print("error: unexpected instruction at 0x25878 (expected str w0, [x19, #2292])",
              file=sys.stderr)
        return 1
    if struct.unpack_from("<I", data, 0x258C8)[0] != 0xB948F668:
        print("error: unexpected instruction at 0x258c8 (expected ldr w8, [x19, #2292])",
              file=sys.stderr)
        return 1

    args.output.write_bytes(data)
    out_sha = hashlib.sha256(data).hexdigest()
    print(f"output: {args.output} ({len(data)} bytes) sha256={out_sha}")
    print("next: sign with your test certificate (README.md), then verify on device")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
