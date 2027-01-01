#!/usr/bin/env python3
"""Build the mojito RAM-Linux initramfs from the YARP v7 recovery ramdisk.

The headless device has no serial console and no keyboard, so this initramfs is
kept deliberately small and scripted: it mounts the pseudo filesystems, mounts
the root partition named on the kernel command line, and switch-roots into it.
The aarch64 userspace pieces (toybox, sgdisk, f2fs/e2fs tools) are taken from
the already-built YARP recovery ramdisk; only their bionic dependency closure
is copied so the archive stays well under the product's 16 MiB initrd limit.

Usage: python3 repro/configs/mojito_ramlinux_initramfs.py
"""
import gzip
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(os.environ.get("MOJITO_ROOT", Path(__file__).resolve().parents[2]))
KIT = Path(__file__).resolve().parents[2]
# ROOT defaults to this checkout; set MOJITO_ROOT to your YARP workspace root
# when private/ and builds/ live outside the repo (e.g. release/TB522FU-UEFI).
YARP_IMG = Path(os.environ.get(
    "YARP_IMG",
    ROOT / "builds/YARP-4.0.0-16-TB522FU-yarp-local-landscape-v7-20261206.img"))
OUT = Path(os.environ.get("INITRAMFS_OUT", ROOT / "private/linux/initramfs"))
READELF = Path(os.environ.get(
    "READELF",
    ROOT / "twrp/prebuilts/clang/host/linux-x86/clang-r522817/bin/llvm-readelf"))

BINARIES = ["sh", "toybox", "sgdisk", "fsck.f2fs", "make_f2fs", "mke2fs"]
SYMLINKS = {
    "resize.f2fs": "fsck.f2fs",
    "mkfs.f2fs": "make_f2fs",
    "mkfs.ext4": "mke2fs",
    "mount": "toybox", "umount": "toybox", "switch_root": "toybox",
    "dd": "toybox", "cat": "toybox", "ls": "toybox", "ln": "toybox",
    "mkdir": "toybox", "sync": "toybox", "dmesg": "toybox", "sleep": "toybox",
    "poweroff": "toybox", "reboot": "toybox", "blockdev": "toybox",
}


def unpack_ramdisk() -> Path:
    tmp = ROOT / "private/linux/yarp_ramdisk.cpio"
    if not tmp.exists():
        subprocess.run([sys.executable, str(KIT / "tools/unpack_bootimg.py"),
                        "--boot_img", str(YARP_IMG), "--out", str(ROOT / "private/linux/yarp_unpack")],
                       check=True, stdout=subprocess.DEVNULL)
        raw = (ROOT / "private/linux/yarp_unpack/ramdisk").read_bytes()
        sys.path.insert(0, str(KIT / "tools"))
        import lz4legacy
        tmp.write_bytes(lz4legacy.lz4_legacy_decompress(raw))
    out = ROOT / "private/linux/yarp_ramdisk_root"
    if not out.exists():
        blob = tmp.read_bytes()
        pos = 0
        while pos + 6 <= len(blob) and blob[pos:pos + 6] == b"070701":
            f = [int(blob[pos + 6 + i * 8:pos + 6 + (i + 1) * 8], 16) for i in range(13)]
            namesize, filesize, mode = f[11], f[6], f[1]
            name = blob[pos + 110:pos + 110 + namesize - 1].decode(errors="replace")
            start = (pos + 110 + namesize + 3) & ~3
            data = blob[start:start + filesize]
            pos = (start + filesize + 3) & ~3
            if name == "TRAILER!!!":
                break
            dst = out / name
            if mode & 0o170000 == 0o040000:
                dst.mkdir(parents=True, exist_ok=True)
            elif data:
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(data)
    return out


def needed_libs(elf: Path) -> list[str]:
    out = subprocess.run([str(READELF), "-d", str(elf)], capture_output=True, text=True).stdout
    libs = []
    for line in out.splitlines():
        if "NEEDED" in line and "[" in line:
            libs.append(line.split("[")[1].split("]")[0])
    return libs


def lib_closure(root: Path, names: list[str]) -> set[str]:
    seen = set()
    todo = list(names)
    lib64 = root / "system/lib64"
    while todo:
        name = todo.pop()
        if name in seen:
            continue
        p = lib64 / name
        if not p.exists():
            continue
        seen.add(name)
        todo.extend(needed_libs(p))
    return seen


