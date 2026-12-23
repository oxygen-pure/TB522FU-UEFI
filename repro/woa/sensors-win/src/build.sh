#!/usr/bin/env bash
# Build and sign the mojito TB522FU Windows 11 ARM64 VHF sensor HID driver.
#
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
#
# Inputs:
#   $YARP_ROOT/private/woa/sdk/pkg                 prepared WDK/SDK tree
#   $YARP_ROOT/twrp/prebuilts/clang/.../bin        clang-19 + lld-link
#   $OUT_DIR/mjt.crt + $OUT_DIR/mjt.key            test signing cert/key
#
# Overrides: SDK_PKG, CLANG_BIN, CERT, KEY, OSSLSIGNCODE, MAKE_CAT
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
MAKE_CAT=${MAKE_CAT:-$YARP_ROOT/release/TB522FU-UEFI/repro/woa/ufs-winpe/src/make_cat.py}

CC=$CLANG_BIN/clang-19
LD=$CLANG_BIN/lld-link
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
WDKLIB=$WDK/Lib/10.0.26100.0/km/ARM64
WDFI=$WDK/Include/wdf/kmdf/1.33
WDFLIB=$WDK/Lib/wdf/kmdf/ARM64/1.33
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align
        -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
        -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared"
        -isystem "$SDK/um"
        -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -isystem "$WDFI"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)

"$CC" "${CFLAGS[@]}" -Wall -Wextra -o "$OUT/build/mojito_sensors.obj" "$here/mojito_sensors.c"
"$CC" --target=aarch64-pc-windows-msvc -c -o "$OUT/build/vhf_compat.obj" "$here/vhf_compat.S"
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /include:MojitoRelocAnchor /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/package/mojito_sensors_unsigned.sys" \
  "$OUT/build/mojito_sensors.obj" "$OUT/build/vhf_compat.obj" \
  "/libpath:$WDKLIB" "/libpath:$WDFLIB" \
  wdfdriverentry.lib wdfldr.lib vhfkm.lib bufferoverflowfastfailk.lib \
  ntoskrnl.lib hal.lib
cp "$here/mojito_sensors.inf" "$OUT/package/mojito_sensors.inf"
rm -f "$OUT/package/mojito_sensors.sys" "$OUT/package/mojito_sensors.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n mojito_sensors \
  -in "$OUT/package/mojito_sensors_unsigned.sys" \
  -out "$OUT/package/mojito_sensors.sys"
python3 "$MAKE_CAT" "$OUT/package/mojito_sensors.cat" "$CERT" "$KEY" \
  "$OUT/package/mojito_sensors.sys" "$OUT/package/mojito_sensors.inf"
ls -l "$OUT/package/mojito_sensors.sys" "$OUT/package/mojito_sensors.inf" "$OUT/package/mojito_sensors.cat"
