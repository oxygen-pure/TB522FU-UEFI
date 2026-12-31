#!/usr/bin/env bash
# Build the cleanroom-26300 WinPE helper from the public helper source.
#
# Usage:
#   SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang-19/bin \
#     build_cleanroom_helper.sh [out.exe]
#
# Applies mjt_init_26300.patch to repro/woa/ufs-winpe/src/mjt_init.c:
#   - install.esd -> install.wim, /Index:1 -> /Index:3
#   - zh-CN unattend locales
#   - copy mojito_link.exe and configure the link service in the offline image
#   - cleanroom-26300 status messages
# Optional: CERT=/path/to/mjt.crt replaces the embedded helper test certificate
# (g_cert[]) so a reproducer's own signing certificate also works in WinPE.
# Optional: PLAN=b remaps the hardcoded cleanroom/maintenance diskpart partition
# numbers from Plan A (win_install=19, Windows=21, ESP=18) to Plan B
# (win_install=17, Windows=19, ESP=16). Build separate A and B helper binaries;
# the default PLAN=a matches the historical A helper.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/../../../.." && pwd)
helper_dir="$repo/repro/woa/ufs-winpe/src"
out=${1:-$PWD/mjt_init.exe}

[ -n "${SDK_PKG:-}" ] || { echo "set SDK_PKG (layout: wdk/c, sdkbase/c, sdk/c)" >&2; exit 1; }
[ -f "$helper_dir/mjt_init.c" ] || { echo "helper source not found: $helper_dir/mjt_init.c" >&2; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$helper_dir/mjt_init.c" "$helper_dir/loadcfg.c" "$helper_dir/build_helper.sh" "$work/"
patch -p1 -d "$work" < "$here/mjt_init_26300.patch"
PLAN=${PLAN:-a}
case "$PLAN" in
  a) ;;
  b)
    python3 - "$work/mjt_init.c" <<'PLAN_B'
import re, sys
p = sys.argv[1]
s = open(p).read()
m = {"18": "16", "19": "17", "21": "19"}
s2, n = re.subn(r"select partition (18|19|21)", lambda x: "select partition " + m[x.group(1)], s)
if not n:
    raise SystemExit("no cleanroom partition strings found in helper source")
open(p, "w").write(s2)
print(f"PLAN=b remapped {n} diskpart partition selections")
PLAN_B
    ;;
  *) echo "unknown PLAN=$PLAN (use a or b)" >&2; exit 2 ;;
esac
if [ -n "${CERT:-}" ]; then
  [ -f "$CERT" ] || { echo "CERT not found: $CERT" >&2; exit 1; }
  python3 "$repo/repro/woa/touch-winpe/src/make_cert_header.py" "$CERT" "$work/mjt_cert.h"
  python3 - "$work/mjt_init.c" "$work/mjt_cert.h" <<'CERT_PATCH'
import re, sys
src, hdr = sys.argv[1], sys.argv[2]
s = open(src).read()
body = open(hdr).read()
new = re.sub(r"static const BYTE g_cert\[\] = \{.*?\};",
             body.rstrip(), s, count=1, flags=re.S)
if new == s:
    raise SystemExit("g_cert[] block not found")
open(src, "w").write(new)
print("replaced embedded g_cert[] with", hdr)
CERT_PATCH
fi
SDK_PKG="$SDK_PKG" CLANG_BIN="${CLANG_BIN:-$(command -v clang-19)}" \
  bash "$work/build_helper.sh" "$out"
