#!/usr/bin/env bash
# Build mojito_cam_front.sys (TB522FU SC820ACS AVStream front camera driver, NV12 1600x1200).
# Usage: build_front.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG (default <YARP_ROOT>/private/woa/sdk/pkg),
#      CLANG_BIN (default <YARP_ROOT>/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin)
# Output: $OUT/mojito_cam_front_unsigned.sys + mojito_cam_front.inf
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build_front.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1
OUT=$2
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
CC=$CLANG_BIN/clang-19
LD=$CLANG_BIN/lld-link
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
WDKLIB=$WDK/Lib/10.0.26100.0/km/ARM64
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -d "$WDKLIB" ] || { echo "missing WDK kernel libs" >&2; exit 1; }
mkdir -p "$OUT/build"
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared"
        -isystem "$SDK/um"
        -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
"$CC" "${CFLAGS[@]}" -o "$OUT/build/mojito_cam_front.obj" "$here/mojito_cam_front.c"
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/mojito_cam_front_unsigned.sys" \
  "$OUT/build/mojito_cam_front.obj" \
  "/libpath:$WDKLIB" \
  ntoskrnl.lib hal.lib bufferoverflowfastfailk.lib ks.lib ksguid.lib wdm.lib wdmguid.lib
cp "$here/mojito_cam_front.inf" "$OUT/mojito_cam_front.inf"
ls -l "$OUT/mojito_cam_front_unsigned.sys" "$OUT/mojito_cam_front.inf"
sha256sum "$OUT/mojito_cam_front_unsigned.sys" "$OUT/mojito_cam_front.inf"
