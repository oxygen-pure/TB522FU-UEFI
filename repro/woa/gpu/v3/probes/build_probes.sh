#!/usr/bin/env bash
# Build freestanding GPU API probes (no CRT) with the local LLVM toolchain.
# Usage: build_probes.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang++/lld-link), VC_INC (MSVC include dir for gpubench).
set -euo pipefail
if [ $# -lt 2 ]; then echo "usage: build_probes.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$(cd -- "$1" && pwd); mkdir -p "$2"; OUT=$(cd -- "$2" && pwd)
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r547379/bin}
CXX=$CLANG_BIN/clang++; LD=$CLANG_BIN/lld-link
INC=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
LIB=$SDK_PKG/sdk/c/um/arm64
VC_INC=${VC_INC:-}
[ -x "$CXX" ] && [ -x "$LD" ] || { echo "missing clang++/lld-link at $CLANG_BIN" >&2; exit 1; }
KLIB="$LIB/kernel32.lib"; [ -f "$KLIB" ] || KLIB="$LIB/kernel32.Lib"
build_headerless() {
  local name=$1 libs=$2
  "$CXX" --target=aarch64-pc-windows-msvc -fno-exceptions -fno-rtti -O2 -c -o "$OUT/$name.obj" "$HERE/$name.cpp"
  "$LD" /entry:mainCRTStartup /subsystem:console /nodefaultlib /machine:arm64 /out:"$OUT/$name.exe" "$OUT/$name.obj" $libs "$KLIB"
}
build_headerless d3d12mini "$LIB/d3d12.lib"
build_headerless vkmini ""
if [ -n "$VC_INC" ] && [ -d "$VC_INC" ]; then
  "$CXX" --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -fno-exceptions -fno-rtti -O2 -c \
    -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000010 \
    -isystem "$VC_INC" -isystem "$INC/um" -isystem "$INC/shared" -isystem "$INC/ucrt" -isystem "$INC/winrt" \
    -o "$OUT/gpubench.obj" "$HERE/gpubench.cpp"
  "$LD" /entry:mainCRTStartup /subsystem:console /nodefaultlib /machine:arm64 /out:"$OUT/gpubench.exe" "$OUT/gpubench.obj" "$LIB/d3d11.lib" "$LIB/d3dcompiler.lib" "$KLIB"
else
  echo "WARN: VC_INC not set; skipped gpubench.exe (requires MSVC CRT include headers: excpt.h etc.)" >&2
fi
ls -l "$OUT"/*.exe
