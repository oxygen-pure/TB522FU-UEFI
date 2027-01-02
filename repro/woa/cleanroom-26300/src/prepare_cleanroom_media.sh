#!/usr/bin/env bash
# Prepare the official 26300 cleanroom installation media and helper ESP.
#
# Usage:
#   STAGE=/path/to/stage ESP_BACKUP=/path/to/esp_current.img \
#     prepare_cleanroom_media.sh <official-26300.iso> <work-dir>
#
# The stage directory must contain (normally produced by repro/woa/build_all.sh):
#   mjt_init.exe
#   mojito_link.exe
#   mojito_ufs/{mojito_ufs.inf,mojito_ufs.cat,mojito_ufs.sys}
#   mojito_touch/{mojito_touch.inf,mojito_touch.cat,mojito_touch.sys}
#   mjt.crt
#
# Environment:
#   STAGE       staging directory (default: $WORK/stage)
#   ESP_BACKUP  current 1 GiB ESP image from edl_backup.sh (required unless ESP_FRESH=1)
#   ESP_FRESH=1 create a new 1 GiB FAT32 4Kn ESP from the official ISO instead of
#               cloning ESP_BACKUP (pure-stock Plan B / no ESP backup yet)
#   LAYOUT_PLAN=a|b layout plan (default a); b requires a plan-b helper and
#               auto-rebuilds stage/mjt_init.exe when SDK_PKG is set
#   ESP_OUT     output helper ESP (default: $WORK/esp_install_26300_v2.img)
#   WIMLIB      wimlib-imagex binary (default: wimlib-imagex)
#   SDK_PKG, CLANG_BIN, CERT
#               optional; used to build mjt_init.exe if it is missing.
#               CERT defaults to $STAGE/mjt.crt when present so the rebuilt
#               helper embeds the same test certificate as the staged drivers.
#   ALLOW_OTHER_ISO=1  skip the pinned ISO SHA-256 check
#   REUSE_EXTRACT=1    reuse $WORK/iso_extract/{install.wim,boot.wim}
#   REUSE_INSTALL_IMG=1 reuse existing $WORK/win_install_9g.img
#
# Outputs:
#   $WORK/iso_extract/{install.wim,boot.wim}
#   $WORK/boot_winpe_cleanroom_26300_v2.wim
#   $WORK/win_install_9g.img
#   $ESP_OUT (default $WORK/esp_install_26300_v2.img)
set -euo pipefail
ISO=${1:?usage: $0 <official-26300.iso> <work-dir>}
WORK=${2:?usage: $0 <official-26300.iso> <work-dir>}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../../../.." && pwd)
STAGE=${STAGE:-$WORK/stage}
ESP_BACKUP=${ESP_BACKUP:-}
ESP_OUT=${ESP_OUT:-$WORK/esp_install_26300_v2.img}
WIMLIB=${WIMLIB:-wimlib-imagex}
EXPECTED_ISO_SHA=cd573df724862300895d0f5d0836e663756d22cc4e964c752efdc05b4fc09e8b
EXPECTED_BOOTMGR_SHA=aac2b943640317b5e88ee3530fae675a5d3b0594460d0df016cba3afdeeff235
LOG=$WORK/prepare_media.log
mkdir -p "$WORK"
: > "$LOG"
log(){ echo "[$(date +%H:%M:%S)] $*" | tee -a "$LOG"; }
die(){ echo "ERROR: $*" >&2; echo "ERROR: $*" >> "$LOG"; exit 1; }

for t in 7z python3 mkntfs ntfscp sha256sum; do
  command -v "$t" >/dev/null || die "missing host tool: $t"
done
[ -x "$(command -v "$WIMLIB" 2>/dev/null || true)" ] || die "missing wimlib-imagex (or set WIMLIB=...)"
[ -d "$STAGE" ] || die "missing stage directory: $STAGE"
mkdir -p "$WORK/iso_extract" "$WORK/iso_full" "$WORK/iso_boot"

