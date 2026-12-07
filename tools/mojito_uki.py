#!/usr/bin/env python3
"""Build a systemd UKI (Unified Kernel Image) the way systemd's ukify does.

SunUEFI boots installed Linux only from a real UKI: the ESP's
\\EFI\\BOOT\\BOOTAA64.EFI is loaded as an EFI application, systemd-stub's
direct-entry path then LoadImage()s the embedded .linux PE as a memory-mapped
image, and the firmware validates that inner image (PianoUkiImage.c /
PianoProductCore.c ValidateDirectKernel).  ukify is not available here, so this
tool appends the extra PE sections with the exact algorithm from systemd
v262.2 src/ukify/ukify.py (pe_add_sections):

  - section headers fill the gap between the last stub header and SizeOfHeaders
  - VirtualAddress continues after the last section, aligned to 4 KiB
  - PointerToRawData/SizeOfRawData are 512-byte aligned
  - .linux additionally gets IMAGE_SCN_CNT_CODE, the rest stay initialized data
  - SizeOfInitializedData/SizeOfImage are updated; checksum is recomputed

Usage:
  python3 tools/mojito_uki.py --stub stub.efi --image Image --out BOOTAA64.EFI \
      [--cmdline "text"] [--cmdline-file f] [--osrel-file f] [--initrd f]

The tool also self-checks the result with a port of PianoUkiImageKernel() and
PianoUkiImageVerifyCode() so a bad UKI is rejected on the host, not on device.
"""
import argparse
import struct
import sys
from pathlib import Path

FILE_ALIGN = 0x200
SECTION_ALIGN = 0x1000
SCN_CODE = 0x00000020
SCN_INIT_DATA = 0x00000040
SCN_MEM_READ = 0x40000000

DEFAULT_OSREL = """\
NAME="Fedora Linux"
ID=fedora
VERSION="45 (Cloud Edition)"
VERSION_ID=45
PRETTY_NAME="Fedora Linux 45 (Cloud Edition)"
"""


def align(value: int, alignment: int) -> int:
    return (value + alignment - 1) // alignment * alignment


def pe_checksum(data: bytearray) -> int:
    opt = struct.unpack_from("<I", data, 0x3C)[0] + 24
    checksum_off = opt + 64
    total = 0
    for offset in range(0, len(data) - 1, 2):
        if checksum_off <= offset < checksum_off + 4:
            continue
        total += data[offset] | (data[offset + 1] << 8)
        total = (total & 0xFFFF) + (total >> 16)
    if len(data) & 1:
        total += data[-1]
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + len(data)) & 0xFFFFFFFF


def parse_pe(data: bytes) -> dict:
    if len(data) < 64 or data[:2] != b"MZ":
        raise SystemExit("not a PE image (no MZ)")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("not a PE image (no PE signature)")
    machine, count = struct.unpack_from("<HH", data, pe + 4)
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    if opt + 112 > len(data):
        raise SystemExit("truncated optional header")
    return {
        "pe": pe, "machine": machine, "count": count, "opt": opt,
        "opt_size": opt_size,
        "magic": struct.unpack_from("<H", data, opt)[0],
        "file_align": struct.unpack_from("<I", data, opt + 36)[0],
        "section_align": struct.unpack_from("<I", data, opt + 32)[0],
        "image_bytes": struct.unpack_from("<I", data, opt + 56)[0],
        "headers": struct.unpack_from("<I", data, opt + 60)[0],
        "subsystem": struct.unpack_from("<H", data, opt + 68)[0],
        "table": opt + opt_size,
    }


def sections(data: bytes, info: dict) -> list[dict]:
    out = []
    for i in range(info["count"]):
        at = info["table"] + i * 40
        name = data[at:at + 8].rstrip(b"\0")
        vsize, va, raw_size, raw = struct.unpack_from("<IIII", data, at + 8)
        chars = struct.unpack_from("<I", data, at + 36)[0]
        out.append({"at": at, "name": name, "vsize": vsize, "va": va,
                    "raw_size": raw_size, "raw": raw, "chars": chars})
    return out


