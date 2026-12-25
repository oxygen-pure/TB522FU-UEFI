#!/usr/bin/env bash
# Build and sign the experimental open-source qcom_wlan.sys (WCN7861 Wi-Fi).
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
# Needs SDK_PKG, CLANG_BIN (clang-19/lld-link), cert/key ($OUT/mjt.crt + mjt.key),
# osslsigncode, and Python 3 with the repo's ufs-winpe/src/make_cat.py deps.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1
OUT=$2
mkdir -p "$OUT/build" "$OUT/package" "$OUT/overlay/wdf" "$OUT/overlay/wlan20"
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
WDFI=$WDK/Include/wdf/kmdf/1.33
WDFLIB=$WDK/Lib/wdf/kmdf/ARM64/1.33
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang-19/lld-link" >&2; exit 1; }
[ -d "$WDKLIB" ] && [ -d "$WDFLIB" ] || { echo "missing WDK/WDF libs" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing $CERT / $KEY" >&2; exit 1; }

# The WDF headers include each other with quoted names, so keep a private copy
# of the whole directory; clang's MSVC enum handling needs an explicit
# underlying type for _WDF_REQUEST_TYPE.
rm -rf "$OUT/overlay/wdf"
mkdir -p "$OUT/overlay/wdf"
cp -a "$WDFI"/. "$OUT/overlay/wdf"/
sed -i 's/typedef enum _WDF_REQUEST_TYPE {/typedef enum _WDF_REQUEST_TYPE : int {/' \
  "$OUT/overlay/wdf/wdfrequest.h"
# The WDK header is TlvGeneratorParser.hpp; one include uses TLVGeneratorParser.hpp.
ln -sf "$WDK/Include/10.0.26100.0/km/wlan/2.0/TlvGeneratorParser.hpp" \
  "$OUT/overlay/wlan20/TLVGeneratorParser.hpp"

COMMON=(-nostdinc
  -isystem "$WDK/Include/10.0.26100.0/km"
  -isystem "$WDK/Include/10.0.26100.0/km/crt"
  -isystem "$SDK/shared"
  -isystem "$SDK/um"
  -isystem "$SDK/ucrt"
  -isystem "$WDK/Include/10.0.26100.0/shared"
  -isystem "$WDK/Include/10.0.26100.0/km/netcx/kmdf/adapter/2.5"
  -isystem "$WDK/Include/10.0.26100.0/km/wificx/1.2"
  -isystem "$OUT/overlay/wlan20"
  -isystem "$WDK/Include/10.0.26100.0/km/wlan/2.0"
  -isystem "$SDK/shared/netcx/shared/1.0"
)
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
  -O2 -ffreestanding -fno-stack-protector -mstrict-align
  -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
  -D_WIN32_WINNT=0x0A00 -D_KERNEL_MODE=1 -DPOOL_NX_OPTIN=1
  -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33
  -DNET_VERSION_MAJOR=2 -DNET_VERSION_MINOR=5
  -DWIFI_VERSION_MAJOR=1 -DWIFI_VERSION_MINOR=2
  "${COMMON[@]}"
  -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
  -Wno-pragma-pack -Wno-ignored-pragma-intrinsic -Wno-invalid-source-encoding)

SRC=$here/src
for f in driver.c aggregation.c stage8.cpp balance.cpp sae.cpp tdls.c tdls-crypto.c \
         ft.cpp roaming.cpp p2p.cpp hotspot.cpp stage8-queue.cpp ce.c dp.c \
         stage6.c stage7.c capabilities.c phy.c phy-advanced.c aggregation.c \
         twt.c channel-switch.c station.c management.c keys.c stage8-keys.cpp \
         stage7-dp.c pcie.c mhi.c qrtr.c qmi.c; do
  base=$(basename "$f")
  target="$OUT/build/${base}.o"
  [ -f "$target" ] && continue   # aggregation.c is listed twice
  case "$f" in
    *.cpp) mode=(-x c++ -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics
                 -D_CRT_SECURE_NO_WARNINGS -isystem "$OUT/overlay/wdf" -isystem "$WDFI");;
    *) mode=(-x c -isystem "$WDFI");;
  esac
  "$CC" "${CFLAGS[@]}" "${mode[@]}" -c -o "$target" "$SRC/$f"
done
"$CC" --target=aarch64-pc-windows-msvc -c -o "$OUT/build/compat.o" "$SRC/compat.S"

"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:"$OUT/package/qcom_wlan_unsigned.sys" \
  "$OUT"/build/*.o \
  "/libpath:$WDKLIB" "/libpath:$WDFLIB" \
  "/libpath:$WDKLIB/wificx/1.2" "/libpath:$WDKLIB/netcx/kmdf/adapter/2.5" \
  "/libpath:$WDKLIB/wlan/2.0" \
  wdfdriverentry.lib wdfldr.lib wificxstub.lib netadaptercxstub.lib \
  WificxTLVGenParse.lib cng.lib fwpkclnt.lib netio.lib \
  bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib
sed -e 's/\$ARCH\$/ARM64/g' -e 's/\$KMDFVERSION\$/1.33/g' \
  "$SRC/kmdf/qcom_wlan.inx" > "$OUT/package/qcom_wlan.inf"
rm -f "$OUT/package/qcom_wlan.sys" "$OUT/package/qcom_wlan.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n qcom_wlan \
  -in "$OUT/package/qcom_wlan_unsigned.sys" -out "$OUT/package/qcom_wlan.sys"
python3 "$here/../../ufs-winpe/src/make_cat.py" \
  "$OUT/package/qcom_wlan.cat" "$CERT" "$KEY" \
  "$OUT/package/qcom_wlan.sys" "$OUT/package/qcom_wlan.inf"
ls -l "$OUT/package/qcom_wlan.sys" "$OUT/package/qcom_wlan.inf" "$OUT/package/qcom_wlan.cat"
sha256sum "$OUT/package/qcom_wlan.sys" "$OUT/package/qcom_wlan.inf" "$OUT/package/qcom_wlan.cat"
