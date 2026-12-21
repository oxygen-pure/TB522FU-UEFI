#!/usr/bin/env bash
# Build and sign mojito_audio.sys (TB522FU WaveRT speaker + WCD9390 mic capture endpoints).
# Usage: build.sh <YARP_ROOT> <OUT_DIR>
# Env: SDK_PKG, CLANG_BIN (clang-19/lld-link), CERT, KEY, OSSLSIGNCODE,
#      ACF_BIN (required: your own aw882xx_acf.bin), UNSIGNED_CAT (optional:
#      Windows New-FileCatalog unsigned .cat to re-sign).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
if [ $# -lt 2 ]; then echo "usage: build.sh <YARP_ROOT> <OUT_DIR>" >&2; exit 2; fi
YARP_ROOT=$1
OUT=$2
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
CERT=${CERT:-$OUT/mjt.crt}
KEY=${KEY:-$OUT/mjt.key}
OSSLSIGNCODE=${OSSLSIGNCODE:-osslsigncode}
ACF_BIN=${ACF_BIN:-$YARP_ROOT/private/audio/aw882xx_acf.bin}
CC=$CLANG_BIN/clang++
LD=$CLANG_BIN/lld-link
WDK=$SDK_PKG/wdk/c
SDK=$SDK_PKG/sdkbase/c/Include/10.0.26100.0
WDKLIB=$WDK/Lib/10.0.26100.0/km/ARM64
[ -x "$CC" ] && [ -x "$LD" ] || { echo "missing clang++/lld-link" >&2; exit 1; }
[ -d "$WDKLIB" ] || { echo "missing WDK kernel libs" >&2; exit 1; }
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing $CERT / $KEY" >&2; exit 1; }
[ -f "$ACF_BIN" ] || {
  echo "missing $ACF_BIN; extract /firmware/aw882xx_acf.bin from your device and pass ACF_BIN=..." >&2
  exit 1
}
mkdir -p "$OUT/build" "$OUT/gen"
python3 "$here/../tools/gen_acf.py" "$ACF_BIN" "$OUT/gen/acf_regs.h"
python3 "$here/../tools/gen_cmds.py" "$OUT/gen/audio_cmd_blobs.h"
python3 "$here/../tools/gen_a5_capture.py" "$OUT/gen/a5_capture_pkts.h"
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
        -std=c++17 -nostdinc -O2 -fno-exceptions -fno-rtti -fno-stack-protector
        -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1
        -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -D_NEW_DELETE_OPERATORS_=1 -DUNICODE -D_UNICODE
        -isystem "$WDK/Include/10.0.26100.0/km"
        -isystem "$WDK/Include/10.0.26100.0/km/crt"
        -isystem "$SDK/shared" -isystem "$SDK/um" -isystem "$SDK/ucrt"
        -isystem "$WDK/Include/10.0.26100.0/shared"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
        -Wno-pragma-pack -Wno-ignored-pragma-intrinsic -Wno-writable-strings
        -Wno-nonportable-include-path
        -I "$OUT/gen" -I "$here/Source/Inc" -I "$here/Source/Main"
        -I "$here/Source/Filters" -I "$here/Source/Utilities")
SRC=(Source/Main/adapter.cpp Source/Main/common.cpp Source/Main/minwavert.cpp
     Source/Main/minwavertstream.cpp Source/Main/basetopo.cpp Source/Main/mintopo.cpp
     Source/Main/NewDelete.cpp Source/Main/mojito_dsp.cpp
     Source/Utilities/kshelper.cpp Source/Utilities/hw.cpp
     Source/Utilities/ToneGenerator.cpp Source/Utilities/savedata.cpp
     Source/Filters/speakertopo.cpp Source/Filters/micarraytopo.cpp)
OBJS=()
for f in "${SRC[@]}"; do
  o="$OUT/build/$(basename "$f" .cpp).obj"
  "$CC" "${CFLAGS[@]}" -c "$here/$f" -o "$o"
  OBJS+=("$o")
done
"$LD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no /machine:arm64 \
  /entry:DriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$OUT/mojito_audio_unsigned.sys" "${OBJS[@]}" \
  "/libpath:$WDKLIB" \
  ntoskrnl.lib hal.lib bufferoverflowfastfailk.lib portcls.lib ks.lib \
  wdm.lib wdmsec.lib wdmguid.lib stdunk.lib libcntpr.lib
cp "$here/Source/Main/mojito_audio.inf" "$OUT/mojito_audio.inf"
rm -f "$OUT/mojito_audio.sys" "$OUT/mojito_audio.cat"
"$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n mojito_audio \
  -in "$OUT/mojito_audio_unsigned.sys" -out "$OUT/mojito_audio.sys"
if [[ -n "${UNSIGNED_CAT:-}" ]]; then
  python3 "$here/../../wcn/src/sign_windows_cat.py" \
    "$UNSIGNED_CAT" "$OUT/mojito_audio.cat" "$CERT" "$KEY"
else
  echo "No UNSIGNED_CAT given; package has sys+inf only" >&2
fi
ls -l "$OUT/mojito_audio.sys" "$OUT/mojito_audio.inf" "$OUT"/mojito_audio.cat 2>/dev/null || true
sha256sum "$OUT/mojito_audio_unsigned.sys" "$OUT/mojito_audio.sys" "$OUT/mojito_audio.inf"
