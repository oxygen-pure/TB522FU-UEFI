#!/usr/bin/env python3
"""Assemble the mojito product boot image (host only, no device access).

Layout follows the SunUEFI piano product packaging that the product core
expects:

  kernel  = gzip(BootShim.bin + SILICIUM_UEFI.fd) + mojito board DTB
  ramdisk = app-payload.bin  (SUNUEFI-APPv1 header + SimpleInit.efi)

ABL decompresses the kernel, jumps to the BootShim (which copies the FD to its
link address and stores x0), and passes /chosen/linux,initrd-start/end for the
ramdisk.  The product core locates the APPv1 payload inside that initrd span and
verifies it against the compiled SHA256 pin.

The image is a full boot_a replacement (no request page / selector).  Android
is restored with the EDL baseline, exactly like the exp4..exp10 rounds.
"""
import argparse
import gzip
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

import os
YARP = Path(os.environ.get("MOJITO_ROOT", Path(__file__).resolve().parents[1]))
SUN = Path(os.environ.get("SUNUEFI_ROOT", YARP / "sources/uefi_ref/Project-SunUEFI"))
MU = SUN / "upstream/Mu-Silicium"
DEFAULT_FD = MU / "Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd"
BOOTSHIM = YARP / "private/analysis/BootShim_mojito.bin"
DTB = SUN / "vendor/mojito/dtb/mojito.dtb"
SIMPLEINIT = SUN / "artifacts/simpleinit/product/SimpleInit.efi"
MKBOOTIMG = MU / "Resources/Scripts/mkbootimg.py"
OUT_DIR = YARP / "private/analysis"
BOOT_PARTITION_BYTES = 96 * 1024 * 1024  # mojito boot_a/b: 100663296 bytes
STOCK_BOOT = Path(os.environ.get("MOJITO_STOCK_BOOT", YARP / "private/backup/yarp_backup/boot_a.img"))


def sha(data):
    return hashlib.sha256(data).hexdigest()


