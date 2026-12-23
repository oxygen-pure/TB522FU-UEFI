#!/usr/bin/env bash
# Usage: build_live.sh <YARP_ROOT> <OUT_DIR>
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build_live.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1; OUT=$2; mkdir -p "$OUT"
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
LIB=$SDK_PKG/sdk/c/um/arm64; WDK=$SDK_PKG/wdk/c; SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
"$CLANG_BIN/clang-19" --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mno-stack-arg-probe -mstrict-align \
  -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 \
  -isystem "$WDK/Include/10.0.26100.0/km" -isystem "$WDK/Include/10.0.26100.0/km/crt" \
  -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt" \
  -isystem "$WDK/Include/10.0.26100.0/shared" -o "$TMP/client.obj" "$here/mojito_sensors_live.c"
"$CLANG_BIN/lld-link" /subsystem:console /entry:mainCRTStartup /nodefaultlib /dynamicbase /machine:arm64 \
  /out:"$OUT/mojito_sensors_live.exe" "$TMP/client.obj" "/libpath:$LIB" kernel32.Lib AdvAPI32.Lib
ls -l "$OUT/mojito_sensors_live.exe"
