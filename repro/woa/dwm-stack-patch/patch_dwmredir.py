#!/usr/bin/env python3
# Patch dwmredir.dll's DWM LPC Port Thread stack request from 0x20000 (128 KiB)
# to 0x100000 (1 MiB).  See README.md for the root cause and deployment steps.
#
# Usage: patch_dwmredir.py <original_dwmredir.dll> <patched_dwmredir.dll>
import hashlib
import sys
from pathlib import Path

ORIG_SHA256 = "77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b"
PATCHED_SHA256 = "e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a"
FILE_OFFSET = 0x27A48          # RVA 0x28648 in dwmredir.dll 10.0.26100.1
ORIG_INSN = bytes.fromhex("4100a0d2")   # mov x1, #0x20000
NEW_INSN = bytes.fromhex("0102a0d2")    # mov x1, #0x100000


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> int:
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <original_dwmredir.dll> <patched_dwmredir.dll>", file=sys.stderr)
        return 2
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    data = bytearray(src.read_bytes())
    if len(data) != 218112 or sha256(data) != ORIG_SHA256:
        print("error: input is not the known Windows 10.0.26100.1/ARM64 dwmredir.dll", file=sys.stderr)
        print(f"  size={len(data)} sha256={sha256(data)}", file=sys.stderr)
        return 1
    if data[FILE_OFFSET:FILE_OFFSET + 4] != ORIG_INSN:
        print(f"error: unexpected instruction bytes at file offset 0x{FILE_OFFSET:x}", file=sys.stderr)
        return 1
    data[FILE_OFFSET:FILE_OFFSET + 4] = NEW_INSN
    if sha256(data) != PATCHED_SHA256:
        print("error: patched output hash mismatch", file=sys.stderr)
        return 1
    dst.write_bytes(data)
    print(f"wrote {dst} ({len(data)} bytes, sha256={PATCHED_SHA256})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
