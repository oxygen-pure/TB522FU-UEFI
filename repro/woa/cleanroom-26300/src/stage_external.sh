#!/usr/bin/env bash
# Stage external inputs into a build_all.sh deploy tree.
#
# Usage:
#   stage_external.sh <deploy-dir> \
#     [--erhai-pack <ErhaiPack-dir>] \
#     [--gpu-fw <dir>] [--wcn-fw <dir>] [--bt-fw <dir>] \
#     [--sensors-exe <patched qcom_sensors.exe>] \
#     [--devcon <devcon.exe>] [--no-gpu-patch]
#
# External inputs are NOT redistributed by this repository:
#   --erhai-pack : Erhai/OnePlus Pad 2 Pro reference package containing
#                  drivers/01_core/pkg_smmu, drivers/02_suite/pkg_gpu and
#                  certs/erhai_*.cer (pkg_wlan from the pack is legacy fallback
#                  only; build_all.sh builds the open-source qcom_wlan package)
#   --gpu-fw     : your device's gen80000_{gmu.bin,sqe.fw,aqe.fw}
#   --wcn-fw     : your device's stock WCN7861 firmware (canonical names or
#                  amss20.bin / bdwlan.elf / phy_ucode20.elf / tmel_peach_20.elf /
#                  aux_ucode20.elf / regdb / qdss_trace_config_v2.cfg)
#   --bt-fw      : your device's stock BT firmware: brhbtfw20.tlv,
#                  brhbtnv20.bin, brhperifw20.tlv, brhperinv20.bin,
#                  tmel_peach_20.elf (searched recursively under the directory)
#   --sensors-exe: patched qcom_sensors.exe (see sensors-win/README.md)
#   --devcon     : WDK ARM64 devcon.exe (needed for root devices)
#
# GPU patch (default on): stock qcom_gpu.sys (sha 72112edd...) is patched with
# repro/woa/gpu/patch_qcom_gpu_multimode.py, signed with CERT/KEY, and
# a830_umd_arm64.dll is patched with patch_a830_umd_memory.py. Set CERT/KEY or
# have $YARP_ROOT/private/woa/cert/mjt.{crt,key}; pass --no-gpu-patch to skip.
set -euo pipefail
if [ $# -lt 1 ]; then sed -n '2,28p' "$0" >&2; exit 2; fi
DEPLOY=$1; shift
KIT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd)
ERHAI=""; GPU_FW=""; WCN_FW=""; BT_FW=""; SENS_EXE=""; DEVCON=""; GPU_PATCH=1
while [ $# -gt 0 ]; do
  case "$1" in
    --erhai-pack) ERHAI=${2:?}; shift 2 ;;
    --gpu-fw) GPU_FW=${2:?}; shift 2 ;;
    --wcn-fw) WCN_FW=${2:?}; shift 2 ;;
    --bt-fw) BT_FW=${2:?}; shift 2 ;;
    --sensors-exe) SENS_EXE=${2:?}; shift 2 ;;
    --devcon) DEVCON=${2:?}; shift 2 ;;
    --no-gpu-patch) GPU_PATCH=0; shift ;;
    -h|--help) sed -n '2,28p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done
[ -d "$DEPLOY" ] || { echo "missing deploy dir: $DEPLOY" >&2; exit 1; }
log(){ echo "[stage] $*"; }
die(){ echo "ERROR: $*" >&2; exit 1; }
find_in(){ local dir=$1; shift; for n in "$@"; do
  local f; f=$(find "$dir" -type f -iname "$n" | head -n1 || true)
  [ -n "$f" ] && { echo "$f"; return 0; }
done; return 1; }
copy_fw(){ local src=$1 dst=$2 name=$3; mkdir -p "$dst"; cp -f "$src" "$dst/$name"; log "firmware $name $(stat -c%s "$dst/$name") $(sha256sum "$dst/$name" | awk '{print $1}')"; }

