#!/usr/bin/env bash
# Stage external inputs into a build_all.sh deploy tree.
#
# Usage:
#   stage_external.sh <deploy-dir> \
#     [--erhai-pack <ErhaiPack-dir>] \
#     [--gpu-v3-zip <gpu_v3_pkg.zip>] \
#     [--gpu-fw <dir>] [--adsp-fw <dir>] [--wcn-fw <dir>] [--bt-fw <dir>] \
#     [--sensors-exe <patched qcom_sensors.exe>] \
#     [--devcon <devcon.exe>] [--no-gpu-patch]
#
# External inputs are NOT redistributed by this repository:
#   --erhai-pack : Erhai/OnePlus Pad 2 Pro reference package containing
#                  drivers/01_core/pkg_smmu, drivers/02_suite/pkg_gpu and
#                  certs/erhai_*.cer (pkg_wlan from the pack is legacy fallback
#                  only; build_all.sh builds the open-source qcom_wlan package)
#   --gpu-v3-zip : output of repro/woa/gpu/v3/build_v3_kmd.sh (gpu_v3_pkg.zip);
#                  selects the v3 GPU stack (qcom_gpu 27.1.2.x + v3 UMD +
#                  stock vpu35_4v.mbn) and skips the legacy 137 GPU patch.
#                  Writes deploy/GPU-STACK.txt (stack=v3); install_all.ps1 and
#                  configure_cleanroom.ps1 use it to select mojito_refresh_diag.
#   --gpu-fw     : your device's gen80000_{gmu.bin,sqe.fw,aqe.fw,zap.mbn}; the
#                  ZAP is now loaded by the Windows qcom_gpu KMD and must be the
#                  stock mojito-signed file (sha256 80eeed4d...)
#   --adsp-fw    : your device's stock ADSP files (adsp.mdt, adsp_dtb.mdt,
#                  adsp.bNN, adsp_dtb.bNN, *.jsn; 68 files from 076 modem image).
#                  Loaded by mojito_batt from System32\drivers\mojito_adsp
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
if [ $# -lt 1 ]; then sed -n '2,46p' "$0" >&2; exit 2; fi
DEPLOY=$1; shift
KIT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd)
ERHAI=""; GPU_V3_ZIP=""; GPU_FW=""; ADSP_FW=""; WCN_FW=""; BT_FW=""; SENS_EXE=""; DEVCON=""; GPU_PATCH=1
while [ $# -gt 0 ]; do
  case "$1" in
    --erhai-pack) ERHAI=${2:?}; shift 2 ;;
    --gpu-v3-zip) GPU_V3_ZIP=${2:?}; shift 2 ;;
    --gpu-fw) GPU_FW=${2:?}; shift 2 ;;
    --adsp-fw) ADSP_FW=${2:?}; shift 2 ;;
    --wcn-fw) WCN_FW=${2:?}; shift 2 ;;
    --bt-fw) BT_FW=${2:?}; shift 2 ;;
    --sensors-exe) SENS_EXE=${2:?}; shift 2 ;;
    --devcon) DEVCON=${2:?}; shift 2 ;;
    --no-gpu-patch) GPU_PATCH=0; shift ;;
    -h|--help) sed -n '2,46p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done
