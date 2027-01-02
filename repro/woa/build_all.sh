#!/usr/bin/env bash
# Build all self-written Windows on ARM drivers/apps and stage a deploy tree.
#
# Usage:
#   build_all.sh <YARP_ROOT> <OUT_DIR> [--only comp,comp] [--skip comp]
#
# Components (default: all):
#   ufs touch keys link battery usbc audio cam cam_front bl pen pwr refresh
#   wcn qcom_wlan sensors sensors_live helper static
#
# Inputs (defaults under <YARP_ROOT>; override with env):
#   SDK_PKG  = $YARP_ROOT/private/woa/sdk/pkg   (WDK/SDK; see touch-winpe/src/setup_sdk.sh)
#   CLANG_BIN= $YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin
#   CERT/KEY = $YARP_ROOT/private/woa/cert/mjt.{crt,key}
#              (if absent, a fresh test cert is generated under $OUT/certs)
#   FW_BIN   = $YARP_ROOT/private/touch/novatek_ts_38_new_fw.bin
#   ACF_BIN  = $YARP_ROOT/private/audio/aw882xx_acf.bin
#   OSSLSIGNCODE (default: PATH, or private/woa/cleanroom_26300/tools_ossl/root)
#   TOUCH_UNSIGNED_CAT, BATT_UNSIGNED_CAT, UCSI_UNSIGNED_CAT
#              optional Windows New-FileCatalog v2 unsigned .cat files;
#              required for pnputil-acceptable touch/battery/ucsi catalogs.
#   QCOM_SENSORS_ORIG, SENSOR_CONFIG_DIR, SENSOR_PERSIST_DIR
#              optional; if set, build deploy/sensors/qcom_sensors.exe with
#              sensors-win/tools/patch_qcom_sensors.py.
#   HELPER_PLAN = a|b (default a) build stage/mjt_init.exe partition plan
#   CONTROL_CENTER_OUT = prebuilt WinUI 3 publish output dir (Windows dotnet
#              publish; install.ps1 is added automatically); optional; default
#              $OUT/control-center. If absent, cleanroom configure falls back
#              to legacy MojitoLink UI.
#
# Outputs:
#   $OUT/deploy/...   copy to C:\Windows\Temp\deploy on the device (see
#                     cleanroom-26300/README.md for external files still required)
#   $OUT/stage/...    WinPE helper staging input for prepare_cleanroom_media.sh
#   $OUT/logs/*.log   per-component build logs
set -euo pipefail
if [ $# -lt 2 ]; then
  sed -n '2,32p' "$0" >&2
  exit 2
fi
YARP_ROOT=$1
OUT=$2
shift 2
ONLY=""
SKIP=""
while [ $# -gt 0 ]; do
  case "$1" in
    --only) ONLY=${2:?--only needs a comma list}; shift 2 ;;
    --only=*) ONLY=${1#--only=}; shift ;;
    --skip) SKIP=${2:?--skip needs a comma list}; shift 2 ;;
    --skip=*) SKIP=${1#--skip=}; shift ;;
    -h|--help) sed -n '2,32p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done
KIT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
mkdir -p "$OUT/deploy" "$OUT/stage" "$OUT/build" "$OUT/logs" "$OUT/certs"
OUT=$(cd "$OUT" && pwd)
YARP_ROOT=$(cd "$YARP_ROOT" && pwd)
ALL=(ufs touch keys link battery usbc audio cam cam_front bl pen pwr refresh wcn qcom_wlan sensors sensors_live helper static)
selected(){
  local c=$1
  if [ -n "$ONLY" ] && [[ ",$ONLY," != *",$c,"* ]]; then return 1; fi
  if [ -n "$SKIP" ] && [[ ",$SKIP," == *",$c,"* ]]; then return 1; fi
  return 0
}
has_any_build=0
for c in "${ALL[@]}"; do
  if selected "$c"; then case "$c" in static) ;; *) has_any_build=1 ;; esac; fi
done

SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
FW_BIN=${FW_BIN:-$YARP_ROOT/private/touch/novatek_ts_38_new_fw.bin}
ACF_BIN=${ACF_BIN:-$YARP_ROOT/private/audio/aw882xx_acf.bin}
CERT=${CERT:-$YARP_ROOT/private/woa/cert/mjt.crt}
KEY=${KEY:-$YARP_ROOT/private/woa/cert/mjt.key}
MAKE_CAT="$KIT/repro/woa/ufs-winpe/src/make_cat.py"
LOG=$OUT/build.log
: > "$LOG"
log(){ echo "[$(date +%H:%M:%S)] $*" | tee -a "$LOG"; }
die(){ echo "ERROR: $*" >&2; echo "ERROR: $*" >> "$LOG"; exit 1; }
run_logged(){
  local name=$1; shift
  log "building $name"
  if ! "$@" > "$OUT/logs/$name.log" 2>&1; then
    echo "----- $name failed (tail) -----" >&2
    tail -60 "$OUT/logs/$name.log" >&2 || true
    die "$name build failed (see $OUT/logs/$name.log)"
  fi
  tail -n 3 "$OUT/logs/$name.log" | sed 's/^/    /'
}
copy_pkg(){
  local src=$1 dst=$2; shift 2
  mkdir -p "$dst"
  for f in "$@"; do
    [ -f "$src/$f" ] || die "missing build output $src/$f"
    cp -f "$src/$f" "$dst/"
  done
}

# --- host tools / cert ---
OSSLSIGNCODE=${OSSLSIGNCODE:-}
if [ -z "$OSSLSIGNCODE" ]; then
  if command -v osslsigncode >/dev/null 2>&1; then
    OSSLSIGNCODE=$(command -v osslsigncode)
  elif [ -x "$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/bin/osslsigncode" ]; then
    OSSLSIGNCODE=$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/bin/osslsigncode
    export LD_LIBRARY_PATH="$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
  fi
fi
if [ "$has_any_build" = 1 ]; then
  [ -d "$SDK_PKG/wdk/c" ] || die "missing WDK/SDK tree at $SDK_PKG (run repro/woa/touch-winpe/src/setup_sdk.sh)"
  [ -x "$CLANG_BIN/clang-19" ] || die "missing clang-19 at $CLANG_BIN/clang-19 (set CLANG_BIN)"
  if [ ! -f "$CERT" ] || [ ! -f "$KEY" ]; then
    log "test cert/key not found; generating under $OUT/certs"
    bash "$KIT/repro/woa/touch-winpe/src/gen_cert.sh" "$OUT/certs" >> "$LOG"
    CERT=$OUT/certs/mjt.crt
    KEY=$OUT/certs/mjt.key
  fi
  [ -x "$OSSLSIGNCODE" ] || die "missing osslsigncode (install it or set OSSLSIGNCODE)"
fi

COMMON_ENV=(SDK_PKG="$SDK_PKG" CLANG_BIN="$CLANG_BIN" CERT="$CERT" KEY="$KEY" OSSLSIGNCODE="$OSSLSIGNCODE")

# --- drivers and apps ---
if selected ufs; then
  run_logged ufs env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/ufs-winpe/src/build.sh" "$YARP_ROOT" "$OUT/build/ufs"
  copy_pkg "$OUT/build/ufs/package" "$OUT/deploy/mojito_ufs" mojito_ufs.sys mojito_ufs.inf mojito_ufs.cat
  copy_pkg "$OUT/build/ufs/package" "$OUT/stage/mojito_ufs" mojito_ufs.sys mojito_ufs.inf mojito_ufs.cat
fi
if selected touch; then
  run_logged touch env "${COMMON_ENV[@]}" FW_BIN="$FW_BIN" UNSIGNED_CAT="${TOUCH_UNSIGNED_CAT:-}" bash "$KIT/repro/woa/touch-hid/src/build.sh" "$YARP_ROOT" "$OUT/build/touch"
  copy_pkg "$OUT/build/touch/package" "$OUT/deploy/mojito_touch" mojito_touch.sys mojito_touch.inf mojito_touch.cat
  copy_pkg "$OUT/build/touch/package" "$OUT/stage/mojito_touch" mojito_touch.sys mojito_touch.inf mojito_touch.cat
  cp -f "$CERT" "$OUT/stage/mojito_touch/mjt.crt"
