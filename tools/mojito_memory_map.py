#!/usr/bin/env python3
"""Merge the device's real DRAM ranges into a SunUEFI ``MemoryMapLib.c``.

The platform memory map generated from ``xbl_config`` only describes the
regions XBL hands to the firmware; on mojito that omitted the high DRAM
(0x8_8000_0000 and up) and Linux under UEFI ended up with ~424 MiB and OOM'd
during early init.  The ABL's live ``/memory`` node has the real layout, so
boot the ABL-based Linux once and save it:

    cat /proc/device-tree/memory/reg > memory.reg      # raw, BE 2/2 cells
    (over a serial console: base64 /proc/device-tree/memory/reg > memory.b64)

then run:

    python3 tools/mojito_memory_map.py \
        --map  <SUNUEFI_ROOT>/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg/Library/MemoryMapLib/MemoryMapLib.c \
        --memory-reg memory.reg [--out merged.c]

Every already-described region (firmware reservations, MMIO, the FD window,
...) is subtracted from the DRAM ranges; the remainder is appended as
``EfiConventionalMemory`` / ``WRITE_BACK_XN`` so both the DXE core and the
Linux EFI memory map see the full RAM.  The tool is idempotent: a previous
``DRAM_NN`` block is replaced.
"""
import argparse
import base64
import re
import struct
from pathlib import Path

ENTRY_RE = re.compile(
    r'\{"([^"]+)",\s*(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+),\s*([^}]+)\}'
)


def read_memory_ranges(path: Path):
    """Decode /proc/device-tree/memory/reg (BE 2 addr + 2 size cells).

    Accepts the raw binary or its base64 text (handy over a serial console:
    ``base64 /proc/device-tree/memory/reg``).
    """
    raw = path.read_bytes()
    # The real reg file is binary and contains NUL cells; base64 is printable.
    printable = all(32 <= c < 127 or c in (9, 10, 13) for c in raw)
    if printable:
        compact = ''.join(raw.decode('latin1').split())
        if not compact or len(compact) % 4 or not re.fullmatch(r'[A-Za-z0-9+/]+={0,2}', compact):
            raise SystemExit(
                f'{path}: save the raw reg file with '
                '"cat /proc/device-tree/memory/reg > memory.reg" '
                'or its base64 with "base64 /proc/device-tree/memory/reg"')
        raw = base64.b64decode(compact, validate=True)
    if len(raw) % 16:
        raise SystemExit(f'{path}: {len(raw)} bytes is not a multiple of 16')
    ranges = []
    for off in range(0, len(raw), 16):
        hi, lo, sh, sl = struct.unpack_from('>IIII', raw, off)
        base = (hi << 32) | lo
        size = (sh << 32) | sl
        if size:
            ranges.append((base, base + size))
    if not ranges:
        raise SystemExit(f'{path}: no memory ranges')
    return ranges


def subtract(ranges, cut_base, cut_size):
    out = []
    cut_end = cut_base + cut_size
    for start, end in ranges:
        if cut_end <= start or cut_base >= end:
            out.append((start, end))
            continue
        if cut_base > start:
            out.append((start, min(cut_base, end)))
        if cut_end < end:
            out.append((max(cut_end, start), end))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--map', type=Path, required=True,
                    help='MemoryMapLib.c to read and (by default) rewrite')
    ap.add_argument('--memory-reg', type=Path, required=True,
                    help='raw /proc/device-tree/memory/reg from an ABL-booted kernel')
    ap.add_argument('--out', type=Path,
                    help='write the merged file here instead of in place')
    ap.add_argument('--min-bytes', type=lambda s: int(s, 0), default=0x10000,
                    help='drop DRAM fragments smaller than this (default 64 KiB)')
    args = ap.parse_args()

    text = args.map.read_text()
    entries = []
    for m in ENTRY_RE.finditer(text):
        name, base, size, rest = m.groups()
        entries.append((name, int(base, 16), int(size, 16), rest.strip()))
    if not entries:
        raise SystemExit(f'{args.map}: no memory descriptors found')

    ranges = read_memory_ranges(args.memory_reg)
    for name, base, size, _ in entries:
        if size:
            ranges = subtract(ranges, base, size)
    ranges = [(s, e) for s, e in ranges if e - s >= args.min_bytes]
    ranges.sort()

    # Drop a previous DRAM block so the merge can be re-run safely.
    text = re.sub(r'\n\s*// mojito: full DRAM from the ABL /memory node.*?\n(?=\};)',
                  '\n', text, flags=re.S)
    text = re.sub(r',\n\s*\{"DRAM_[0-9]+",[^\n]*', '', text)

    new = [f'  {{"DRAM_{i:02d}", 0x{start:X}, 0x{end - start:X}, AddMem, '
           f'SYS_MEM, SYS_MEM_CAP, Conv, WRITE_BACK_XN}}'
           for i, (start, end) in enumerate(ranges, 1)]
    idx = text.rindex('};')
    head = text[:idx].rstrip()
    if not head.endswith(','):
        head += ','
    merged = (head + '\n  // Full DRAM from the ABL /memory node, minus every\n'
              '  // region already described above (see tools/mojito_memory_map.py).\n'
              + ',\n'.join(new) + '\n' + text[idx:])

    out = args.out or args.map
    out.write_text(merged)
    total = sum(e - s for s, e in ranges)
    print(f'{out}: {len(entries)} existing + {len(new)} DRAM descriptors, '
          f'{total / 2**30:.2f} GiB')
    for start, end in ranges:
        print(f'  0x{start:X}-0x{end:X}  {(end - start) / 2**20:.1f} MiB')


if __name__ == '__main__':
    main()