[ -d "$DEPLOY" ] || { echo "missing deploy dir: $DEPLOY" >&2; exit 1; }
log(){ echo "[stage] $*"; }
die(){ echo "ERROR: $*" >&2; exit 1; }
WLAN_VER=$(sed -n 's/^#define WCN_DRIVER_VERSION "\(.*\)"/\1/p' "$KIT/repro/woa/wcn/qcom-wlan/src/version.h" | head -n1)
WLAN_VER=${WLAN_VER:-unknown}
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
  for pair in "pkg_smmu:$SRC_SMMU"; do
    d=${pair%%:*}; s=${pair#*:}; mkdir -p "$DEPLOY/$d"; cp -a "$s"/. "$DEPLOY/$d"/
    log "copied $d ($(find "$DEPLOY/$d" -maxdepth 1 -type f | wc -l) files)"
  done
  if [ -z "$GPU_V3_ZIP" ]; then
    [ -n "$SRC_GPU" ] || die "pkg_gpu not found under $ERHAI"
    mkdir -p "$DEPLOY/pkg_gpu"; cp -a "$SRC_GPU"/. "$DEPLOY/pkg_gpu"/
    log "copied pkg_gpu ($(find "$DEPLOY/pkg_gpu" -maxdepth 1 -type f | wc -l) files)"
  else
    log "using --gpu-v3-zip; skipping Erhai legacy pkg_gpu/137 patch"
  fi
  if [ -f "$DEPLOY/pkg_wlan/qcom_wlan.sys" ]; then
    log "keeping build_all qcom_wlan package (open-source $WLAN_VER); not overwriting with Erhai pkg_wlan"
  elif [ -n "$SRC_WLAN" ]; then
    mkdir -p "$DEPLOY/pkg_wlan"; cp -a "$SRC_WLAN"/. "$DEPLOY/pkg_wlan"/
    log "WARN: copied legacy Erhai pkg_wlan (run build_all.sh incomplete? this is NOT the latest $WLAN_VER driver)"
  else
    die "pkg_wlan missing: run build_all.sh with qcom_wlan or supply Erhai pkg_wlan (legacy fallback)"
  fi
  for c in erhai_test.cer erhai_driver_codesign.cer; do
    f=$(find "$ERHAI" -type f -name "$c" | head -n1 || true)
    [ -n "$f" ] && { mkdir -p "$DEPLOY/certs"; cp -f "$f" "$DEPLOY/certs/"; log "cert $c"; }
  done
  if [ -z "$GPU_V3_ZIP" ] && [ "$GPU_PATCH" = 1 ] && [ -f "$DEPLOY/pkg_gpu/qcom_gpu.sys" ]; then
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

# --- GPU v3 package override ---
if [ -n "$GPU_V3_ZIP" ]; then
  [ -f "$GPU_V3_ZIP" ] || die "missing --gpu-v3-zip file: $GPU_V3_ZIP"
  TMPG=$(mktemp -d)
  python3 - "$GPU_V3_ZIP" "$TMPG" <<'PYG'
import sys, zipfile, pathlib, shutil
z = zipfile.ZipFile(sys.argv[1]); out = pathlib.Path(sys.argv[2])
n = 0
for info in z.infolist():
    if info.is_dir(): continue
    parts = pathlib.PurePosixPath(info.filename).parts
    if '..' in parts or info.filename.startswith('/'):
        raise SystemExit('bad zip path: ' + info.filename)
    if parts and parts[0] == 'pkg_gpu': parts = parts[1:]
    if not parts: continue
    dst = out.joinpath(*parts); dst.parent.mkdir(parents=True, exist_ok=True)
    with z.open(info) as src, open(dst, 'wb') as f: shutil.copyfileobj(src, f)
    n += 1
print('extracted', n, 'files')
PYG
  for need in qcom_gpu.inf qcom_gpu.sys vpu35_4v.mbn; do
    [ -f "$TMPG/$need" ] || die "GPU v3 zip missing $need"
  done
  rm -rf "$DEPLOY/pkg_gpu"; mkdir -p "$DEPLOY/pkg_gpu"; cp -a "$TMPG"/. "$DEPLOY/pkg_gpu"/
  if [ -z "$GPU_FW" ]; then
    mkdir -p "$DEPLOY/firmware/qcom-gpu"
    for n in gen80000_gmu.bin gen80000_sqe.fw gen80000_aqe.fw; do
      [ -f "$TMPG/$n" ] && cp -f "$TMPG/$n" "$DEPLOY/firmware/qcom-gpu/$n" && log "v3 package fallback firmware $n (pass --gpu-fw for your stock files)"
    done
  fi
  rm -rf "$TMPG"
  printf 'stack=v3\nsource=%s\n' "$(basename "$GPU_V3_ZIP")" > "$DEPLOY/GPU-STACK.txt"
  log "GPU v3 package staged: sys=$(sha256sum "$DEPLOY/pkg_gpu/qcom_gpu.sys" | awk '{print $1}') inf=$(sha256sum "$DEPLOY/pkg_gpu/qcom_gpu.inf" | awk '{print $1}') vpu=$(sha256sum "$DEPLOY/pkg_gpu/vpu35_4v.mbn" | awk '{print $1}')"
elif [ -f "$DEPLOY/pkg_gpu/qcom_gpu.sys" ]; then
  printf 'stack=137\n' > "$DEPLOY/GPU-STACK.txt"
  log "GPU stack=137 recorded in GPU-STACK.txt"
fi

# --- GPU firmware ---
if [ -n "$GPU_FW" ]; then
  for n in gen80000_gmu.bin gen80000_sqe.fw gen80000_aqe.fw gen80000_zap.mbn; do
    f=$(find_in "$GPU_FW" "$n" || true); [ -n "$f" ] || die "missing GPU firmware $n under $GPU_FW"
    copy_fw "$f" "$DEPLOY/firmware/qcom-gpu" "$n"
  done
  ZAP_SHA=$(sha256sum "$DEPLOY/firmware/qcom-gpu/gen80000_zap.mbn" | awk '{print $1}')
  [ "$ZAP_SHA" != "c67fa4d6c78357a7d04cee8fbc450e88ed351e423a9a679d823c2cbca1af4432" ] || \
    die "gen80000_zap.mbn is the Erhai-signed copy; use the stock mojito-signed ZAP"
  if [ -d "$DEPLOY/pkg_gpu" ]; then
    cp -f "$DEPLOY/firmware/qcom-gpu/gen80000_zap.mbn" "$DEPLOY/pkg_gpu/gen80000_zap.mbn"
    log "pkg_gpu/gen80000_zap.mbn replaced with stock mojito-signed copy ($ZAP_SHA)"
  fi
fi

# --- ADSP firmware (stock 076 files, loaded by mojito_batt Windows driver) ---
if [ -n "$ADSP_FW" ]; then
  [ -d "$ADSP_FW" ] || die "missing --adsp-fw dir: $ADSP_FW"
  [ -n "$(find_in "$ADSP_FW" adsp.mdt || true)" ] || die "missing adsp.mdt under $ADSP_FW"
  [ -n "$(find_in "$ADSP_FW" adsp_dtb.mdt || true)" ] || die "missing adsp_dtb.mdt under $ADSP_FW"
  mkdir -p "$DEPLOY/firmware/mojito_adsp"
  count=0
  while IFS= read -r -d '' f; do
    cp -f "$f" "$DEPLOY/firmware/mojito_adsp/$(basename "$f")"
    count=$((count + 1))
  done < <(find "$ADSP_FW" -maxdepth 1 -type f \( -name 'adsp*' -o -name '*.jsn' \) -print0)
  [ "$count" -ge 60 ] || die "adsp-fw has only $count files (expected 68 stock ADSP files)"
  log "ADSP firmware staged: $count files, adsp.mdt=$(sha256sum "$DEPLOY/firmware/mojito_adsp/adsp.mdt" | awk '{print $1}') dtb=$(sha256sum "$DEPLOY/firmware/mojito_adsp/adsp_dtb.mdt" | awk '{print $1}')"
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
  check_bt_fw() {
    local name=$1 expected=$2 got
    got=$(sha256sum "$DEPLOY/firmware/wcn7861-bt/$name" | awk '{print $1}')
    if [ "$got" != "$expected" ] && [ "${ALLOW_ANY_BT_FW:-0}" != "1" ]; then
      die "BT firmware $name hash $got != stock mojito 076 $expected; pass this device's stock BT firmware (not Erhai/other) or set ALLOW_ANY_BT_FW=1 to override."
    fi
  }
  check_bt_fw brhbtfw20.tlv 1d55257cab6b5002463f9271f2d7285b67b22473d78503ab3805559c6b823334
  check_bt_fw brhbtnv20.bin 34450975983f8a26a32ab067489e3f7bcdd55378ce322271921918491a42b284
  check_bt_fw brhperifw20.tlv a17b3a674df2c2536cd71fb6a3fabf230612d42dd8cc33d851bb0eb27632abb4
  check_bt_fw brhperinv20.bin d962f191b175e3daba56497ff1a3be436b1db336cef444717441be259093caa2
  check_bt_fw tmel_peach_20.elf bdd87062361ba7e786847ee5e762ab0e940869ad23abf43e6655028a579a3d70
fi

if [ -n "$SENS_EXE" ]; then
  [ -f "$SENS_EXE" ] || die "missing sensors exe: $SENS_EXE"
  mkdir -p "$DEPLOY/sensors"; cp -f "$SENS_EXE" "$DEPLOY/sensors/qcom_sensors.exe"
  sens_sha=$(sha256sum "$DEPLOY/sensors/qcom_sensors.exe" | awk '{print $1}')
  log "sensors/qcom_sensors.exe $sens_sha"
  case "$sens_sha" in
    674b49a1927e4b17c5aaba019617b529edcc1e46efa94145dac02df0d7e4b7ad|3d04025bc6d1e37f67b07c94303d52ae1437d9305cbb4cbe0f77a225e334c463)
      if [ "${ALLOW_FULL_QCOM_SENSORS:-0}" != "1" ]; then
        die "qcom_sensors.exe is the full-config build ($sens_sha); it loads sensors absent on TB522FU (och1909/lps22df/...) and crashes the ADSP sensor PD, freezing battery/UCSI. Use the minimal-config patched qcom_sensors.exe (see repro/woa/sensors-win/README.md) or set ALLOW_FULL_QCOM_SENSORS=1 to override."
      fi ;;
  esac
  # Also catch rebuilt full-config binaries whose hash differs: the embedded
  # archive still carries the pakala_och1909_0.json config absent on mojito.
  if grep -aq 'och1909' "$DEPLOY/sensors/qcom_sensors.exe" && [ "${ALLOW_FULL_QCOM_SENSORS:-0}" != "1" ]; then
    die "qcom_sensors.exe contains pakala_och1909 config (full-config build); rebuild with the minimal config set or set ALLOW_FULL_QCOM_SENSORS=1 to override."
  fi
fi
if [ -n "$DEVCON" ]; then
  [ -f "$DEVCON" ] || die "missing devcon: $DEVCON"
  mkdir -p "$DEPLOY/tools"; cp -f "$DEVCON" "$DEPLOY/tools/devcon.exe"
  log "tools/devcon.exe copied"
fi
echo "STAGE_EXTERNAL_OK (deploy=$DEPLOY)"
