#!/usr/bin/env bash
# Build and sign mojito_refresh_diag.sys: v3-KMD-compatible status/pen-timing
# variant of mojito_refresh (no qcom_gpu binary hook/auto-patch thread).
# Install as C:\Windows\System32\drivers\mojito_refresh.sys when running the
# Erhai v3 qcom_gpu KMD; the old hook variant is built by build.sh for 137.
# Usage: build_diag.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang-19/lld-link), CERT, KEY, OSSLSIGNCODE.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build_diag.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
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
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
"$CC" "${CFLAGS[@]}" -Wall -Wextra -o "$OUT/build/mojito_refresh_diag.obj" "$here/mojito_refresh_diag.c"
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no /Brepro \
  /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/mojito_refresh_diag_unsigned.sys" \
  "$OUT/build/mojito_refresh_diag.obj" \
  "/libpath:$WDKLIB" ntoskrnl.lib hal.lib bufferoverflowfastfailk.lib aux_klib.lib libcntpr.lib
rm -f "$OUT/mojito_refresh_diag.sys"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n MjtRefresh \
  -in "$OUT/mojito_refresh_diag_unsigned.sys" -out "$OUT/mojito_refresh_diag.sys" >/dev/null
ls -l "$OUT/mojito_refresh_diag.sys"
sha256sum "$OUT/mojito_refresh_diag_unsigned.sys" "$OUT/mojito_refresh_diag.sys"
