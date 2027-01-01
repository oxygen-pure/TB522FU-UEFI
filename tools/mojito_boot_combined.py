#!/usr/bin/env python3
"""Assemble the mojito combined BOOT: stock Android GKI + UEFI payload.

Layout (file offsets; kernel-relative in comments):

  0x0000  stock BOOT v4 header (only kernel_size updated)
  0x1000  stock GKI Image + appended DTB (code1 patched to the selector)
          kernel+span+0x0000  request page (4 KiB, zeros = Android)
          kernel+span+0x1000  full startup picker (~31 KiB; 64 KiB slot)
          kernel+span+0x11000 combined BootShim (writes SUNUEFI-EMBEDv1)
          ...                 product FD (0x300000)
          ...                 APPv1 payload (header + SimpleInit.efi)
  ...     zero padding, stock AVB vbmeta blob and partition-end footer intact

Default boot: request page is zero -> selector jumps to the original Android
stext.  Writing target=1 (sector 73352) makes the selector enter the BootShim,
which copies the FD to 0xA7100000, records the APP location at 0xA7FFF100 and
jumps to EDK2.  The stock Android kernel is never replaced.
"""
import argparse
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

import os
YARP = Path(os.environ.get("MOJITO_ROOT", Path(__file__).resolve().parents[1]))
SUN = Path(os.environ.get("SUNUEFI_ROOT", YARP / "sources/uefi_ref/Project-SunUEFI"))


def find_stock_boot():
    env = os.environ.get("MOJITO_STOCK_BOOT")
    if env:
        return Path(env)
    generic = YARP / "private/backup/yarp_backup/boot_a.img"
    if generic.is_file():
        return generic
    for candidate in sorted(YARP.glob("private/backup_*/yarp_backup/boot_a.img")):
        return candidate
    return generic


STOCK = find_stock_boot()
FD = SUN / "upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd"
APP = YARP / "private/analysis/mojito_product_app_payload.bin"
SHIM_SRC = YARP / "tools/mojito_bootshim_embed.S"
SHIM_ELF = YARP / "private/analysis/BootShim_embed.elf"
SHIM_BIN = YARP / "private/analysis/BootShim_embed.bin"
_default_toolchain = YARP / "build/host-tools/usr/bin"
if not _default_toolchain.is_dir():
    _default_toolchain = SUN / "build/host-tools/usr/bin"
CLANG_BIN = Path(os.environ.get("MOJITO_TOOLCHAIN", _default_toolchain))
CLANG = CLANG_BIN / "clang"
OBJCOPY = CLANG_BIN / "llvm-objcopy"
OUT = YARP / "private/analysis/wrapped_boot_combined.img"
PART = 96 * 1024 * 1024
PAGE = 4096
SEL_KREL_OFF = 0x1000      # selector slot starts one page after the request page
SEL_SLOT = 0x10000         # 64 KiB: selector image (33 KiB) + private stack
SHIM_KREL_OFF = SEL_KREL_OFF + SEL_SLOT
SEL_DIR = YARP / "tools/mojito_bootselect"
FD_BASE = 0xA7100000
FD_SIZE = 0x300000
MAGIC = b"SUNUEFI-APPv1".ljust(16, b"\0")
# The shipped v7 APP payload uses the 26,824,704 B SimpleInit; the clean-room
# build (and the 2026-12-11 branding rebuild) uses 26,828,800 B. Both are
# accepted here; the product FD's compiled digest remains the real pin.
KNOWN_APP_BYTES = {26824704, 26828800}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def build_shim():
    if not CLANG.is_file() or not OBJCOPY.is_file():
        raise SystemExit("clang/llvm-objcopy not found")
    subprocess.run([str(CLANG), "--target=aarch64-linux-gnu", "-c", str(SHIM_SRC),
                    "-o", str(SHIM_ELF),
                    f"-DFD_BASE=0x{FD_BASE:X}", f"-DFD_SIZE=0x{FD_SIZE:X}"], check=True)
    subprocess.run([str(OBJCOPY), "-O", "binary", str(SHIM_ELF), str(SHIM_BIN)], check=True)
    raw = SHIM_BIN.read_bytes()
    if raw[56:60] != b"ARM\x64":
        raise SystemExit("shim ARMd header missing")
    return bytearray(raw)


