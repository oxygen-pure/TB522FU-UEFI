#!/usr/bin/env python3
# Patch dwmredir.dll's DWM LPC Port Thread stack request from 0x20000 (128 KiB)
# to 0x100000 (1 MiB).  See README.md for the root cause and deployment steps.
#
# Usage: patch_dwmredir.py <original_dwmredir.dll> <patched_dwmredir.dll>
import hashlib
import sys
from pathlib import Path

# Known stock dwmredir.dll variants: (orig hash, patched hash, size, file offset).
VARIANTS = [
    ("77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b",
     "e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a",
     218112, 0x27A48),  # 10.0.26100.1 (updated build)
    ("848977eaf5ead068a47a99a89adbbeeca7249422c99cb2e7b39ab95c6dac90d2",
     "d651e697dc028aaa3bcce0c552483f3a9fa5c38771b624325edb323d9eacf9e6",
     216576, 0x275F8),  # stock 26300_9457 ISO
]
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
    variant = next((v for v in VARIANTS if len(data) == v[2] and sha256(data) == v[0]), None)
    if variant is None:
        print("error: input is not a known ARM64 dwmredir.dll", file=sys.stderr)
        print(f"  size={len(data)} sha256={sha256(data)}", file=sys.stderr)
        return 1
    orig_hash, patched_hash, _, offset = variant
    if data[offset:offset + 4] != ORIG_INSN:
        print(f"error: unexpected instruction bytes at file offset 0x{offset:x}", file=sys.stderr)
        return 1
    data[offset:offset + 4] = NEW_INSN
    if sha256(data) != patched_hash:
        print("error: patched output hash mismatch", file=sys.stderr)
        return 1
    dst.write_bytes(data)
    print(f"wrote {dst} ({len(data)} bytes, sha256={patched_hash})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