fi
if selected keys; then
  run_logged keys env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/keys-hid/src/build.sh" "$YARP_ROOT" "$OUT/build/keys"
  copy_pkg "$OUT/build/keys/package" "$OUT/deploy/mojito_keys" mojito_keys.sys mojito_keys.inf mojito_keys.cat
fi
if selected link; then
  run_logged link env SDK_PKG="$SDK_PKG" CLANG_BIN="$CLANG_BIN" bash "$KIT/repro/woa/link/src/build.sh" "$OUT/deploy/mojito_link.exe"
  run_logged link_ui env SDK_PKG="$SDK_PKG" CLANG_BIN="$CLANG_BIN" bash "$KIT/repro/woa/link/src/build_ui.sh" "$OUT/deploy/mojito_link_ui.exe"
  cp -f "$OUT/deploy/mojito_link.exe" "$OUT/stage/mojito_link.exe"
fi
if selected battery; then
  run_logged battery env "${COMMON_ENV[@]}" UNSIGNED_CAT="${BATT_UNSIGNED_CAT:-}" bash "$KIT/repro/woa/battery/src/build.sh" "$YARP_ROOT" "$OUT/build/battery"
  copy_pkg "$OUT/build/battery" "$OUT/deploy/mojito_batt" mojito_batt.sys mojito_batt.inf
  [ -f "$OUT/build/battery/mojito_batt.cat" ] && cp -f "$OUT/build/battery/mojito_batt.cat" "$OUT/deploy/mojito_batt/" || true
fi
if selected usbc; then
  run_logged usbc env "${COMMON_ENV[@]}" UNSIGNED_CAT="${UCSI_UNSIGNED_CAT:-}" bash "$KIT/repro/woa/usbc/src/build.sh" "$YARP_ROOT" "$OUT/build/usbc"
  copy_pkg "$OUT/build/usbc/package" "$OUT/deploy/mojito_ucsi" mojito_ucsi.sys mojito_ucsi.inf
  [ -f "$OUT/build/usbc/package/mojito_ucsi.cat" ] && cp -f "$OUT/build/usbc/package/mojito_ucsi.cat" "$OUT/deploy/mojito_ucsi/" || true
fi
if selected audio; then
  run_logged audio env "${COMMON_ENV[@]}" ACF_BIN="$ACF_BIN" bash "$KIT/repro/woa/audio/src/build.sh" "$YARP_ROOT" "$OUT/build/audio"
  copy_pkg "$OUT/build/audio" "$OUT/deploy/mojito_audio" mojito_audio.sys mojito_audio.inf
fi
sign_camera(){
  local name=$1 script=$2
  run_logged "$name" env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/camera-win/src/$script" "$YARP_ROOT" "$OUT/build/$name"
  [ -f "$OUT/build/$name/${name}_unsigned.sys" ] || die "$name unsigned sys missing"
  mkdir -p "$OUT/deploy/$name"
  rm -f "$OUT/deploy/$name/${name}.sys"
  "$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n "$name" \
    -in "$OUT/build/$name/${name}_unsigned.sys" -out "$OUT/deploy/$name/${name}.sys" >> "$OUT/logs/$name.log" 2>&1
  cp -f "$OUT/build/$name/${name}.inf" "$OUT/deploy/$name/"
}
if selected cam; then sign_camera mojito_cam build.sh; fi
if selected cam_front; then sign_camera mojito_cam_front build_front.sh; fi
if selected bl; then
  run_logged bl env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/backlight/src/build.sh" "$YARP_ROOT" "$OUT/build/bl"
  mkdir -p "$OUT/deploy/services"; cp -f "$OUT/build/bl/mojito_bl.sys" "$OUT/deploy/services/"