if [ "${REUSE_EXTRACT:-0}" != 1 ] || [ ! -f "$WORK/iso_extract/install.wim" ] || [ ! -f "$WORK/iso_extract/boot.wim" ]; then
  [ -f "$ISO" ] || die "missing ISO: $ISO"
  ISO_SHA=$(sha256sum "$ISO" | awk '{print $1}')
  log "ISO sha256=$ISO_SHA"
  if [ "${ALLOW_OTHER_ISO:-0}" != 1 ]; then
    [ "$ISO_SHA" = "$EXPECTED_ISO_SHA" ] || die "ISO hash mismatch; expected $EXPECTED_ISO_SHA (set ALLOW_OTHER_ISO=1 to override)"
  fi
  log "[1] extracting official install.wim / boot.wim"
  7z x -y -o"$WORK/iso_extract" "$ISO" sources/install.wim sources/boot.wim >/dev/null
  # 7-Zip >= 26 preserves the archive directory prefix for named files
  # (iso_extract/sources/install.wim); older builds extracted flat.
  for w in install.wim boot.wim; do
    if [ ! -f "$WORK/iso_extract/$w" ] && [ -f "$WORK/iso_extract/sources/$w" ]; then
      mv -f "$WORK/iso_extract/sources/$w" "$WORK/iso_extract/$w"
    fi
  done
  rmdir "$WORK/iso_extract/sources" 2>/dev/null || true
  log "[2] extracting official EFI boot files"
  rm -rf "$WORK/iso_full" "$WORK/iso_boot"
  mkdir -p "$WORK/iso_full" "$WORK/iso_boot"
  7z x -y -o"$WORK/iso_full" "$ISO" 'efi/microsoft/boot' 'boot/boot.sdi' >/dev/null
  if ! find "$WORK/iso_full" -type d -ipath '*/microsoft/boot' | grep -q .; then
    rm -rf "$WORK/iso_full"; mkdir -p "$WORK/iso_full"
    7z x -y -o"$WORK/iso_full" "$ISO" 'EFI/Microsoft/Boot' 'boot/boot.sdi' >/dev/null
  fi
  7z x -y -o"$WORK/iso_boot" "$ISO" 'efi/boot/bootaa64.efi' 'efi/microsoft/boot/bcd' >/dev/null || \
    7z x -y -o"$WORK/iso_boot" "$ISO" 'EFI/Boot/bootaa64.efi' 'EFI/Microsoft/Boot/bcd' >/dev/null
else
  log "[1] reusing existing extracted WIM files"
  [ -f "$WORK/iso_full/boot/boot.sdi" ] || die "REUSE_EXTRACT=1 but iso_full is incomplete"
fi
[ -f "$WORK/iso_extract/install.wim" ] || die "install.wim missing after extraction"
[ -f "$WORK/iso_extract/boot.wim" ] || die "boot.wim missing after extraction"
# Locate case-variant paths produced by 7z from the ISO.
find_one(){ find "$1" -type f -iname "$2" | head -n1; }
BOOTAA64=$(find_one "$WORK/iso_boot" bootaa64.efi)
BCD_SRC=$(find_one "$WORK/iso_boot" bcd)
BOOT_SDI=$(find_one "$WORK/iso_full" boot.sdi)
BOOTDIR=$(find "$WORK/iso_full" -type d -ipath '*/microsoft/boot' | head -n1)
[ -n "$BOOTAA64" ] || die "bootaa64.efi not found in extracted ISO boot files"
[ -n "$BCD_SRC" ] || die "BCD not found in extracted ISO boot files"
[ -n "$BOOT_SDI" ] || die "boot.sdi not found in extracted ISO boot files"
[ -n "$BOOTDIR" ] || die "EFI/Microsoft/Boot not found in extracted ISO files"