def build_uki(stub: bytes, extras: list[tuple[str, bytes, bool]]) -> bytes:
    """extras: (name, content, is_code) in append order."""
    info = parse_pe(stub)
    if info["magic"] != 0x20B or info["machine"] != 0xAA64 or info["subsystem"] != 10:
        raise SystemExit("stub is not an AArch64 PE32+ EFI application")
    secs = sections(stub, info)
    data = bytearray(stub)

    # ukify: drop an aligned trailing symbol/string table if present.
    ptr_to_syms, n_syms = struct.unpack_from("<II", data, info["pe"] + 12)
    if ptr_to_syms:
        table_size = 18 * n_syms
        if ptr_to_syms + table_size + 4 <= len(data):
            str_size = struct.unpack_from("<I", data, ptr_to_syms + table_size)[0]
            table_size += str_size
        if ptr_to_syms + table_size == len(data):
            data = data[:ptr_to_syms]
            struct.pack_into("<II", data, info["pe"] + 12, 0, 0)
            secs = sections(bytes(data), info)

    # Normalize like ukify's old-stub fixup (no-op on the pinned Debian stub).
    for i, section in enumerate(secs):
        old_raw, old_size = section["raw"], section["raw_size"]
        new_raw = align(old_raw, FILE_ALIGN)
        new_size = align(old_size, FILE_ALIGN)
        if (new_raw, new_size) == (old_raw, old_size):
            continue
        pad_pre, pad_post = new_raw - old_raw, new_size - old_size
        for later in secs[i + 1:]:
            later["raw"] += pad_pre + pad_post
        data = (data[:old_raw] + bytes(pad_pre) + data[old_raw:old_raw + old_size]
                + bytes(pad_post) + data[old_raw + old_size:])
        struct.pack_into("<II", data, section["at"] + 20, new_raw, new_size)
        section["raw"], section["raw_size"] = new_raw, new_size

    # Header slack must hold the new section headers.
    headers = align(struct.unpack_from("<I", data, info["opt"] + 60)[0], FILE_ALIGN)
    struct.pack_into("<I", data, info["opt"] + 60, headers)
    header_end = info["table"] + len(secs) * 40
    needed = (len(secs) + len(extras)) * 40
    if info["table"] + needed > headers:
        raise SystemExit(f"no room for {len(extras)} extra section headers")

    last = secs[-1]
    next_va = align(last["va"] + last["vsize"], SECTION_ALIGN)
    initialized = struct.unpack_from("<I", data, info["opt"] + 8)[0]
    count = info["count"]

    for name, content, is_code in extras:
        if not content:
            raise SystemExit(f"empty section {name}")
        if name.encode().ljust(8, b"\0")[:8] in (s["name"] + b"\0" * 8 for s in secs):
            raise SystemExit(f"{name} already exists in the stub")
        at = info["table"] + count * 40
        raw = align(len(data), FILE_ALIGN)
        raw_size = align(len(content), FILE_ALIGN)
        va = next_va
        header = bytearray(40)
        header[:len(name)] = name.encode()
        struct.pack_into("<IIII", header, 8, len(content), va, raw_size, raw)
        chars = SCN_MEM_READ | (SCN_CODE if is_code else SCN_INIT_DATA)
        struct.pack_into("<I", header, 36, chars)
        data[at:at + 40] = header
        data += bytes(raw - len(data)) + content + bytes(raw_size - len(content))
        initialized += len(content)
        count += 1
        next_va = align(va + len(content), SECTION_ALIGN)

    struct.pack_into("<H", data, info["pe"] + 6, count)
    struct.pack_into("<I", data, info["opt"] + 8, initialized)
    struct.pack_into("<I", data, info["opt"] + 56, next_va)
    struct.pack_into("<I", data, info["opt"] + 64, 0)
    struct.pack_into("<I", data, info["opt"] + 64, pe_checksum(data))
    return bytes(data)


# --- host port of the firmware's UKI checks -------------------------------

