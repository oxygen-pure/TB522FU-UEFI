#!/usr/bin/env bash
# Build and sign mojito_batt.sys (TB522FU ADSP pmic_glink battery miniport).
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang-19/lld-link), CERT, KEY, OSSLSIGNCODE,
#      UNSIGNED_CAT (optional: New-FileCatalog unsigned .cat to re-sign).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1
OUT=$2
mkdir -p "$OUT/build"
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
CERT=${CERT:-$OUT/mjt.crt}
KEY=${KEY:-$OUT/mjt.key}
OSSLSIGNCODE=${OSSLSIGNCODE:-osslsigncode}
CC=$CLANG_BIN/clang-19
LD=$CLANG_BIN/lld-link
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
WDKLIB=$WDK/Lib/10.0.26100.0/km/ARM64
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -d "$WDKLIB" ] || { echo "missing WDK kernel libs" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing $CERT / $KEY" >&2; exit 1; }
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -I "$here/../../usbc/src"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
"$CC" "${CFLAGS[@]}" -Wall -Wextra -o "$OUT/build/mojito_batt.obj" "$here/mojito_batt.c"
"$CC" "${CFLAGS[@]}" -Wall -Wextra -o "$OUT/build/mojito_adsp.obj" "$here/mojito_adsp.c"
"$CC" --target=aarch64-pc-windows-msvc -c -o "$OUT/build/mojito_adsp_smc.obj" "$here/mojito_adsp_smc.S"
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no /Brepro \
  /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/mojito_batt_unsigned.sys" \
  "$OUT/build/mojito_batt.obj" "$OUT/build/mojito_adsp.obj" "$OUT/build/mojito_adsp_smc.obj" \
  "/libpath:$WDKLIB" ntoskrnl.lib hal.lib bufferoverflowfastfailk.lib \
  battc.lib wmilib.lib
cp "$here/mojito_batt.inf" "$OUT/mojito_batt.inf"
rm -f "$OUT/mojito_batt.sys" "$OUT/mojito_batt.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n mojito_batt \
  -in "$OUT/mojito_batt_unsigned.sys" -out "$OUT/mojito_batt.sys"
# Windows New-FileCatalog produces the catalog pnputil accepts; the offline
# make_cat.py layout is rejected with "hash for INF not present in catalog".
# On Windows:
#   New-FileCatalog -Path <staging dir> -CatalogFilePath <unsigned.cat> -CatalogVersion 2.0
# then rerun with UNSIGNED_CAT=<unsigned.cat> to produce mojito_batt.cat.
if [[ -n "${UNSIGNED_CAT:-}" ]]; then
  python3 "$here/../../wcn/src/sign_windows_cat.py" \
    "$UNSIGNED_CAT" "$OUT/mojito_batt.cat" "$CERT" "$KEY"
else
  echo "No UNSIGNED_CAT given; package has sys+inf only" >&2
fi
ls -l "$OUT/mojito_batt.sys" "$OUT/mojito_batt.inf" "$OUT"/mojito_batt.cat 2>/dev/null || true
sha256sum "$OUT/mojito_batt.sys" "$OUT/mojito_batt.inf"