def write_cpio(dst: Path, files: list[tuple[str, int, bytes]], links: list[tuple[str, str]],
               dirs: list[tuple[str, int]], nodes: list[tuple[str, int, tuple[int, int]]]) -> None:
    """newc archive. Directories must precede their children: the kernel's
    initramfs unpacker creates files only inside directories named by an
    explicit archive entry (it never mkdir -p's parents)."""
    buf = bytearray()
    ino = 1

    def entry(name: str, mode: int, data: bytes, linkname: str = "",
              rdev: tuple[int, int] = (0, 0)) -> None:
        nonlocal ino
        name_b = name.encode() + b"\0"
        # newc symlinks carry the target path as the file body; a zero-length
        # body would produce a dangling link and /init's shebang lookup fails.
        if linkname:
            data = linkname.encode() + b"\0"
        fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, rdev[0], rdev[1],
                  len(name_b), 0]
        hdr = b"070701" + b"".join(b"%08X" % f for f in fields)
        buf.extend(hdr)
        buf.extend(name_b)
        buf.extend(b"\0" * ((-(len(hdr) + len(name_b))) % 4))
        buf.extend(data)
        buf.extend(b"\0" * ((-len(data)) % 4))
        ino += 1

    for name, mode in dirs:
        entry(name, mode, b"")
    for name, mode, data in files:
        entry(name, mode, data)
    for name, target in links:
        entry(name, 0o120777, b"", target)
    for name, mode, rdev in nodes:
        entry(name, mode, b"", "", rdev)
    entry("TRAILER!!!", 0, b"")
    dst.write_bytes(bytes(buf))


