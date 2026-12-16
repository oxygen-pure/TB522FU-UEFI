#!/usr/bin/env bash
# Build and sign nxbt.sys (KMDF 1.33 bus driver: WCN7861 BT over QUP2 SE6 UART).
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
# Needs SDK_PKG, CLANG_BIN (clang-19/lld-link), cert/key ($OUT/mjt.crt + mjt.key),
# osslsigncode, and Python 3 with the repo's make_cat.py.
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
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -d "$WDKLIB" ] && [ -d "$WDFLIB" ] || { echo "missing WDK/WDF libs" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing $CERT / $KEY" >&2; exit 1; }
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared" -isystem "$WDFI"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
"$CC" "${CFLAGS[@]}" -Wall -Wextra -Wno-unused-function -o "$OUT/build/nxbt.obj" "$here/nxbt.c"
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /include:NxRelocAnchor /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/package/nxbt_unsigned.sys" \
  "$OUT/build/nxbt.obj" \
  "/libpath:$WDKLIB" "/libpath:$WDFLIB" \
  wdfdriverentry.lib wdfldr.lib bufferoverflowfastfailk.lib \
  ntoskrnl.lib hal.lib
cp "$here/nxbt.inf" "$OUT/package/nxbt.inf"
rm -f "$OUT/package/nxbt.sys" "$OUT/package/nxbt.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n nxbt \
  -in "$OUT/package/nxbt_unsigned.sys" -out "$OUT/package/nxbt.sys"
python3 "$here/../../ufs-winpe/src/make_cat.py" \
  "$OUT/package/nxbt.cat" "$CERT" "$KEY" \
  "$OUT/package/nxbt.sys" "$OUT/package/nxbt.inf"
ls -l "$OUT/package/nxbt.sys" "$OUT/package/nxbt.inf" "$OUT/package/nxbt.cat"
sha256sum "$OUT/package/nxbt.sys" "$OUT/package/nxbt.inf" "$OUT/package/nxbt.cat"
