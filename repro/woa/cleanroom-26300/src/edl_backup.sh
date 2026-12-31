#!/usr/bin/env bash
# Back up the current 4Kn GPT sectors and 1 GiB ESP before a cleanroom flash.
# Usage:
#   YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_backup.sh
#   BACKUP_PERSIST=1 YARP_ROOT=... WORK=... edl_backup.sh  # also save persist (32 MiB)
#   BACKUP_ESP=0 ...                                       # pure-stock 076 has no sunuefi_esp
# The device must be in EDL 9008 before running or within 30 minutes.
set -euo pipefail
YARP_ROOT=${YARP_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd)}
WORK=${WORK:?set WORK to the cleanroom work directory}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd -- "$HERE/../../../.." && pwd)
EDL=${EDL:-$REPO/tools/edl.sh}
BK=$WORK/backup
mkdir -p "$BK"
LOG=$BK/backup.log
: > "$LOG"
echo "[0] waiting for EDL 05c6:9008 (up to 30 min)..." | tee -a "$LOG"
FOUND=0
for i in $(seq 1 900); do
  if lsusb | grep -q '05c6:9008'; then FOUND=1; echo "EDL detected at $(date +%H:%M:%S)" | tee -a "$LOG"; break; fi
  sleep 2
done
[ "$FOUND" = 1 ] || { echo NO_EDL_TIMEOUT | tee -a "$LOG"; exit 1; }
for spec in "1 1 p_hdr.bin" "2 1 p_ent.bin"; do
  set -- $spec
  timeout 120 "$EDL" rs "$1" "$2" "$BK/$3" --lun=0 > "$BK/read_$3.log" 2>&1 || { echo "FAIL read $3" | tee -a "$LOG"; exit 1; }
  echo "read $3 $(stat -c%s "$BK/$3") B" | tee -a "$LOG"
done
# Stock 076 backup GPT keeps its entry array at NUM_DISK_SECTORS-5 (4 reserved
# sectors), while earlier custom layouts used last-1. Resolve both from headers.
BAK_HDR=$(python3 -c 'import struct,sys; d=open(sys.argv[1],"rb").read(); print(struct.unpack_from("<Q",d,32)[0])' "$BK/p_hdr.bin")
timeout 120 "$EDL" rs "$BAK_HDR" 1 "$BK/b_hdr.bin" --lun=0 > "$BK/read_b_hdr.bin.log" 2>&1 || { echo "FAIL read b_hdr" | tee -a "$LOG"; exit 1; }
read BAK_ENT BAK_ENT_SEC < <(python3 -c 'import struct,sys; d=open(sys.argv[1],"rb").read(); n,e=struct.unpack_from("<II",d,80); print(struct.unpack_from("<Q",d,72)[0], max(1,(n*e+4095)//4096))' "$BK/b_hdr.bin")
timeout 120 "$EDL" rs "$BAK_ENT" "$BAK_ENT_SEC" "$BK/b_ent_raw.bin" --lun=0 > "$BK/read_b_ent.bin.log" 2>&1 || { echo "FAIL read b_ent" | tee -a "$LOG"; exit 1; }
python3 - "$BK" <<'PYE'
import os, struct, sys
bk = sys.argv[1]
hdr = open(os.path.join(bk, 'b_hdr.bin'), 'rb').read()
n, e = struct.unpack_from('<II', hdr, 80)
raw = open(os.path.join(bk, 'b_ent_raw.bin'), 'rb').read()
open(os.path.join(bk, 'b_ent.bin'), 'wb').write(raw[:n * e])
PYE
echo "read b_hdr $(stat -c%s "$BK/b_hdr.bin") B; b_ent $(stat -c%s "$BK/b_ent.bin") B (header@$BAK_HDR entries@$BAK_ENT)" | tee -a "$LOG"
if [ "${BACKUP_ESP:-1}" = 1 ]; then
  echo "[1] reading current ESP (1 GiB, can take a minute)..." | tee -a "$LOG"
  rm -f "$BK/esp_current.img"
  timeout 300 "$EDL" r sunuefi_esp "$BK/esp_current.img" --lun=0 > "$BK/read_esp.log" 2>&1 || { echo "FAIL read esp" | tee -a "$LOG"; exit 1; }
  ls -l "$BK/esp_current.img" | tee -a "$LOG"
else
  echo "[1] BACKUP_ESP=0: skipping ESP read (pure-stock layout; use ESP_FRESH=1 later)" | tee -a "$LOG"
fi
if [ "${BACKUP_PERSIST:-0}" = 1 ]; then
  echo "[2] reading current persist (32 MiB)..." | tee -a "$LOG"
  rm -f "$BK/persist_current.img"
  timeout 120 "$EDL" r persist "$BK/persist_current.img" --lun=0 > "$BK/read_persist.log" 2>&1 || { echo "FAIL read persist" | tee -a "$LOG"; exit 1; }
  ls -l "$BK/persist_current.img" | tee -a "$LOG"
  files=("$BK"/p_hdr.bin "$BK"/p_ent.bin "$BK"/b_ent.bin "$BK"/b_hdr.bin "$BK"/persist_current.img)
  [ -f "$BK/esp_current.img" ] && files+=("$BK"/esp_current.img)
  sha256sum "${files[@]}" | tee -a "$LOG"
else
  files=("$BK"/p_hdr.bin "$BK"/p_ent.bin "$BK"/b_ent.bin "$BK"/b_hdr.bin)
  [ -f "$BK/esp_current.img" ] && files+=("$BK"/esp_current.img)
  sha256sum "${files[@]}" | tee -a "$LOG"
fi
echo BACKUP_OK | tee -a "$LOG"