fi
if selected pen; then
  run_logged pen env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/stylus/pen/src/build.sh" "$YARP_ROOT" "$OUT/build/pen"
  mkdir -p "$OUT/deploy/services"; cp -f "$OUT/build/pen/mojito_pen.sys" "$OUT/deploy/services/"
fi
if selected pwr; then
  run_logged pwr env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/power/src/build.sh" "$YARP_ROOT" "$OUT/build/pwr"
  mkdir -p "$OUT/deploy/services"; cp -f "$OUT/build/pwr/mojito_pwr.sys" "$OUT/deploy/services/"
fi
if selected refresh; then
  run_logged refresh env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/refresh/src/build.sh" "$YARP_ROOT" "$OUT/build/refresh"
  mkdir -p "$OUT/deploy/services"; cp -f "$OUT/build/refresh/mojito_refresh.sys" "$OUT/deploy/services/"
  # v3 qcom_gpu KMD does timing natively; deploy this status/pen-timing
  # variant instead of the 137 hook driver when using the v3 GPU stack.
  run_logged refresh_diag env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/refresh/src/build_diag.sh" "$YARP_ROOT" "$OUT/build/refresh"
  mkdir -p "$OUT/deploy/gpu_v3"; cp -f "$OUT/build/refresh/mojito_refresh_diag.sys" "$OUT/deploy/gpu_v3/mojito_refresh_v3_diag.sys"
  # The headless refresh/pen helper is a native ARM64 exe compiled on Linux
  # (User32/kernel32 imports + EnumDisplaySettingsW/ChangeDisplaySettingsExW).
  run_logged refresh_apply env SDK_PKG="$SDK_PKG" CLANG_BIN="$CLANG_BIN"     bash "$KIT/repro/woa/control-center/src/build_refresh_apply.sh" "$OUT/build/refresh/MojitoRefreshApply.exe"
  mkdir -p "$OUT/deploy/control-center"
  cp -f "$OUT/build/refresh/MojitoRefreshApply.exe" "$OUT/deploy/control-center/"
fi
if selected wcn; then
  run_logged wcn env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/wcn/src/build.sh" "$YARP_ROOT" "$OUT/build/wcn"
  copy_pkg "$OUT/build/wcn/package" "$OUT/deploy/nxbt" nxbt.sys nxbt.inf nxbt.cat
fi
if selected qcom_wlan; then
  run_logged qcom_wlan env "${COMMON_ENV[@]}" bash "$KIT/repro/woa/wcn/qcom-wlan/build.sh" "$YARP_ROOT" "$OUT/build/qcom_wlan"
  copy_pkg "$OUT/build/qcom_wlan/package" "$OUT/deploy/pkg_wlan" qcom_wlan.sys qcom_wlan.inf qcom_wlan.cat
fi
if selected sensors; then
  run_logged sensors env "${COMMON_ENV[@]}" MAKE_CAT="$MAKE_CAT" bash "$KIT/repro/woa/sensors-win/src/build.sh" "$YARP_ROOT" "$OUT/build/sensors"
  copy_pkg "$OUT/build/sensors/package" "$OUT/deploy/mojito_sensors" mojito_sensors.sys mojito_sensors.inf mojito_sensors.cat
  if [ -n "${QCOM_SENSORS_ORIG:-}" ]; then
    [ -n "${SENSOR_CONFIG_DIR:-}" ] && [ -n "${SENSOR_PERSIST_DIR:-}" ] || die "QCOM_SENSORS_ORIG needs SENSOR_CONFIG_DIR and SENSOR_PERSIST_DIR"
    mkdir -p "$OUT/deploy/sensors"
    run_logged qcom_sensors python3 "$KIT/repro/woa/sensors-win/tools/patch_qcom_sensors.py" \
      "$QCOM_SENSORS_ORIG" "$SENSOR_CONFIG_DIR" "$OUT/deploy/sensors/qcom_sensors.exe" "$SENSOR_PERSIST_DIR"
  fi
