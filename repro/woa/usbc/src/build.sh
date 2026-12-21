#!/usr/bin/env bash
# Build and sign mojito_ucsi.sys (TB522FU UcmUcsiCx PPM client over mojito_batt's
# ADSP PMIC GLINK bridge).
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang-19/lld-link), CERT, KEY, OSSLSIGNCODE,
#      UNSIGNED_CAT (optional: Windows New-FileCatalog .cat to re-sign).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1
OUT=$2
mkdir -p "$OUT/build" "$OUT/package"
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
WDFI=$WDK/Include/wdf/kmdf/1.33
WDFLIB=$WDK/Lib/wdf/kmdf/ARM64/1.33
UCSILIB=$WDKLIB/UcmUcsi/1.0/UcmUcsiCxStub.lib
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -d "$WDKLIB" ] || { echo "missing WDK kernel libs" >&2; exit 1; }
[ -d "$WDFLIB" ] || { echo "missing WDK WDF libs" >&2; exit 1; }
[ -f "$UCSILIB" ] || { echo "missing $UCSILIB" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing $CERT / $KEY" >&2; exit 1; }
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33
        -DUCMUCSI_VERSION_MAJOR=1 -DUCMUCSI_VERSION_MINOR=0
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -isystem "$WDFI"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
"$CC" "${CFLAGS[@]}" -Wall -Wextra -Werror \
  -o "$OUT/build/mojito_ucsi.obj" "$here/mojito_ucsi.c"
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /include:MojitoRelocAnchor /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/package/mojito_ucsi_unsigned.sys" \
  "$OUT/build/mojito_ucsi.obj" \
  "/libpath:$WDKLIB" "/libpath:$WDFLIB" \
  "$UCSILIB" wdfdriverentry.lib wdfldr.lib bufferoverflowfastfailk.lib \
  ntoskrnl.lib hal.lib
cp "$here/mojito_ucsi.inf" "$OUT/package/mojito_ucsi.inf"
rm -f "$OUT/package/mojito_ucsi.sys" "$OUT/package/mojito_ucsi.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n mojito_ucsi \
  -in "$OUT/package/mojito_ucsi_unsigned.sys" -out "$OUT/package/mojito_ucsi.sys"
# Windows New-FileCatalog produces the catalog pnputil accepts; the offline
# make_cat.py layout is rejected with 0xE000024B ("hash not present in catalog").
# On Windows:
#   New-FileCatalog -Path <staging dir> -CatalogFilePath <unsigned.cat> -CatalogVersion 2.0
# then rerun with UNSIGNED_CAT=<unsigned.cat> to produce mojito_ucsi.cat.
if [[ -n "${UNSIGNED_CAT:-}" ]]; then
  python3 "$here/../../wcn/src/sign_windows_cat.py" \
    "$UNSIGNED_CAT" "$OUT/package/mojito_ucsi.cat" "$CERT" "$KEY"
else
  echo "No UNSIGNED_CAT given; package has sys+inf only" >&2
fi
ls -l "$OUT/package/mojito_ucsi.sys" "$OUT/package/mojito_ucsi.inf" "$OUT/package/mojito_ucsi.cat" 2>/dev/null || true
sha256sum "$OUT/package/mojito_ucsi.sys" "$OUT/package/mojito_ucsi.inf"
