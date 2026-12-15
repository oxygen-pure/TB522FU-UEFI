#!/usr/bin/env bash
# Assemble a touch-enabled WinPE ESP image from a baseline WinPE ESP image.
#
# Usage:
#   make_winpe_touch_esp.sh --base-esp <baseline.img> \
#     --boot-wim <baseline sources/boot.wim> \
#     --bcd <baseline EFI/Microsoft/Boot/bcd> \
#     --driver <signed mojito_touch.sys> \
#     --helper <mjt_init.exe> --out <touch.img> [--work <dir>]
#
# Requires: wimlib-imagex (wimtools), python3, libhivex0, and this repo's
# tools/fat32.py (used by src/fat32_ext.py).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
BASE_ESP= BOOT_WIM= BCD= DRIVER= HELPER= OUT= WORK=
while [ $# -gt 0 ]; do
  case "$1" in
    --base-esp) BASE_ESP=$2; shift 2;;
    --boot-wim) BOOT_WIM=$2; shift 2;;
    --bcd) BCD=$2; shift 2;;
    --driver) DRIVER=$2; shift 2;;
    --helper) HELPER=$2; shift 2;;
    --out) OUT=$2; shift 2;;
    --work) WORK=$2; shift 2;;
    *) echo "unknown arg: $1" >&2; exit 2;;
  esac
done
for v in BASE_ESP BOOT_WIM BCD DRIVER HELPER OUT; do
  if [ -z "${!v}" ]; then echo "missing --$(echo $v | tr 'A-Z_' 'a-z-')" >&2; exit 2; fi
done
[ -f "$BASE_ESP" ] && [ -f "$BOOT_WIM" ] && [ -f "$BCD" ] && [ -f "$DRIVER" ] && [ -f "$HELPER" ] || {
  echo "one or more inputs not found" >&2; exit 1;
}
command -v wimlib-imagex >/dev/null || { echo "missing wimlib-imagex (apt install wimtools)" >&2; exit 1; }
WORK=${WORK:-$(dirname "$OUT")/touch_esp_work}
rm -rf "$WORK"; mkdir -p "$WORK"

echo "[1/6] extract SYSTEM hive from baseline boot.wim"
wimlib-imagex extract "$BOOT_WIM" 2 /Windows/System32/config/SYSTEM \
  --to-stdout > "$WORK/SYSTEM.orig"

echo "[2/6] patch SYSTEM hive"
python3 "$here/patch_system_hive.py" "$WORK/SYSTEM.orig" "$WORK/SYSTEM.new"

echo "[3/6] build new boot.wim (index 2)"
cp --reflink=auto "$BOOT_WIM" "$WORK/boot.wim"
wimlib-imagex update "$WORK/boot.wim" 2 <<EOF
add $WORK/SYSTEM.new /Windows/System32/config/SYSTEM
add $DRIVER /Windows/System32/drivers/mojito_touch.sys
add $HELPER /Windows/System32/mjt_init.exe
EOF
wimlib-imagex verify "$WORK/boot.wim" | tail -1

echo "[4/6] patch BCD (testsigning/nointegritychecks/hypervisor-off)"
python3 "$here/patch_bcd.py" "$BCD" "$WORK/bcd.new"

echo "[5/6] build ESP image"
cp --reflink=auto "$BASE_ESP" "$OUT"
python3 "$here/fat32_ext.py" replace "$OUT" /sources/boot.wim "$WORK/boot.wim"
python3 "$here/fat32_ext.py" replace "$OUT" /EFI/Microsoft/Boot/bcd "$WORK/bcd.new"

echo "[6/6] verify extracted files"
python3 "$here/fat32_ext.py" extract "$OUT" /sources/boot.wim "$WORK/check_boot.wim"
python3 "$here/fat32_ext.py" extract "$OUT" /EFI/Microsoft/Boot/bcd "$WORK/check_bcd"
H1=$(sha256sum "$WORK/boot.wim" | awk '{print $1}')
H2=$(sha256sum "$WORK/check_boot.wim" | awk '{print $1}')
B1=$(sha256sum "$WORK/bcd.new" | awk '{print $1}')
B2=$(sha256sum "$WORK/check_bcd" | awk '{print $1}')
[ "$H1" = "$H2" ] || { echo "boot.wim verification FAILED" >&2; exit 1; }
[ "$B1" = "$B2" ] || { echo "bcd verification FAILED" >&2; exit 1; }
echo "boot.wim sha256: $H1"
echo "bcd      sha256: $B1"
sha256sum "$OUT"