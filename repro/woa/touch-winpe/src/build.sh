#!/usr/bin/env bash
# Build and sign the mojito NT36536 WinPE touch driver + mjt_init helper.
#
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
#
# Inputs:
#   $YARP_ROOT/private/woa/sdk/pkg                     prepared WDK/SDK tree
#   $YARP_ROOT/private/touch/novatek_ts_38_new_fw.bin  vendor touch firmware
#   $YARP_ROOT/twrp/prebuilts/clang/.../bin            clang-19 + lld-link
#   $OUT_DIR/mjt.crt + $OUT_DIR/mjt.key                from gen_cert.sh
#
# Overrides: SDK_PKG, CLANG_BIN, FW_BIN, CERT, KEY, OSSLSIGNCODE
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then
  echo "usage: build.sh <YARP_ROOT> <OUT_DIR>" >&2
  exit 2
fi
YARP_ROOT=$1
OUT=$2
mkdir -p "$OUT/build" "$OUT/package" "$OUT/gen"

SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
FW_BIN=${FW_BIN:-$YARP_ROOT/private/touch/novatek_ts_38_new_fw.bin}
CERT=${CERT:-$OUT/mjt.crt}
KEY=${KEY:-$OUT/mjt.key}
OSSLSIGNCODE=${OSSLSIGNCODE:-osslsigncode}

CC=$CLANG_BIN/clang-19
LD=$CLANG_BIN/lld-link
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
WDKLIB=$WDK/Lib/10.0.26100.0/km/ARM64
SDKLIB=$SDK_PKG/sdk/c/um/arm64

[ -x "$CC" ] || { echo "missing $CC" >&2; exit 1; }
[ -x "$LD" ] || { echo "missing $LD" >&2; exit 1; }
[ -d "$WDKLIB" ] || { echo "missing WDK libs at $WDKLIB (run setup_sdk.sh)" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing cert/key $CERT $KEY (run gen_cert.sh)" >&2; exit 1; }

python3 "$here/make_fw.py" "$FW_BIN" "$OUT/gen/mojito_touch_fw.c"
python3 "$here/make_cert_header.py" "$CERT" "$OUT/gen/mjt_cert.h"

# Exact define/include list used for the validated build.
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64_=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared"
        -isystem "$SDK/um"
        -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)

"$CC" "${CFLAGS[@]}" -Wall -Wextra -o "$OUT/build/mojito_touch.obj" "$here/mojito_touch.c"
"$CC" "${CFLAGS[@]}" -o "$OUT/build/mojito_touch_fw.obj" "$OUT/gen/mojito_touch_fw.c"
"$CC" --target=aarch64-pc-windows-msvc -c -o "$OUT/build/vhf_compat.obj" "$here/vhf_compat.S"

"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /include:MojitoRelocAnchor /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/package/mojito_touch_unsigned.sys" \
  "$OUT/build/mojito_touch.obj" "$OUT/build/mojito_touch_fw.obj" \
  "$OUT/build/vhf_compat.obj" "/libpath:$WDKLIB" \
  vhfkm.lib bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib

rm -f "$OUT/package/mojito_touch.sys"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n mojito_touch \
  -in "$OUT/package/mojito_touch_unsigned.sys" \
  -out "$OUT/package/mojito_touch.sys"

"$CC" --target=aarch64-pc-windows-msvc -O2 -c -ffreestanding \
  -fno-stack-protector -mstrict-align -Wall -Wextra -Wno-unused-function \
  -I"$OUT/gen" -o "$OUT/build/mjt_init.obj" "$here/mjt_init.c"
"$LD" /subsystem:windows /entry:mainCRTStartup /nodefaultlib /dynamicbase \
  /include:g_anchor /release /machine:arm64 \
  /out:"$OUT/package/mjt_init.exe" "$OUT/build/mjt_init.obj" \
  "/libpath:$SDKLIB" kernel32.Lib AdvAPI32.Lib Crypt32.Lib User32.Lib ntdll.lib

ls -l "$OUT/package/"
sha256sum "$OUT/package/mojito_touch.sys" "$OUT/package/mjt_init.exe"