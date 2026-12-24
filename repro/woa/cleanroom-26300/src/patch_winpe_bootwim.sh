#!/usr/bin/env bash
# Build the cleanroom-26300 WinPE WIM from the official 26300 boot.wim image 2.
#
# Usage:
#   WIMLIB=/path/to/wimlib-imagex patch_winpe_bootwim.sh \
#     <official boot.wim> <out.wim> <stage_dir>
#
# <stage_dir> must contain:
#   mjt_init.exe
#   mojito_link.exe
#   mojito_ufs/{mojito_ufs.inf,mojito_ufs.cat,mojito_ufs.sys}
#   mojito_touch/{mojito_touch.inf,mojito_touch.cat,mojito_touch.sys,mjt.crt}
#
# Only Setup\CmdLine is changed in the official WinPE SYSTEM hive (no
# mojito_touch service is started in WinPE). Image 2 (Setup) boot index is
# preserved; image 1 is left untouched.
set -euo pipefail
BOOT=${1:?usage: $0 <official boot.wim> <out.wim> <stage_dir>}
OUT=${2:?usage: $0 <official boot.wim> <out.wim> <stage_dir>}
STAGE=${3:?usage: $0 <official boot.wim> <out.wim> <stage_dir>}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
WIMLIB=${WIMLIB:-wimlib-imagex}
[ -f "$BOOT" ] || { echo "missing $BOOT" >&2; exit 1; }

for f in \
  "$STAGE/mjt_init.exe" \
  "$STAGE/mojito_link.exe" \
  "$STAGE/mojito_ufs/mojito_ufs.inf" "$STAGE/mojito_ufs/mojito_ufs.cat" "$STAGE/mojito_ufs/mojito_ufs.sys" \
  "$STAGE/mojito_touch/mojito_touch.inf" "$STAGE/mojito_touch/mojito_touch.cat" \
  "$STAGE/mojito_touch/mojito_touch.sys" "$STAGE/mojito_touch/mjt.crt"; do
  [ -f "$f" ] || { echo "missing staging file: $f" >&2; exit 1; }
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$BOOT" "$OUT"

"$WIMLIB" extract "$BOOT" 2 'Windows/System32/config/SYSTEM' \
  --dest-dir="$work" --no-acls >/dev/null
SYSTEM_HIVE="$work/Windows/System32/config/SYSTEM"
[ -f "$SYSTEM_HIVE" ] || SYSTEM_HIVE="$work/SYSTEM"
[ -f "$SYSTEM_HIVE" ] || { echo "SYSTEM hive not extracted" >&2; exit 1; }
python3 "$HERE/patch_cmdline_only.py" "$SYSTEM_HIVE" "$work/SYSTEM.patched"

cat > "$work/update.cmd" <<EOF
delete /Windows/System32/config/SYSTEM
add $work/SYSTEM.patched /Windows/System32/config/SYSTEM
add $STAGE/mjt_init.exe /Windows/System32/mjt_init.exe
add $STAGE/mojito_link.exe /Windows/System32/mjt/mojito_link.exe
add $STAGE/mojito_ufs/mojito_ufs.inf /Windows/System32/drivers/mojito_ufs/mojito_ufs.inf
add $STAGE/mojito_ufs/mojito_ufs.cat /Windows/System32/drivers/mojito_ufs/mojito_ufs.cat
add $STAGE/mojito_ufs/mojito_ufs.sys /Windows/System32/drivers/mojito_ufs/mojito_ufs.sys
add $STAGE/mojito_touch/mojito_touch.inf /Windows/System32/drivers/mojito_touch/mojito_touch.inf
add $STAGE/mojito_touch/mojito_touch.cat /Windows/System32/drivers/mojito_touch/mojito_touch.cat
add $STAGE/mojito_touch/mojito_touch.sys /Windows/System32/drivers/mojito_touch/mojito_touch.sys
add $STAGE/mojito_touch/mjt.crt /Windows/System32/drivers/mojito_touch/mjt.crt
EOF

"$WIMLIB" update "$OUT" 2 --no-acls < "$work/update.cmd"
"$WIMLIB" info "$OUT" | grep -E 'Boot Index|Image Count|Build|Service Pack Build|Size'
sha256sum "$OUT"
