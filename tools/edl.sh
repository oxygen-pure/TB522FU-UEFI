#!/bin/bash
# Portable EDL wrapper for bkerler/edl (TB522FU / mojito).
#
# Usage matches bkerler/edl:
#   tools/edl.sh printgpt
#   tools/edl.sh r <partition> <file> --lun=<n>
#   tools/edl.sh w <partition> <file> --lun=<n>
#   tools/edl.sh rs <lba> <count> <file> --lun=<n>
#   tools/edl.sh ws <lba> <file> --lun=<n>
#   tools/edl.sh qfil <rawprograms> <patches> <image-dir/>
#   tools/edl.sh reset
#
# The EDL programmer (xbl_s_devprg_ns.melf) and sources/edl tree are NOT
# redistributed.  Set:
#   YARP_ROOT   workspace containing sources/edl, sources/uefi_ref/... venv,
#               .edl-deps and private/firmware_TZ_2.5.10.076/... (auto-detected
#               for the usual <workspace>/release/TB522FU-UEFI layout)
#   EDL_LOADER  path to your device's stock programmer (overrides default)
#   EDL_PYTHON  python with pyusb/pyserial/docopt/pycryptodomex (default:
#               SunUEFI venv, then python3)
#   EDL_DEPS    extra PYTHONPATH directory (default $YARP_ROOT/.edl-deps if present)
#   EDL_SOURCE  path to bkerler/edl checkout containing edl.py (default
#               $YARP_ROOT/sources/edl)
set -euo pipefail
SELF=$(readlink -f "$0")
REPO=$(cd -- "$(dirname -- "$SELF")/.." && pwd)
if [ -z "${YARP_ROOT:-}" ]; then
  if [ -d "$REPO/../../sources/edl" ] || [ -d "$REPO/../../private" ]; then
    YARP_ROOT=$(cd -- "$REPO/../.." && pwd)
  elif [ -d "$REPO/../sources/edl" ]; then
    YARP_ROOT=$(cd -- "$REPO/.." && pwd)
  else
    echo "FAIL: cannot locate workspace; set YARP_ROOT to the directory containing sources/edl" >&2
    exit 1
  fi
fi
EDL_SOURCE=${EDL_SOURCE:-$YARP_ROOT/sources/edl}
LOADER=${EDL_LOADER:-$YARP_ROOT/private/firmware_TZ_2.5.10.076/TB522_ZUXOS_2.5.10.076_Tool/image/xbl_s_devprg_ns.melf}
PY=${EDL_PYTHON:-$YARP_ROOT/sources/uefi_ref/Project-SunUEFI/.venv/bin/python}
DEPS=${EDL_DEPS:-$YARP_ROOT/.edl-deps}
if [ ! -x "$PY" ]; then PY=${EDL_PYTHON:-python3}; command -v "$PY" >/dev/null || { echo "FAIL: no Python interpreter (set EDL_PYTHON)" >&2; exit 1; }; fi
[ -f "$EDL_SOURCE/edl.py" ] || { echo "FAIL: edl.py not found at $EDL_SOURCE/edl.py (clone bkerler/edl and set EDL_SOURCE/YARP_ROOT)" >&2; exit 1; }
[ -f "$LOADER" ] || { echo "FAIL: EDL programmer not found: $LOADER (extract your stock xbl_s_devprg_ns.melf and set EDL_LOADER)" >&2; exit 1; }
PYTHONPATH="$EDL_SOURCE/edlclient"
[ -d "$DEPS" ] && PYTHONPATH="$PYTHONPATH:$DEPS"
cd "$EDL_SOURCE"
exec env PYTHONPATH="$PYTHONPATH" "$PY" edl.py --loader "$LOADER" "$@"