fi
if selected sensors_live; then
  run_logged sensors_live env SDK_PKG="$SDK_PKG" CLANG_BIN="$CLANG_BIN" bash "$KIT/repro/woa/sensors-win/client/build_live.sh" "$YARP_ROOT" "$OUT/build/sensors_live"
  mkdir -p "$OUT/deploy/sensors"; cp -f "$OUT/build/sensors_live/mojito_sensors_live.exe" "$OUT/deploy/sensors/"
fi
if selected helper; then
  mkdir -p "$OUT/stage"
  cp -f "$CERT" "$OUT/stage/mjt.crt"
  for f in "$OUT/stage/mjt.crt" "$OUT/stage/mojito_link.exe" \
           "$OUT/stage/mojito_ufs/mojito_ufs.inf" "$OUT/stage/mojito_touch/mojito_touch.inf"; do
    [ -f "$f" ] || die "helper needs staging files (build ufs/touch/link first or omit --only): $f"
  done
  run_logged helper env SDK_PKG="$SDK_PKG" CLANG_BIN="$CLANG_BIN" CERT="$CERT" \
    PLAN="${HELPER_PLAN:-a}" \
    bash "$KIT/repro/woa/cleanroom-26300/src/build_cleanroom_helper.sh" "$OUT/stage/mjt_init.exe"
fi
if selected static; then
  if [ ! -f "$CERT" ] || [ ! -f "$KEY" ]; then
    bash "$KIT/repro/woa/touch-winpe/src/gen_cert.sh" "$OUT/certs" >> "$LOG"
    CERT=$OUT/certs/mjt.crt
    KEY=$OUT/certs/mjt.key
  fi
  mkdir -p "$OUT/deploy/certs" "$OUT/deploy/scripts" "$OUT/deploy/charge-limit" "$OUT/deploy/wcn" "$OUT/deploy/sensors"
  cp -f "$CERT" "$OUT/deploy/certs/mjt.crt"
  cp -f "$CERT" "$OUT/stage/mjt.crt"
  mkdir -p "$OUT/stage/mojito_touch"
  cp -f "$CERT" "$OUT/stage/mojito_touch/mjt.crt"
  if command -v openssl >/dev/null 2>&1; then
    if openssl pkcs12 -export -out "$OUT/deploy/certs/mjt.pfx" -inkey "$KEY" -in "$CERT" \
         -passout pass:mojito -name "Mojito Test" >/dev/null 2>&1; then
      log "wrote deploy/certs/mjt.pfx (passphrase: mojito; for on-device catalog signing)"
    else
      log "WARN: could not create mjt.pfx; install_all.ps1 will need pre-generated catalogs"
    fi
  fi
  cp -f "$KIT/repro/woa/cleanroom-26300/src/install_all.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/cleanroom-26300/src/configure_cleanroom.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/cleanroom-26300/src/install_manual_switch.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/cleanroom-26300/src/check_cleanroom.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/dwm-stack-patch/install_dwm_patch.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/battery/charge-limit/install.ps1" \
        "$KIT/repro/woa/battery/charge-limit/MojitoChargeLimit.ps1" \
        "$KIT/repro/woa/battery/charge-limit/MojitoChargeLimit.vbs" "$OUT/deploy/charge-limit/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/wcn/scripts/wifi_watch.ps1" "$OUT/deploy/wcn/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/sensors-win/scripts/install_live.ps1" \
        "$KIT/repro/woa/sensors-win/scripts/verify_sensors.ps1" \
        "$KIT/repro/woa/sensors-win/scripts/check_sensors.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/usbc/scripts/usb_role_status.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/woa/diagnostics/boot_watch.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  cp -f "$KIT/repro/uefi/tools/read_ebsdiag.ps1" "$OUT/deploy/scripts/" 2>/dev/null || true
  # WinUI 3 control center cannot be built on Linux (XAML compiler is Windows-only).
  # Stage a prebuilt Windows publish directory via CONTROL_CENTER_OUT=... or $OUT/control-center.
  CC_SRC=${CONTROL_CENTER_OUT:-$OUT/control-center}
  if [ -d "$CC_SRC" ] && [ -f "$CC_SRC/MojitoControlCenter.exe" ]; then
    rm -rf "$OUT/deploy/control-center"
    mkdir -p "$OUT/deploy/control-center"
    cp -a "$CC_SRC"/. "$OUT/deploy/control-center"/
    # Always stage the install script from repo source so a stale copy in the
    # publish directory cannot drift from the documented install behavior.
    cp -f "$KIT/repro/woa/control-center/install.ps1" "$OUT/deploy/control-center/install.ps1"
    # Always replace any prebuilt helper in the publish directory with the
    # one just built from repo source (if refresh component was built).
    if [ -f "$OUT/build/refresh/MojitoRefreshApply.exe" ]; then
      cp -f "$OUT/build/refresh/MojitoRefreshApply.exe" "$OUT/deploy/control-center/MojitoRefreshApply.exe"
      log "injected freshly built MojitoRefreshApply.exe into deploy/control-center"
    fi
    log "staged control-center from $CC_SRC (install.ps1 included)"
  else
    log "WARN: control-center publish dir not supplied (build on Windows per repro/woa/control-center/README.md; set CONTROL_CENTER_OUT=... to the dotnet publish output dir or place it at $OUT/control-center); configure_cleanroom will fall back to legacy MojitoLink"
  fi
  cat > "$OUT/deploy/EXTERNAL-INPUTS.txt" <<'TXT'