def build_selector(span, stext, direct_uefi=False):
    out = YARP / "private/analysis/mojito_bootselect"
    env = dict(__import__("os").environ)
    env["PATH"] = str(CLANG_BIN) + ":" + env.get("PATH", "")
    # `make clean` must see the same OUT as the build; otherwise stale
    # selector objects (carrying the previous kernel's span/stext literals)
    # are silently reused and the Android branch jumps into the wrong address.
    subprocess.run(["make", "-C", str(SEL_DIR), "clean", f"OUT={out}"],
                   env=env, check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["make", "-C", str(SEL_DIR), f"OUT={out}",
                    f"MOJITO_SEL_KREL={span + SEL_KREL_OFF}",
                    f"MOJITO_STEXT={stext}",
                    f"MOJITO_SHIM_KREL={span + SHIM_KREL_OFF}",
                    f"MOJITO_SPAN={span}",
                    f"MOJITO_UEFI_ONLY={1 if direct_uefi else 0}",
                    f"SUN={SUN}",
                    "CC=clang", "LD=ld.lld", "OBJCOPY=llvm-objcopy"],
                   env=env, check=True, stdout=subprocess.DEVNULL)
    blob = (out / "selector.bin").read_bytes()
    # The entry's literal pool must carry exactly this build's constants.
    # This catches a stale OUT directory even if the Makefile changes.
    expected = struct.pack("<QQQ", span + SEL_KREL_OFF, stext,
                           span + SHIM_KREL_OFF)
    if expected not in blob:
        raise SystemExit("stale selector build: expected span/stext literals "
                         "not found (clean the OUT directory and rebuild)")
    nm = subprocess.check_output([str(CLANG_BIN / "llvm-nm"), "-n",
                                  str(out / "selector.elf")], text=True)
    image_end = 0
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == "__image_end":
            image_end = int(parts[0], 16)
    if not image_end or image_end > SEL_SLOT:
        raise SystemExit(f"selector image ({image_end}) exceeds slot ({SEL_SLOT})")
    return blob, image_end


def make_branch(from_off, to_off):
    delta = (to_off - from_off) // 4
    assert -(1 << 25) <= delta < (1 << 25), "branch out of range"
    return struct.pack("<I", 0x14000000 | (delta & 0x3FFFFFF))


