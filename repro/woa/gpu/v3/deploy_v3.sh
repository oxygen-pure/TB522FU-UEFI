#!/usr/bin/env bash
# Host-side orchestrator for the staged v3 package over MojitoLink.
# Usage:
#   deploy_v3.sh <YARP_ROOT> <PKG_ZIP> [--skip-install] [--refresh-diag DIAG_SYS]
# Requires: pyusb-capable PYTHON for mojitolink.py; CERT/KEY + sign_windows_cat.py
# dependencies on host. It NEVER reboots the device.
# Steps: upload scripts+zip -> device Extract-Archive -> New-FileCatalog ->
#        download unsigned cat -> sign on host -> upload cat ->
#        install_v3_gpu.ps1 (optional) -> optional install_refresh_diag.ps1.
# Install the refresh diag variant only AFTER the v3 KMD has booted and
# verify_v3_gpu.ps1 passes; otherwise pass --skip-install and run that step
# manually later (see README.md).
set -euo pipefail
if [ $# -lt 2 ]; then sed -n '2,12p' "$0" >&2; exit 2; fi
YARP_ROOT=$(cd -- "$1" && pwd); PKG_ZIP=$2; shift 2
KIT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd)
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
SKIP_INSTALL=0; DIAG=""
while [ $# -gt 0 ]; do
  case "$1" in
    --skip-install) SKIP_INSTALL=1; shift ;;
    --refresh-diag) DIAG=${2:?}; shift 2 ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done
[ -f "$PKG_ZIP" ] || { echo "package zip not found: $PKG_ZIP" >&2; exit 1; }
PY=${PYTHON:-python3}
LINK=("$PY" "$KIT/repro/woa/link/src/mojitolink.py")
CERT=${CERT:-$YARP_ROOT/private/woa/cert/mjt.crt}
KEY=${KEY:-$YARP_ROOT/private/woa/cert/mjt.key}
SIGN=$KIT/repro/woa/wcn/src/sign_windows_cat.py
[ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing CERT/KEY ($CERT / $KEY)" >&2; exit 1; }
"${LINK[@]}" ping >/dev/null
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
rps() { "${LINK[@]}" exec "powershell -NoProfile -ExecutionPolicy Bypass -File $1" 2>&1; }
out=$("${LINK[@]}" exec 'powershell -NoProfile -Command "New-Item -ItemType Directory -Force -Path C:\Windows\Temp\gpu_v3 | Out-Null; Write-Output DIR_OK"' 2>&1)
echo "$out"
for f in make_catalog.ps1 install_v3_gpu.ps1 install_refresh_diag.ps1 verify_v3_gpu.ps1 test_native_refresh.ps1; do
  "${LINK[@]}" write "$HERE/$f" "C:\\Windows\\Temp\\gpu_v3\\$f" >/dev/null
done
echo "uploading package $(stat -c%s "$PKG_ZIP") bytes..."
"${LINK[@]}" write "$PKG_ZIP" 'C:\Windows\Temp\gpu_v3_pkg.zip' >/dev/null
cat > "$TMP/extract.ps1" <<'PS'
$ErrorActionPreference='Stop'
$dst='C:\Windows\Temp\gpu_v3\pkg_gpu'
if(Test-Path -LiteralPath $dst){ Remove-Item -LiteralPath $dst -Recurse -Force }
Expand-Archive -LiteralPath 'C:\Windows\Temp\gpu_v3_pkg.zip' -DestinationPath 'C:\Windows\Temp\gpu_v3' -Force
if(Test-Path -LiteralPath 'C:\Windows\Temp\gpu_v3\pkg_gpu\pkg_gpu'){ Move-Item -LiteralPath 'C:\Windows\Temp\gpu_v3\pkg_gpu\pkg_gpu' -Destination 'C:\Windows\Temp\gpu_v3\pkg_gpu_tmp' -Force; Remove-Item -LiteralPath 'C:\Windows\Temp\gpu_v3\pkg_gpu' -Recurse -Force; Move-Item -LiteralPath 'C:\Windows\Temp\gpu_v3\pkg_gpu_tmp' -Destination 'C:\Windows\Temp\gpu_v3\pkg_gpu' -Force }
Write-Output 'EXTRACT_OK'
PS
"${LINK[@]}" write "$TMP/extract.ps1" 'C:\Windows\Temp\gpu_v3\extract_pkg.ps1' >/dev/null
rps 'C:\Windows\Temp\gpu_v3\extract_pkg.ps1'
rps 'C:\Windows\Temp\gpu_v3\make_catalog.ps1 -PkgDir C:\Windows\Temp\gpu_v3\pkg_gpu' | tee "$TMP/cat.log"
grep -q '^CATALOG_UNSIGNED=' "$TMP/cat.log" || { echo 'catalog generation failed' >&2; exit 1; }
"${LINK[@]}" read 'C:\Windows\Temp\gpu_v3\pkg_gpu\qcom_gpu_unsigned.cat' "$TMP/unsigned.cat" >/dev/null
"$PY" "$SIGN" "$TMP/unsigned.cat" "$TMP/qcom_gpu.cat" "$CERT" "$KEY"
"${LINK[@]}" write "$TMP/qcom_gpu.cat" 'C:\Windows\Temp\gpu_v3\pkg_gpu\qcom_gpu.cat' >/dev/null
if [ "$SKIP_INSTALL" = 1 ]; then
  if [ -n "$DIAG" ]; then
    [ -f "$DIAG" ] || { echo "diag sys not found: $DIAG" >&2; exit 1; }
    "${LINK[@]}" write "$DIAG" 'C:\Windows\Temp\gpu_v3\mojito_refresh_v3_diag.sys' >/dev/null
    rps 'C:\Windows\Temp\gpu_v3\install_refresh_diag.ps1 -DiagSys C:\Windows\Temp\gpu_v3\mojito_refresh_v3_diag.sys'
  else
    echo "STAGED_ONLY=1 (run C:\\Windows\\Temp\\gpu_v3\\install_v3_gpu.ps1 -PkgDir C:\\Windows\\Temp\\gpu_v3\\pkg_gpu)"
  fi
  exit 0
fi
if [ -n "$DIAG" ]; then
  echo "ERROR: install refresh diag only after the v3 KMD has booted and verify_v3_gpu.ps1 passes; use --skip-install --refresh-diag $DIAG" >&2
  exit 2
fi
rps 'C:\Windows\Temp\gpu_v3\install_v3_gpu.ps1 -PkgDir C:\Windows\Temp\gpu_v3\pkg_gpu'
echo "NEXT: reboot normally when install requested it, then run:"
echo "  ${LINK[*]} exec 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\\Windows\\Temp\\gpu_v3\\verify_v3_gpu.ps1'"