# --- Erhai reference drivers/certs ---
if [ -n "$ERHAI" ]; then
  [ -d "$ERHAI" ] || die "Erhai pack not found: $ERHAI"
  SRC_SMMU=$(find "$ERHAI" -type d -name pkg_smmu | head -n1 || true)
  SRC_WLAN=$(find "$ERHAI" -type d -name pkg_wlan | head -n1 || true)
  SRC_GPU=$(find "$ERHAI" -type d -name pkg_gpu | head -n1 || true)
  [ -n "$SRC_SMMU" ] || die "pkg_smmu not found under $ERHAI"
  [ -n "$SRC_GPU" ] || die "pkg_gpu not found under $ERHAI"
  for pair in "pkg_smmu:$SRC_SMMU" "pkg_gpu:$SRC_GPU"; do
    d=${pair%%:*}; s=${pair#*:}; mkdir -p "$DEPLOY/$d"; cp -a "$s"/. "$DEPLOY/$d"/
    log "copied $d ($(find "$DEPLOY/$d" -maxdepth 1 -type f | wc -l) files)"
  done
  if [ -f "$DEPLOY/pkg_wlan/qcom_wlan.sys" ]; then
    log "keeping build_all qcom_wlan package (open-source 26.12.19.19); not overwriting with Erhai pkg_wlan"
  elif [ -n "$SRC_WLAN" ]; then
    mkdir -p "$DEPLOY/pkg_wlan"; cp -a "$SRC_WLAN"/. "$DEPLOY/pkg_wlan"/
    log "WARN: copied legacy Erhai pkg_wlan (run build_all.sh incomplete? this is NOT the latest 26.12.19.19 driver)"
  else
    die "pkg_wlan missing: run build_all.sh with qcom_wlan or supply Erhai pkg_wlan (legacy fallback)"
  fi
  for c in erhai_test.cer erhai_driver_codesign.cer; do
    f=$(find "$ERHAI" -type f -name "$c" | head -n1 || true)
    [ -n "$f" ] && { mkdir -p "$DEPLOY/certs"; cp -f "$f" "$DEPLOY/certs/"; log "cert $c"; }
  done
  if [ "$GPU_PATCH" = 1 ] && [ -f "$DEPLOY/pkg_gpu/qcom_gpu.sys" ]; then
    STOCK_SHA=$(sha256sum "$DEPLOY/pkg_gpu/qcom_gpu.sys" | awk '{print $1}')
    if [ "$STOCK_SHA" = "72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892" ]; then
      YARP_ROOT=${YARP_ROOT:-$(cd "$KIT/../.." && pwd)}
      CERT=${CERT:-$YARP_ROOT/private/woa/cert/mjt.crt}
      KEY=${KEY:-$YARP_ROOT/private/woa/cert/mjt.key}
      OSSLSIGNCODE=${OSSLSIGNCODE:-$(command -v osslsigncode || true)}
      if [ -z "$OSSLSIGNCODE" ] && [ -x "$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/bin/osslsigncode" ]; then
        OSSLSIGNCODE=$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/bin/osslsigncode
        export LD_LIBRARY_PATH="$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
      fi
      if [ -f "$CERT" ] && [ -f "$KEY" ] && [ -x "$OSSLSIGNCODE" ]; then
        TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
        python3 "$KIT/repro/woa/gpu/patch_qcom_gpu_multimode.py" "$DEPLOY/pkg_gpu/qcom_gpu.sys" -o "$TMP/qcom_gpu_144v14_unsigned.sys" | tee "$DEPLOY/GPU-PATCH.txt"
        python3 "$KIT/repro/woa/gpu/patch_qcom_gpu_idle_timer.py" "$TMP/qcom_gpu_144v14_unsigned.sys" -o "$TMP/qcom_gpu_144v14_idle_unsigned.sys" | tee -a "$DEPLOY/GPU-PATCH.txt"
        "$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n qcom_gpu -in "$TMP/qcom_gpu_144v14_idle_unsigned.sys" -out "$TMP/qcom_gpu_144v14_idle.sys" >> "$DEPLOY/GPU-PATCH.txt" 2>&1
        mv -f "$TMP/qcom_gpu_144v14_idle.sys" "$DEPLOY/pkg_gpu/qcom_gpu.sys"
        log "GPU sys patched to 144v14 + idle-timer and signed: $(sha256sum "$DEPLOY/pkg_gpu/qcom_gpu.sys" | awk '{print $1}')"
        if [ -f "$DEPLOY/pkg_gpu/a830_umd_arm64.dll" ]; then
          python3 "$KIT/repro/woa/gpu/patch_a830_umd_memory.py" "$DEPLOY/pkg_gpu/a830_umd_arm64.dll" -o "$TMP/a830_umd_arm64.dll" >> "$DEPLOY/GPU-PATCH.txt"
          mv -f "$TMP/a830_umd_arm64.dll" "$DEPLOY/pkg_gpu/a830_umd_arm64.dll"
          log "UMD DLL patched: $(sha256sum "$DEPLOY/pkg_gpu/a830_umd_arm64.dll" | awk '{print $1}')"
        fi
      else
        log "WARN: stock qcom_gpu.sys left unpatched (need CERT/KEY + osslsigncode, or use --no-gpu-patch)"
      fi
    else
      log "pkg_gpu/qcom_gpu.sys is not the pinned stock hash ($STOCK_SHA); leaving as supplied"
    fi
  fi
fi

# --- GPU firmware ---
if [ -n "$GPU_FW" ]; then
  for n in gen80000_gmu.bin gen80000_sqe.fw gen80000_aqe.fw; do
    f=$(find_in "$GPU_FW" "$n" || true); [ -n "$f" ] || die "missing GPU firmware $n under $GPU_FW"
    copy_fw "$f" "$DEPLOY/firmware/qcom-gpu" "$n"
  done
fi

# --- WCN7861 firmware (stock device files; names may be stock or canonical) ---
if [ -n "$WCN_FW" ]; then
  map=(
    "amss.bin:amss.bin:amss20.bin"
    "board.bin:board.bin:bdwlan.elf"
    "m3.bin:m3.bin:phy_ucode20.elf:phy_ucode.elf"
    "tmel.bin:tmel.bin:tmel_peach_20.elf"
    "aux_ucode.bin:aux_ucode.bin:aux_ucode20.elf"
    "regdb.bin:regdb.bin:regdb"
    "qdss_trace_config.bin:qdss_trace_config.bin:qdss_trace_config_v2.cfg"
  )
  for spec in "${map[@]}"; do
    IFS=: read -r -a names <<< "$spec"
    dst=${names[0]}; src=""
    for cand in "${names[@]}"; do src=$(find_in "$WCN_FW" "$cand" || true); [ -n "$src" ] && break; done
    [ -n "$src" ] || die "missing WCN firmware ${names[*]} under $WCN_FW"
    copy_fw "$src" "$DEPLOY/firmware/wcn7861" "$dst"
  done
fi

# --- BT firmware ---
if [ -n "$BT_FW" ]; then
  f=$(find_in "$BT_FW" brhbtfw20.tlv brhbtfw20.device.tlv || true); [ -n "$f" ] || die "missing brhbtfw20.tlv under $BT_FW"
  copy_fw "$f" "$DEPLOY/firmware/wcn7861-bt" brhbtfw20.tlv
  f=$(find_in "$BT_FW" brhbtnv20.bin brhbtnv20.device.bin || true); [ -n "$f" ] || die "missing brhbtnv20.bin under $BT_FW"
  copy_fw "$f" "$DEPLOY/firmware/wcn7861-bt" brhbtnv20.bin
  f=$(find_in "$BT_FW" brhperifw20.tlv || true); [ -n "$f" ] || die "missing brhperifw20.tlv under $BT_FW (needed for 8 Mbaud WCN7861 bring-up)"
  copy_fw "$f" "$DEPLOY/firmware/wcn7861-bt" brhperifw20.tlv
  f=$(find_in "$BT_FW" brhperinv20.bin || true); [ -n "$f" ] || die "missing brhperinv20.bin under $BT_FW (needed for 8 Mbaud WCN7861 bring-up)"
  copy_fw "$f" "$DEPLOY/firmware/wcn7861-bt" brhperinv20.bin
  f=$(find_in "$BT_FW" tmel_peach_20.elf || true); [ -n "$f" ] || die "missing tmel_peach_20.elf under $BT_FW (needed for 8 Mbaud WCN7861 bring-up)"
  copy_fw "$f" "$DEPLOY/firmware/wcn7861-bt" tmel_peach_20.elf
fi

if [ -n "$SENS_EXE" ]; then
  [ -f "$SENS_EXE" ] || die "missing sensors exe: $SENS_EXE"
  mkdir -p "$DEPLOY/sensors"; cp -f "$SENS_EXE" "$DEPLOY/sensors/qcom_sensors.exe"
  log "sensors/qcom_sensors.exe $(sha256sum "$DEPLOY/sensors/qcom_sensors.exe" | awk '{print $1}')"
fi
if [ -n "$DEVCON" ]; then
  [ -f "$DEVCON" ] || die "missing devcon: $DEVCON"
  mkdir -p "$DEPLOY/tools"; cp -f "$DEVCON" "$DEPLOY/tools/devcon.exe"
  log "tools/devcon.exe copied"
fi
echo "STAGE_EXTERNAL_OK (deploy=$DEPLOY)"