def decode_branch(code):
    if code >> 26 != 5:
        return None
    delta = code & 0x3FFFFFF
    if delta & 0x2000000:
        delta -= 0x4000000
    return delta * 4


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stock", type=Path, default=STOCK)
    ap.add_argument("--fd", type=Path, default=FD)
    ap.add_argument("--app", type=Path, default=APP)
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--direct-uefi", action="store_true",
                    help="build a WOA-only boot_a that always enters UEFI "
                         "(no Android/UEFI picker and no request-page fallback)")
    args = ap.parse_args()
    (YARP / 'private/analysis').mkdir(parents=True, exist_ok=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)

    if not args.stock.is_file():
        raise SystemExit(
            f"stock boot image not found: {args.stock} "
            "(set MOJITO_STOCK_BOOT or pass --stock; see repro/device/README.md)")
    stock = bytearray(args.stock.read_bytes())
    fd = args.fd.read_bytes()
    app = args.app.read_bytes()
    if len(stock) != PART or stock[:8] != b"ANDROID!":
        raise SystemExit("unexpected stock boot base")
    if struct.unpack_from("<I", stock, 40)[0] != 4 or struct.unpack_from("<I", stock, 20)[0] != 1584:
        raise SystemExit("stock boot is not header v4")
    if len(fd) != FD_SIZE:
        raise SystemExit("product FD is not 0x300000 bytes")
    if app[:16] != MAGIC:
        raise SystemExit("APP payload magic missing")
    app_bytes = struct.unpack_from("<Q", app, 24)[0]
    if len(app) != 64 + app_bytes or app_bytes not in KNOWN_APP_BYTES:
        raise SystemExit("unexpected APP payload size")
    span = struct.unpack_from("<Q", stock, PAGE + 16)[0]
    stext = decode_branch(struct.unpack_from("<I", stock, PAGE + 4)[0])
    stext = None if stext is None else stext + 4
    if stext is None or not 64 <= stext < struct.unpack_from("<I", stock, 8)[0]:
        raise SystemExit("unexpected stock code1 branch")
    # stock AVB footer/vbmeta must stay untouched
    footer = stock[-64:]
    if footer[:4] != b"AVBf":
        raise SystemExit("stock AVB footer missing")
    _, _, _, _, vb_off, vb_size = struct.unpack_from(">4sIIQQQ", footer, 0)
    if stock[vb_off:vb_off + 4] != b"AVB0":
        raise SystemExit("stock vbmeta blob missing")

    shim = build_shim()
    selector, selector_end = build_selector(span, stext, args.direct_uefi)

    req = PAGE + span
    sel = req + SEL_KREL_OFF
    shim_off = req + SHIM_KREL_OFF
    fd_off = shim_off + len(shim)
    app_off = (fd_off + len(fd) + PAGE - 1) // PAGE * PAGE
    end = app_off + len(app)
    kernel_size = (end + PAGE - 1) // PAGE * PAGE
    if kernel_size > PART - 64:
        raise SystemExit("combined image exceeds the boot partition")
    if shim_off < vb_off + vb_size:
        raise SystemExit("payload would overlap the stock vbmeta blob")

    # Patch the shim metadata (kernel-relative values).
    shim_krel = span + SHIM_KREL_OFF
    app_krel = app_off - PAGE
    struct.pack_into("<QQQQ", shim, 24, shim_krel, app_krel - shim_krel,
                     len(app), 1)
    if struct.unpack_from("<I", shim, 0)[0] & 0xFC000000 != 0x10000000:
        raise SystemExit("shim does not start with ADR")

    out = bytearray(stock)
    # 1) code1 -> selector
    out[PAGE + 4:PAGE + 8] = make_branch(4, span + SEL_KREL_OFF)
    # 2) request page = zeros (Android default)
    out[req:req + PAGE] = bytes(PAGE)
    # 3) selector slot (zero padded) + shim + FD + APP
    out[sel:sel + SEL_SLOT] = bytes(SEL_SLOT)
    out[sel:sel + len(selector)] = selector
    out[shim_off:shim_off + len(shim)] = shim
    out[fd_off:fd_off + len(fd)] = fd
    out[app_off:app_off + len(app)] = app
    # 4) kernel_size covers the whole payload
    struct.pack_into("<I", out, 8, kernel_size)
    if bytes(out[vb_off:vb_off + vb_size]) != bytes(stock[vb_off:vb_off + vb_size]):
        raise SystemExit("stock vbmeta blob changed")
    if bytes(out[-64:]) != footer:
        raise SystemExit("stock AVB footer changed")
    args.out.write_bytes(out)

    # --- verification -------------------------------------------------------
    blob = args.out.read_bytes()
    if len(blob) != PART:
        raise SystemExit("output size mismatch")
    if struct.unpack_from("<I", blob, 8)[0] != kernel_size:
        raise SystemExit("kernel_size not written")
    if decode_branch(struct.unpack_from("<I", blob, PAGE + 4)[0]) + 4 != span + SEL_KREL_OFF:
        raise SystemExit("code1 does not target the selector")
    if blob[sel:sel + len(selector)] != selector:
        raise SystemExit("selector bytes mismatch")
    if blob[shim_off:shim_off + len(shim)] != bytes(shim):
        raise SystemExit("shim bytes mismatch")
    if blob[fd_off:fd_off + len(fd)] != fd:
        raise SystemExit("FD bytes mismatch")
    if blob[app_off:app_off + len(app)] != app:
        raise SystemExit("APP bytes mismatch")
    if any(blob[req:req + PAGE]):
        raise SystemExit("request page is not zero (must default to Android)")
    if blob[vb_off:vb_off + vb_size] != stock[vb_off:vb_off + vb_size] or blob[-64:] != footer:
        raise SystemExit("AVB metadata changed")

    result = {
        "image": str(args.out),
        "image_sha256": sha(blob),
        "image_bytes": len(blob),
        "kernel_size": kernel_size,
        "kernel_span": span,
        "stext_krel": stext,
        "request_page_file_offset": req,
        "request_page_sector": req // 512,
        "selector_file_offset": sel,
        "selector_bytes": len(selector),
        "selector_image_end": selector_end,
        "selector_slot": SEL_SLOT,
        "shim_file_offset": shim_off,
        "shim_bytes": len(shim),
        "shim_kernel_offset": shim_krel,
        "fd_file_offset": fd_off,
        "fd_sha256": sha(fd),
        "app_file_offset": app_off,
        "app_bytes": len(app),
        "app_span": len(app),
        "app_sha256": sha(app),
        "app_kernel_offset": app_krel,
        "stock_kernel_offset": PAGE,
        "stock_vbmeta_offset": vb_off,
        "vbmeta_preserved": True,
        "footer_preserved": True,
        "device_boot_performed": False,
    }
    (YARP / "private/analysis/combined-boot.json").write_text(
        json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