def main() -> None:
    src = unpack_ramdisk()
    OUT.mkdir(parents=True, exist_ok=True)

    bins = []
    for name in BINARIES:
        p = src / "system/bin" / name
        if not p.exists():
            raise SystemExit(f"missing {p}")
        bins.append(p)
    libs = lib_closure(src, [n for b in bins for n in needed_libs(b)])
    print(f"bins={len(bins)} libs={len(libs)}: {' '.join(sorted(libs))}")

    init = """#!/system/bin/sh
# Runs after the static /init mounted proc/sys/dev/tmpfs/configfs.
export PATH=/system/bin
say() { echo "[init] $*"; }
say "script start pid=$$"
say "dev=[$(ls /dev 2>/dev/null | tr '\n' ' ')]"
say "partitions: $(cat /proc/partitions 2>/dev/null | tail -n +3 | tr '\n' ' ')"
# USB CDC-ACM console: the host gets /dev/ttyACM0 and a shell on ttyGS0.
G=/config/usb_gadget/g1
mkdir -p $G && say "gadget dir ok" || say "gadget dir FAIL"
echo 0x1d6b > $G/idVendor
echo 0x0104 > $G/idProduct
echo 0x0100 > $G/bcdDevice
echo 0x0200 > $G/bcdUSB
mkdir -p $G/strings/0x409
echo mojito > $G/strings/0x409/serialnumber
echo mojito > $G/strings/0x409/manufacturer
echo "mojito RAM Linux" > $G/strings/0x409/product
mkdir -p $G/configs/c.1
mkdir -p $G/functions/acm.usb0 && say "acm function ok" || say "acm function FAIL"
ln -s $G/functions/acm.usb0 $G/configs/c.1/ 2>/dev/null
# USB-NCM network function: the host gets a USB Ethernet interface without
# any loadable modules. Bind failure falls back to ACM-only below.
mkdir -p $G/functions/ncm.usb0
echo 02:11:22:33:44:55 > $G/functions/ncm.usb0/dev_addr
echo 02:11:22:33:44:66 > $G/functions/ncm.usb0/host_addr
ln -s $G/functions/ncm.usb0 $G/configs/c.1/ 2>/dev/null
# The dwc3 glue probes late (deferred probe + role notification), so wait for
# the UDC to appear instead of sampling once at boot.
i=0
UDC=""
while [ $i -lt 90 ]; do
  UDC=$(ls /sys/class/udc 2>/dev/null)
  [ -n "$UDC" ] && break
  sleep 1
  i=$((i+1))
done
say "udc=[$UDC] after ${i}s"
if [ -n "$UDC" ]; then
  if echo "$UDC" > $G/UDC 2>/dev/null; then
    say "usb acm+ncm bound on ttyGS0"
  else
    say "acm+ncm bind FAIL; retry with acm-only"
    rm -f $G/configs/c.1/ncm.usb0
    sleep 1
    echo "$UDC" > $G/UDC && say "acm-only bound" || say "acm bind FAIL"
  fi
fi
say "scanning block devices"
  for p in /dev/sda17 /dev/sda* /dev/sdb* /dev/mmcblk*p*; do
    [ -b "$p" ] || continue
    say "try $p"
    # Current A-plan root is single-partition sda17 (btrfs subvol=root);
    # the explicit sda19 form is kept only as a historical fallback for the
    # old 128G two-device layout.
    for opt in "-t btrfs -o rw,subvol=root,device=/dev/sda19" \
               "-t btrfs -o rw,subvol=root" \
               "-t ext4 -o rw" "-t btrfs -o rw"; do
    if mount $opt "$p" /newroot 2>/dev/null; then
      if [ -e /newroot/etc/os-release ]; then
        say "root $p mounted ($opt)"
        # Serial console: a shell started HERE survives switch_root and enters
        # the target via /proc/1/root.  It must not depend on the target root
        # being writable or on its systemd starting a getty: the 2026-12-13
        # in-place clean room booted to the panel login with no serial console
        # when the injected serial-getty unit did not start.  The shell is
        # started before the switch and retries until the target's PID 1 root
        # appears, then chroots into it.
        if [ -c /dev/ttyGS0 ]; then
          (
            sleep 15
            i=0
            while [ $i -lt 60 ]; do
              [ -x /proc/1/root/bin/bash ] && break
              [ -x /proc/1/root/bin/sh ] && break
              sleep 2
              i=$((i+1))
            done
            if [ -x /proc/1/root/bin/bash ]; then
              exec /system/bin/toybox chroot /proc/1/root /bin/bash -c 'export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin; exec /bin/bash -i'
            fi
            if [ -x /proc/1/root/bin/sh ]; then
              exec /system/bin/toybox chroot /proc/1/root /bin/sh -i
            fi
            exec sh -i
          ) < /dev/ttyGS0 > /dev/ttyGS0 2>&1 &
          say "rescue console armed on ttyGS0"
        fi
        mkdir -p /newroot/var/log 2>/dev/null
        echo "mojito-initramfs root=$p opt=$opt ttyGS0=$(ls /dev/ttyGS0 2>/dev/null)" >> /newroot/var/log/mojito-initramfs.log 2>/dev/null
        # The cloud image fstab references UUIDs of the original cloud ESP;
        # overwrite it (toybox here has no mv) so systemd does not fail
        # local-fs.target on missing devices.
        echo "# mojito: cloud-image fstab disabled (device UUIDs differ)" > /newroot/etc/fstab
        # Cloud images ship a locked root; unlock it with a known password so
        # sulogin/getty/logins work (grep+cat exist, mv/sed do not).
        # NOTE: single quotes are required.  With double quotes the shell
        # expands "$6$m5Qk..." as positional/variable references and writes a
        # truncated root line (found in the 2026-12-13 clean-room run).
        if [ -f /newroot/etc/shadow ]; then
          (grep -v "^root:" /newroot/etc/shadow; echo 'root:$6$m5QkofJjP6CvO82o$xc7AXecVFq3MSB2FOGMyFbEZdK/KCqS8DRq63SdNIC5GuhXL71GUmY9n.cxnQzKPOZ4mDiEho11rJI9CQVL6U0:19000:0:99999:7:::') > /newroot/etc/shadow.mojito
          cat /newroot/etc/shadow.mojito > /newroot/etc/shadow
          echo "root unlocked (password: mojito)"
        fi
        say "rescue console prepared"
        sync
        exec /switchroot
      fi
      umount /newroot
    fi
  done
done
say "root not found"
say "summary: udc=[$(ls /sys/class/udc 2>/dev/null)] ttyGS=[$(ls /dev/ttyGS* 2>/dev/null)]"
say "dropping to shell"
if [ -c /dev/ttyGS0 ]; then
  sh -i < /dev/ttyGS0 > /dev/ttyGS0 2>&1 &
fi
exec sh
"""
    init_bin = ROOT / "private/linux/initramfs_bin/init"
    switchroot_bin = ROOT / "private/linux/initramfs_bin/switchroot"
    files = [("init", 0o100755, init_bin.read_bytes()),
             ("switchroot", 0o100755, switchroot_bin.read_bytes()),
             ("init.sh", 0o100755, init.encode())]
    files.append(("system/bin/linker64", 0o100755, (src / "system/bin/linker64").read_bytes()))
    for b in bins:
        files.append((f"system/bin/{b.name}", 0o100755, b.read_bytes()))
    for lib in sorted(libs):
        files.append((f"system/lib64/{lib}", 0o100644, (src / "system/lib64" / lib).read_bytes()))
    links = [(f"system/bin/{k}", f"/system/bin/{v}") for k, v in SYMLINKS.items()]

    cpio = OUT / "initramfs.cpio"
    dirs = [("dev", 0o40755), ("system", 0o40755),
            ("system/bin", 0o40755), ("system/lib64", 0o40755)]
    nodes = [("dev/console", 0o20600, (5, 1)), ("dev/null", 0o20666, (1, 3))]
    write_cpio(cpio, files, links, dirs, nodes)
    gz = OUT / "initramfs.cpio.gz"
    gz.write_bytes(gzip.compress(cpio.read_bytes(), 9))
    print(f"initramfs: {cpio} {cpio.stat().st_size} B -> {gz} {gz.stat().st_size} B")


if __name__ == "__main__":
    main()
