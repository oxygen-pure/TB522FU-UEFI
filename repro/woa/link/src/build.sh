#!/usr/bin/env bash
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
# Usage: SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang/bin ./build.sh [out.exe]
SDK_PKG=${SDK_PKG:?set SDK_PKG to the directory containing wdk/c and sdk/c}
if [ -z "${CLANG_BIN:-}" ]; then
  CLANG_BIN=$(dirname "$(command -v clang-19)")
fi
OUT=${1:-$here/mojito_link.exe}
CC="$CLANG_BIN/clang-19"
LD="$CLANG_BIN/lld-link"
LIB="$SDK_PKG/sdk/c/um/arm64"
WDK="$SDK_PKG/wdk/c"
SDK="$SDK_PKG/sdkbase/c/Include/10.0.26100.0"
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
"$CC" --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc \
  -O2 -c -ffreestanding -fno-stack-protector -mno-stack-arg-probe -mstrict-align \
  -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 \
  -isystem "$WDK/Include/10.0.26100.0/km" -isystem "$WDK/Include/10.0.26100.0/km/crt" \
  -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt" \
  -isystem "$WDK/Include/10.0.26100.0/shared" \
  -Wall -Wextra -o "$TMP/mojito_link.obj" "$here/mojito_link.c"
"$LD" /subsystem:windows /entry:mainCRTStartup /nodefaultlib /dynamicbase \
  /include:g_anchor /Brepro /machine:arm64 /out:"$OUT" \
  "$TMP/mojito_link.obj" "/libpath:$LIB" kernel32.Lib AdvAPI32.Lib cfgmgr32.lib
ls -l "$OUT"; sha256sum "$OUT"