def uki_kernel(loaded: bytes) -> tuple[int, int, int]:
    """Returns (.linux raw offset, virtual size, RVA) as PianoUkiImageKernel sees it."""
    if len(loaded) < 64 or loaded[:2] != b"MZ":
        raise SystemExit("PianoUkiImage: no MZ")
    pe = struct.unpack_from("<I", loaded, 60)[0]
    if pe < 64 or pe + 24 > len(loaded) or loaded[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("PianoUkiImage: bad PE")
    machine, count = struct.unpack_from("<HH", loaded, pe + 4)
    opt_size = struct.unpack_from("<H", loaded, pe + 20)[0]
    if machine != 0xAA64 or not count or count > 96 or not 112 <= opt_size <= 240:
        raise SystemExit("PianoUkiImage: bad header fields")
    opt = pe + 24
    magic = struct.unpack_from("<H", loaded, opt)[0]
    image_bytes = struct.unpack_from("<I", loaded, opt + 56)[0]
    headers = struct.unpack_from("<I", loaded, opt + 60)[0]
    subsystem = struct.unpack_from("<H", loaded, opt + 68)[0]
    if magic != 0x20B or subsystem != 10 or not image_bytes or headers > image_bytes:
        raise SystemExit("PianoUkiImage: not PE32+/EFI app")
    table = opt + opt_size
    found = None
    for i in range(count):
        at = table + 40 * i
        if at + 40 > len(loaded):
            raise SystemExit("PianoUkiImage: section table truncated")
        name = loaded[at:at + 8]
        size, rva = struct.unpack_from("<II", loaded, at + 8)
        if size and (rva < headers or rva + size > image_bytes):
            raise SystemExit("PianoUkiImage: section outside image")
        if name == b".linux\0\0":
            if found is not None or size < 64:
                raise SystemExit("PianoUkiImage: bad .linux")
            raw = struct.unpack_from("<I", loaded, at + 20)[0]
            found = (raw, size, rva)
    if found is None:
        raise SystemExit("PianoUkiImage: no .linux")
    return found


def kernel_pe(content: bytes) -> dict:
    if len(content) < 64 or content[:2] != b"MZ":
        raise SystemExit("kernel: no MZ")
    pe = struct.unpack_from("<I", content, 60)[0]
    if pe + 24 > len(content) or content[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("kernel: bad PE")
    machine, count = struct.unpack_from("<HH", content, pe + 4)
    opt_size = struct.unpack_from("<H", content, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", content, opt)[0]
    subsystem = struct.unpack_from("<H", content, opt + 68)[0]
    image_bytes = struct.unpack_from("<I", content, opt + 56)[0]
    if machine != 0xAA64 or magic != 0x20B or subsystem != 10:
        raise SystemExit("kernel: not an AArch64 EFI image")
    table = opt + opt_size
    secs = []
    for i in range(count):
        at = table + 40 * i
        name = content[at:at + 8].rstrip(b"\0")
        vsize, va, raw_size, raw = struct.unpack_from("<IIII", content, at + 8)
        chars = struct.unpack_from("<I", content, at + 36)[0]
        secs.append((name, vsize, va, raw_size, raw, chars))
    return {"image_bytes": image_bytes, "sections": secs}


def self_check(uki: bytes) -> None:
    linux_off, linux_size, linux_rva = uki_kernel(uki)
    content = uki[linux_off:linux_off + linux_size]
    kernel = kernel_pe(content)
    if kernel["image_bytes"] < linux_size:
        raise SystemExit("kernel SizeOfImage smaller than .linux")
    for name, vsize, va, raw_size, raw, chars in kernel["sections"]:
        if not chars & 0x20000000:
            continue
        if not raw_size:
            continue
        if va + raw_size > len(content) or raw + raw_size > len(content):
            raise SystemExit(f"kernel section {name} outside file")
        if content[va:va + raw_size] != content[raw:raw + raw_size]:
            raise SystemExit(
                f"kernel code section {name} does not satisfy direct-entry identity "
                f"(rva {va:#x} raw {raw:#x})")
    print(f"self-check OK: .linux {linux_size} B raw {linux_off:#x} rva {linux_rva:#x}; "
          f"kernel SizeOfImage {kernel['image_bytes']} B; sections "
          + ", ".join(f"{n.decode()}={v}" for n, v, *_ in kernel["sections"]))


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--stub", type=Path, required=True)
    ap.add_argument("--image", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cmdline", default=None)
    ap.add_argument("--cmdline-file", type=Path, default=None)
    ap.add_argument("--osrel-file", type=Path, default=None)
    ap.add_argument("--initrd", type=Path, default=None)
    args = ap.parse_args()

    stub = args.stub.read_bytes()
    image = args.image.read_bytes()
    if args.cmdline_file:
        cmdline = args.cmdline_file.read_text()
    elif args.cmdline is not None:
        cmdline = args.cmdline
    else:
        cmdline = ""
    osrel = args.osrel_file.read_text() if args.osrel_file else DEFAULT_OSREL

    extras = [(".osrel", osrel.encode(), False)]
    if cmdline.strip():
        extras.append((".cmdline", cmdline.rstrip("\n").encode() + b"\0", False))
    if args.initrd:
        extras.append((".initrd", args.initrd.read_bytes() + bytes(4 - (args.initrd.stat().st_size % 4)),
                       False))
    extras.append((".linux", image, True))

    uki = build_uki(stub, extras)
    args.out.write_bytes(uki)
    print(f"UKI: {args.out} {len(uki)} B (stub {len(stub)} B, image {len(image)} B)")
    self_check(uki)


if __name__ == "__main__":
    main()
