#!/usr/bin/env bash
# Build mjt_init.exe (ufs28 offline-install + touch-HID helper) on a Linux host.
# Usage: SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang/bin ./build_helper.sh [out.exe]
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
SDK_PKG=${SDK_PKG:?set SDK_PKG to the directory containing wdk/c and sdk/c}
CLANG_BIN=${CLANG_BIN:-$(command -v clang-19)}
OUT=${1:-$here/mjt_init.exe}
CC="$CLANG_BIN/clang-19"
LD="$CLANG_BIN/lld-link"
[ -x "$CC" ] || CC=$(command -v clang-19)
[ -x "$LD" ] || LD=$(command -v lld-link)
WDK="$SDK_PKG/wdk/c"
SDK="$SDK_PKG/sdkbase/c/Include/10.0.26100.0"
LIB="$SDK_PKG/sdk/c/um/arm64"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
EXTRA_CFLAGS=${EXTRA_CFLAGS:-}

CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic -Wall -Wextra)
"$CC" "${CFLAGS[@]}" $EXTRA_CFLAGS -o "$TMP/mjt_init.obj" "$here/mjt_init.c"
"$CC" --target=aarch64-pc-windows-msvc -c -ffreestanding -fno-stack-protector \
  -o "$TMP/loadcfg.obj" "$here/loadcfg.c"
"$LD" /subsystem:windows /entry:mainCRTStartup /nodefaultlib /dynamicbase \
  /include:g_anchor /machine:arm64 /out:"$OUT" \
  "$TMP/mjt_init.obj" "$TMP/loadcfg.obj" \
  "/libpath:$LIB" kernel32.Lib AdvAPI32.Lib Crypt32.Lib User32.Lib \
  ntdll.lib swdevice.lib SetupAPI.Lib newdev.lib cfgmgr32.lib
ls -l "$OUT"
sha256sum "$OUT"
