#!/usr/bin/env bash
# Build Mojito Refresh.exe (tiny Win32 UI front-end for mojito_refresh.sys).
# Usage: build_ui.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang-19/lld-link).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build_ui.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1
OUT=$2
mkdir -p "$OUT/build"
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
CC=$CLANG_BIN/clang-19
LD=$CLANG_BIN/lld-link
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
UMLIB=$SDK_PKG/sdk/c/um/arm64
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -d "$UMLIB" ] || { echo "missing ARM64 UM libs" >&2; exit 1; }
"$CC" --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc \
  -O2 -c -ffreestanding -fno-stack-protector -mno-stack-arg-probe -mstrict-align \
  -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 \
  -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt" \
  -isystem "$WDK/Include/10.0.26100.0/shared" \
  -Wall -Wextra -o "$OUT/build/mojito_rate_ui.obj" "$here/mojito_rate_ui.c"
"$LD" /subsystem:windows /entry:mainCRTStartup /nodefaultlib /dynamicbase \
  /include:g_anchor /machine:arm64 /out:"$OUT/Mojito Refresh.exe" \
  "$OUT/build/mojito_rate_ui.obj" "/libpath:$UMLIB" kernel32.Lib User32.Lib Gdi32.Lib
ls -l "$OUT/Mojito Refresh.exe"
sha256sum "$OUT/Mojito Refresh.exe"
