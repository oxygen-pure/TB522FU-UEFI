#!/bin/bash
# Usage: ROOT=/path/to/mojito-workspace ./build-kernel.sh
# Workspace must contain: sources/uefi_ref/y900-linux,
# sources/uefi_ref/tb522fu-debian, twrp/prebuilts/..., private/linux/...
set -e
ROOT=${ROOT:?set ROOT to your mojito workspace}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
Y900=${Y900:-$ROOT/sources/uefi_ref/y900-linux}
CLANG=${CLANG:-$ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r522817/bin}
BUILD_TOOLS=${BUILD_TOOLS:-$ROOT/twrp/prebuilts/build-tools/linux-x86/bin}
TOOLROOT=${TOOLROOT:-$ROOT/private/linux/toolroot}
OUT=${OUT:-$ROOT/private/linux/build}
DEB=${DEB:-$ROOT/sources/uefi_ref/tb522fu-debian}
FRAGMENT=${FRAGMENT:-$HERE/linux-mojito.fragment}
INITRAMFS=${INITRAMFS:-$ROOT/private/linux/initramfs/initramfs.cpio}
cd "$Y900"
export PATH="$CLANG:$ROOT/private/linux/hostbin:$TOOLROOT/usr/bin:$BUILD_TOOLS:$PATH"
export M4="$TOOLROOT/usr/bin/m4"
export BISON_PKGDATADIR="$TOOLROOT/usr/share/bison"
# Debian port recipe (eccf7f8c + 113 patches): defconfig, then our
# repro/configs/linux-mojito.fragment (initramfs embedding, forced cmdline),
# then their RAM-probe fragment (proven USB/UFS display policy) merged last so
# its cmdline wins.  Override FRAGMENT/INITRAMFS/DEB/OUT/Y900/CLANG via env.
if [ ! -f "$OUT/.config" ]; then
  make O=$OUT ARCH=arm64 LLVM=1 defconfig
fi
./scripts/kconfig/merge_config.sh -m -O $OUT $OUT/.config \
  "$FRAGMENT" "$DEB/configs/ram-probe.fragment" >/dev/null
./scripts/config --file $OUT/.config --set-str INITRAMFS_SOURCE "$INITRAMFS"
# UFS is modular in the Debian RAM profile (they ship modules); our initramfs
# has none, so build the verified UFS HC + QMP PHY in.
./scripts/config --file $OUT/.config --enable SCSI_UFS_QCOM --enable PHY_QCOM_QMP_UFS
# Bring-up: run the Fedora rootfs without SELinux (injected units/fstab edits
# are unlabeled) and keep the Debian proven cmdline intact.
CMDLINE=$(grep -oP '(?<=^CONFIG_CMDLINE=").*(?="$)' $OUT/.config | head -1)
case "$CMDLINE" in *selinux=0*) ;; *) CMDLINE="$CMDLINE selinux=0" ;; esac
# UEFI chain: keep the EDL-return probe hook disabled. Its 600-second timer
# would otherwise emergency-restart a healthy system straight into 9008.
CMDLINE=${CMDLINE/qcom_scm.probe_edl_return=1/qcom_scm.probe_edl_return=0}
# Native display/touch stack (msm, dispcc, gpucc, gxclkctl, panel, backlight):
# the RAM-probe fragment blacklists them to keep fbcon/simpledrm alive.  The
# desktop build autoloads them at boot instead; camera/ath12k stay blacklisted
# (camera is loaded explicitly by mojito-camera.service on the Fedora side).
CMDLINE=$(python3 - "$CMDLINE" <<'PY'
import sys
drop = set("msm dispcc_sm8750 ktz8866 panel_novatek_nt36536 "
           "gpucc_sm8750 gxclkctl_kaanapali".split())
out = []
for tok in sys.argv[1].split():
    if tok.startswith("modprobe.blacklist="):
        names = [n for n in tok.split("=", 1)[1].split(",") if n and n not in drop]
        tok = "modprobe.blacklist=" + ",".join(names)
    out.append(tok)
print(" ".join(out))
PY
)
./scripts/config --file $OUT/.config --set-str CMDLINE "$CMDLINE"
make O=$OUT ARCH=arm64 LLVM=1 -j32 olddefconfig
make O=$OUT ARCH=arm64 LLVM=1 -j32 qcom/sm8750-lenovo-y900-acm.dtb
make O=$OUT ARCH=arm64 LLVM=1 -j32 Image