log "[3] extracting install.wim bootmgr.efi (index 3)"
mkdir -p "$WORK/iso_boot/install_boot"
"$WIMLIB" extract "$WORK/iso_extract/install.wim" 3 'Windows/Boot/EFI/bootmgr.efi' \
  --dest-dir="$WORK/iso_boot/install_boot" --no-acls >/dev/null
BOOTMGR=$(find_one "$WORK/iso_boot/install_boot" bootmgr.efi)
[ -n "$BOOTMGR" ] || die "bootmgr.efi not found in install.wim index 3"
BOOTMGR_SHA=$(sha256sum "$BOOTMGR" | awk '{print $1}')
log "bootmgr.efi sha256=$BOOTMGR_SHA (expected $EXPECTED_BOOTMGR_SHA)"
[ "$BOOTMGR_SHA" = "$EXPECTED_BOOTMGR_SHA" ] || log "WARN: bootmgr.efi differs from the pinned 26300 build"

log "[4] patching official WinPE BCD"
python3 "$HERE/../../touch-winpe/src/patch_bcd.py" "$BCD_SRC" "$WORK/iso_boot/bcd_patched" >> "$LOG"

helper_plan() {
  if grep -aq 'select partition 17' "$1"; then echo b
  elif grep -aq 'select partition 21' "$1"; then echo a
  else echo unknown; fi
}
WANT_PLAN=${LAYOUT_PLAN:-a}
NEED_HELPER=0
if [ ! -f "$STAGE/mjt_init.exe" ] || [ "${REBUILD_HELPER:-0}" = 1 ]; then
  NEED_HELPER=1
elif [ "$(helper_plan "$STAGE/mjt_init.exe")" != "$WANT_PLAN" ]; then
  log "staged mjt_init.exe is plan $(helper_plan "$STAGE/mjt_init.exe"), need plan $WANT_PLAN; rebuilding"
  NEED_HELPER=1
fi
if [ "$NEED_HELPER" = 1 ]; then
  log "[4b] building cleanroom mjt_init.exe (plan $WANT_PLAN) into stage"
  [ -n "${SDK_PKG:-}" ] || die "mjt_init.exe missing/plan mismatch and SDK_PKG is unset (set SDK_PKG to build plan $WANT_PLAN helper)"
  CERT_USE=${CERT:-}
  if [ -z "$CERT_USE" ] && [ -f "$STAGE/mjt.crt" ]; then
    CERT_USE="$STAGE/mjt.crt"
    log "using staged certificate for helper g_cert: $CERT_USE"
  fi
  CERT_ARG=()
  [ -n "$CERT_USE" ] && CERT_ARG=(CERT="$CERT_USE")
  env "${CERT_ARG[@]}" SDK_PKG="$SDK_PKG" CLANG_BIN="${CLANG_BIN:-}" \
    PLAN="$WANT_PLAN" \
    bash "$HERE/build_cleanroom_helper.sh" "$STAGE/mjt_init.exe" >> "$LOG"
elif [ "$(helper_plan "$STAGE/mjt_init.exe")" != "$WANT_PLAN" ]; then
  die "staged mjt_init.exe does not match plan $WANT_PLAN; rebuild with build_cleanroom_helper.sh PLAN=$WANT_PLAN"
fi
log "cleanroom helper plan=$(helper_plan "$STAGE/mjt_init.exe")"
for f in \
  "$STAGE/mjt_init.exe" "$STAGE/mojito_link.exe" "$STAGE/mjt.crt" \
  "$STAGE/mojito_ufs/mojito_ufs.inf" "$STAGE/mojito_ufs/mojito_ufs.cat" "$STAGE/mojito_ufs/mojito_ufs.sys" \
  "$STAGE/mojito_touch/mojito_touch.inf" "$STAGE/mojito_touch/mojito_touch.cat" "$STAGE/mojito_touch/mojito_touch.sys"; do
  [ -f "$f" ] || die "missing staging file: $f (run repro/woa/build_all.sh and stage external firmware/certs)"