External inputs NOT produced by build_all.sh (see cleanroom-26300/README.md):
  certs/erhai_test.cer, certs/erhai_driver_codesign.cer   from Erhai reference pack
  pkg_smmu/   qcom_smmu.{inf,sys,cat}                     from Erhai reference pack
  pkg_gpu/    Erhai pkg_gpu + 144v14 qcom_gpu.sys/cat     from Erhai reference pack + patch scripts (legacy 137; or use --gpu-v3-zip)
  GPU-STACK.txt stack=137|v3                               written by stage_external.sh
  (v3 GPU)    gpu_v3_pkg.zip from repro/woa/gpu/v3/build_v3_kmd.sh
              needs pinned Erhai source checkout (df4d7bd...), official v3 zip
              (fc85b90c...), and stock mojito vpu35_4v.mbn (58202226...)
  firmware/qcom-gpu/   gen80000_{gmu.bin,sqe.fw,aqe.fw}   from your own device stock firmware
  firmware/wcn7861/    amss.bin board.bin m3.bin tmel.bin aux_ucode.bin regdb.bin qdss_trace_config.bin
  firmware/wcn7861-bt/ brhbtfw20.tlv brhbtnv20.bin brhperifw20.tlv brhperinv20.bin tmel_peach_20.elf
                                                         from your own device stock firmware
  sensors/qcom_sensors.exe  patched qcom_sensors.exe      (or set QCOM_SENSORS_ORIG etc.)
  tools/devcon.exe                                           WDK ARM64 devcon.exe
  control-center/MojitoPen/  MojitoPen helper publish dir (Windows/Linux dotnet publish; optional)
  control-center/  prebuilt WinUI 3 publish dir (Windows dotnet publish; optional, set CONTROL_CENTER_OUT)
Built by build_all.sh (not external):
  pkg_wlan/   qcom_wlan.{inf,sys,cat}                     open-source 26.12.19.37
  gpu_v3/mojito_refresh_v3_diag.sys                       v3 status/pen refresh variant
  control-center/MojitoRefreshApply.exe                   native helper (refresh component)
TXT
fi

log "build outputs under $OUT"
find "$OUT/deploy" -maxdepth 2 -type f | sort | sed 's|.*/deploy/|  deploy/|' | tee -a "$LOG"
find "$OUT/stage" -maxdepth 2 -type f | sort | sed 's|.*/stage/|  stage/|' | tee -a "$LOG"
echo "BUILD_ALL_OK" | tee -a "$LOG"