def app_payload():
    raw = SIMPLEINIT.read_bytes()
    if raw[:2] != b"MZ":
        raise SystemExit("SimpleInit.efi is not a PE image")
    header = struct.pack("<16sIIQ32s", b"SUNUEFI-APPv1\0", 1, 64,
                         len(raw), hashlib.sha256(raw).digest())
    return header + raw


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fd", type=Path, default=DEFAULT_FD)
    parser.add_argument("--out", type=Path,
                        default=OUT_DIR / "wrapped_boot_product.img")
    parser.add_argument("--header-version", type=int, default=4, choices=(3, 4))
    parser.add_argument("--kernel-name", type=Path,
                        default=OUT_DIR / "mojito_product_kernel.bin.gz-dtb")
    parser.add_argument("--payload-name", type=Path,
                        default=OUT_DIR / "mojito_product_app_payload.bin")
    parser.add_argument("--base-boot", type=Path, default=STOCK_BOOT,
                        help="stock boot.img whose header/footer structure is kept")
    parser.add_argument("--fresh", action="store_true",
                        help="build a bare mkbootimg image instead of rewriting the stock base")
    parser.add_argument("--no-ramdisk", action="store_true",
                        help="kernel-only boot image (v4: generic ramdisk lives in init_boot)")
    parser.add_argument("--v3-keep-avb", action="store_true",
                        help="header v3 with the APPv1 payload as the boot ramdisk; stock AVB "
                             "vbmeta blob/footer kept at their stock offsets (ABL v3 uses the "
                             "boot ramdisk and skips the v4 init_boot replacement)")
    args = parser.parse_args()
    for pth in (args.kernel_name, args.payload_name, args.out):
        Path(pth).parent.mkdir(parents=True, exist_ok=True)

    fd = args.fd.read_bytes()
    if len(fd) != 0x300000:
        raise SystemExit(f"unexpected FD size {len(fd)} (want 0x300000)")
    if struct.unpack_from("<I", fd, 44)[0] & 4 == 0:
        raise SystemExit("FD FV READ_STATUS is clear")
    shim = BOOTSHIM.read_bytes()
    if shim[56:60] != b"ARM\x64":
        raise SystemExit("BootShim image magic missing")
    if len(shim) != 432:
        raise SystemExit(f"unexpected BootShim size {len(shim)}")
    dtb = DTB.read_bytes()
    if struct.unpack_from(">I", dtb, 0)[0] != 0xD00DFEED:
        raise SystemExit("board DTB magic missing")
    payload = app_payload()

    kernel = gzip.compress(shim + fd, mtime=0) + dtb
    args.kernel_name.write_bytes(kernel)
    args.payload_name.write_bytes(payload)

    page = 4096
    if args.v3_keep_avb:
        args.header_version = 3
        subprocess.run([sys.executable, str(MKBOOTIMG),
                        "--header_version", "3",
                        "--kernel", str(args.kernel_name),
                        "--ramdisk", str(args.payload_name),
                        "-o", str(args.out)], check=True)
        base = bytearray(args.base_boot.read_bytes())
        f = base[-64:]
        mag, ver_major, ver_minor, orig, vb_off, vb_size = struct.unpack_from(">4sIIQQQ", f, 0)
        if mag != b"AVBf" or ver_major != 1 or base[vb_off:vb_off + 4] != b"AVB0":
            raise SystemExit("stock AVB footer/vbmeta not usable")
        blob = bytearray(args.out.read_bytes())
        if len(blob) > vb_off:
            raise SystemExit("v3 image overlaps the stock vbmeta offset")
        if len(blob) > BOOT_PARTITION_BYTES:
            raise SystemExit("product image exceeds boot partition")
        blob = blob + b"\x00" * (BOOT_PARTITION_BYTES - len(blob))
        blob[vb_off:vb_off + vb_size] = base[vb_off:vb_off + vb_size]
        blob[-64:] = f
        args.out.write_bytes(blob)
    elif args.fresh:
        subprocess.run([sys.executable, str(MKBOOTIMG),
                        "--header_version", str(args.header_version),
                        "--kernel", str(args.kernel_name),
                        "--ramdisk", str(args.payload_name),
                        "-o", str(args.out)], check=True)
        blob = args.out.read_bytes()
    else:
        # Keep the stock boot header (os_version/rollback metadata) and the AVB
        # footer the device already accepts; rewrite only kernel and ramdisk.
        # Every earlier exp3..exp10 image kept this same stock structure.
        base = bytearray(args.base_boot.read_bytes())
        if base[:8] != b"ANDROID!" or len(base) != BOOT_PARTITION_BYTES:
            raise SystemExit("unexpected stock boot base")
        if struct.unpack_from("<I", base, 40)[0] != args.header_version:
            raise SystemExit("stock boot header version differs")
        if struct.unpack_from("<I", base, 36)[0] not in (0, page):
            raise SystemExit("stock boot page size differs")
        struct.pack_into("<I", base, 8, len(kernel))
        base[page:page + len(kernel)] = kernel
        roff = page + ((len(kernel) + page - 1) // page) * page
        if args.no_ramdisk:
            struct.pack_into("<I", base, 12, 0)
        else:
            struct.pack_into("<I", base, 12, len(payload))
            base[roff:roff + len(payload)] = payload
        if base[-64:-60] != b"AVBf":
            raise SystemExit("stock AVB footer missing")
        footer_vbmeta = struct.unpack_from(">Q", base, len(base) - 64 + 20)[0]
        if not args.no_ramdisk and roff + len(payload) >= footer_vbmeta:
            raise SystemExit("product ramdisk overlaps the stock vbmeta")
        blob = bytes(base)
        args.out.write_bytes(blob)

    ks, rs = struct.unpack_from("<2I", blob, 8)
    if blob[:8] != b"ANDROID!" or struct.unpack_from("<I", blob, 40)[0] != args.header_version:
        raise SystemExit("mkbootimg header mismatch")
    if blob[page:page + ks] != kernel:
        raise SystemExit("boot image kernel bytes mismatch")
    roff = page + ((ks + page - 1) // page) * page
    if args.no_ramdisk:
        if rs != 0:
            raise SystemExit("boot image unexpectedly carries a ramdisk")
    else:
        if rs != len(payload) or blob[roff:roff + rs] != payload:
            raise SystemExit("boot image ramdisk offset mismatch")
    # Pad to the exact boot partition size so a whole-partition write/readback
    # hashes the same bytes the builder verified (no stale stock tail).
    if len(blob) > BOOT_PARTITION_BYTES:
        raise SystemExit("product image exceeds boot partition")
    blob = blob + b"\x00" * (BOOT_PARTITION_BYTES - len(blob))
    args.out.write_bytes(blob)
    # The kernel prefix must inflate to the shim and then the exact FD.
    inflated = gzip.decompress(kernel[:len(kernel) - len(dtb)])
    if inflated[:len(shim)] != shim or inflated[len(shim):] != fd:
        raise SystemExit("kernel gzip prefix is not BootShim+FD")
    if kernel[len(kernel) - len(dtb):] != dtb:
        raise SystemExit("appended DTB tail mismatch")

    result = {
        "image": str(args.out),
        "image_sha256": sha(blob),
        "image_bytes": len(blob),
        "header_version": args.header_version,
        "kernel_bytes": ks,
        "ramdisk_bytes": rs,
        "fd_sha256": sha(fd),
        "bootshim_sha256": sha(shim),
        "dtb_sha256": sha(dtb),
        "payload_sha256": sha(payload),
        "SimpleInit_bytes": len(payload) - 64,
        "device_boot_performed": False,
    }
    (OUT_DIR / "product-image.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
