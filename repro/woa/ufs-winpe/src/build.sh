#!/usr/bin/env bash
# Build and sign mojito_ufs.sys (TB522FU Storport miniport used by WinPE).
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang-19/lld-link/llvm-dlltool), CERT, KEY, OSSLSIGNCODE.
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
DLLTOOL=$CLANG_BIN/llvm-dlltool
[ -x "$DLLTOOL" ] || DLLTOOL=$(command -v llvm-dlltool || true)
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -n "$DLLTOOL" ] && [ -x "$DLLTOOL" ] || { echo "missing llvm-dlltool" >&2; exit 1; }
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
[ -d "$WDK/Include/10.0.26100.0/km" ] || { echo "missing WDK headers at $WDK" >&2; exit 1; }
[ -d "$SDK/shared" ] || { echo "missing SDK headers at $SDK" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing cert/key $CERT $KEY" >&2; exit 1; }

"$DLLTOOL" -m arm64 -d "$here/ntoskrnl.def" -l "$OUT/build/ntoskrnl.lib"
"$DLLTOOL" -m arm64 -d "$here/storport.def" -l "$OUT/build/storport.lib"

CFLAGS=(--target=aarch64-pc-windows-msvc -O2 -Wall -Wextra -Wno-unused-function
        -ffreestanding -fno-builtin -fno-stack-protector -funwind-tables
        -mno-outline-atomics -fshort-wchar
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared")
"$CC" "${CFLAGS[@]}" -c "$here/mojito_ufs.c" -o "$OUT/build/mojito_ufs.obj"
"$LD" /driver /subsystem:native,10.0 /entry:DriverEntry /nodefaultlib \
  /dynamicbase /highentropyva /nxcompat /tsaware:no /fixed:no /release \
  /machine:arm64 /out:"$OUT/package/mojito_ufs_unsigned.sys" \
  "$OUT/build/mojito_ufs.obj" "$OUT/build/storport.lib" "$OUT/build/ntoskrnl.lib"
cp "$here/mojito_ufs.inf" "$OUT/package/mojito_ufs.inf"
rm -f "$OUT/package/mojito_ufs.sys" "$OUT/package/mojito_ufs.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n mojito_ufs \
  -in "$OUT/package/mojito_ufs_unsigned.sys" -out "$OUT/package/mojito_ufs.sys"
python3 "$here/make_cat.py" "$OUT/package/mojito_ufs.cat" "$CERT" "$KEY" \
  "$OUT/package/mojito_ufs.sys" "$OUT/package/mojito_ufs.inf"
ls -l "$OUT/package/mojito_ufs.sys" "$OUT/package/mojito_ufs.inf" "$OUT/package/mojito_ufs.cat"
sha256sum "$OUT/package/mojito_ufs.sys" "$OUT/package/mojito_ufs.inf" "$OUT/package/mojito_ufs.cat"