done

log "[5] building cleanroom WinPE WIM"
WIMOUT=$WORK/boot_winpe_cleanroom_26300_v2.wim
WIMLIB="$WIMLIB" bash "$HERE/patch_winpe_bootwim.sh" \
  "$WORK/iso_extract/boot.wim" "$WIMOUT" "$STAGE" | tee -a "$LOG"

log "[6] building 9 GiB install image"
if [ "${REUSE_INSTALL_IMG:-0}" != 1 ] || [ ! -f "$WORK/win_install_9g.img" ]; then
  bash "$HERE/make_install_img.sh" "$WORK/iso_extract/install.wim" "$WORK/win_install_9g.img" | tee -a "$LOG"
else
  log "reusing existing $WORK/win_install_9g.img"
fi

log "[7] assembling helper ESP"
if [ "${ESP_FRESH:-0}" = 1 ]; then
  command -v mkfs.vfat >/dev/null || die "ESP_FRESH=1 needs mkfs.vfat (dosfstools)"
  log "creating fresh 1 GiB FAT32 4Kn ESP (no prior ESP backup)"
  rm -f "$ESP_OUT"
  truncate -s 1G "$ESP_OUT"
  mkfs.vfat -S 4096 -F 32 -n SUNUEFI_ESP "$ESP_OUT" >/dev/null
else
  [ -n "$ESP_BACKUP" ] || die "set ESP_BACKUP to the 1 GiB ESP image produced by edl_backup.sh (or ESP_FRESH=1 for pure-stock Plan B)"
  [ -f "$ESP_BACKUP" ] || die "missing ESP backup: $ESP_BACKUP"
  cp --reflink=auto --sparse=always "$ESP_BACKUP" "$ESP_OUT"
fi
FAT="$REPO/tools/fat32.py"

# Copy the official EFI/Microsoft/Boot tree first; later steps overwrite the
# three files that must come from specific sources (bootmgfw/bootmgr/BCD).
python3 "$FAT" copy-tree "$ESP_OUT" "$BOOTDIR" /EFI/Microsoft/Boot | tee -a "$LOG"
python3 "$FAT" add "$ESP_OUT" /EFI/Microsoft/Boot/bootmgfw.efi "$BOOTAA64" | tee -a "$LOG"
python3 "$FAT" add "$ESP_OUT" /EFI/Microsoft/Boot/BOOTMGR.EFI "$BOOTMGR" | tee -a "$LOG"
python3 "$FAT" add "$ESP_OUT" /EFI/Microsoft/Boot/bcd "$WORK/iso_boot/bcd_patched" | tee -a "$LOG"
python3 "$FAT" mkdir "$ESP_OUT" /boot | tee -a "$LOG"
python3 "$FAT" add "$ESP_OUT" /boot/boot.sdi "$BOOT_SDI" | tee -a "$LOG"

if python3 - "$REPO/tools" "$ESP_OUT" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
from fat32 import Fat32
fs = Fat32(sys.argv[2])
sys.exit(0 if fs.walk('/sources/boot.wim') else 1)
PY
then
  python3 "$HERE/fat32_replace_first.py" "$ESP_OUT" /sources/boot.wim "$WIMOUT" | tee -a "$LOG"
else
  python3 "$FAT" mkdir "$ESP_OUT" /sources | tee -a "$LOG"
  python3 "$FAT" add "$ESP_OUT" /sources/boot.wim "$WIMOUT" | tee -a "$LOG"
fi

log "outputs:"
ls -l "$WIMOUT" "$WORK/win_install_9g.img" "$ESP_OUT" | tee -a "$LOG"
sha256sum "$WIMOUT" "$WORK/win_install_9g.img" "$ESP_OUT" | tee -a "$LOG"
echo "PREPARE_MEDIA_OK" | tee -a "$LOG"
