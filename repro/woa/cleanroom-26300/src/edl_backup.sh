#!/usr/bin/env bash
# Back up the current 4Kn GPT sectors and 1 GiB ESP before a cleanroom flash.
# Usage:
#   YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_backup.sh
# The device must be in EDL 9008 before running or within 30 minutes.
set -euo pipefail
YARP_ROOT=${YARP_ROOT:?set YARP_ROOT to the workspace containing tools/edl.sh}
WORK=${WORK:?set WORK to the cleanroom work directory}
EDL=${EDL:-$YARP_ROOT/tools/edl.sh}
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
for spec in "1 1 p_hdr.bin" "2 1 p_ent.bin" "123871230 2 b_both.bin"; do
  set -- $spec
  timeout 120 "$EDL" rs "$1" "$2" "$BK/$3" --lun=0 > "$BK/read_$3.log" 2>&1 || { echo "FAIL read $3" | tee -a "$LOG"; exit 1; }
  echo "read $3 $(stat -c%s "$BK/$3") B" | tee -a "$LOG"
done
python3 - <<PY
p='$BK/b_both.bin'
d=open(p,'rb').read(); assert len(d)==8192, len(d)
open(p.replace('b_both','b_ent'),'wb').write(d[:4096])
open(p.replace('b_both','b_hdr'),'wb').write(d[4096:])
PY
echo "[1] reading current ESP (1 GiB, can take a minute)..." | tee -a "$LOG"
rm -f "$BK/esp_current.img"
timeout 300 "$EDL" r sunuefi_esp "$BK/esp_current.img" --lun=0 > "$BK/read_esp.log" 2>&1 || { echo "FAIL read esp" | tee -a "$LOG"; exit 1; }
ls -l "$BK/esp_current.img" | tee -a "$LOG"
sha256sum "$BK"/p_hdr.bin "$BK"/p_ent.bin "$BK"/b_ent.bin "$BK"/b_hdr.bin "$BK"/esp_current.img | tee -a "$LOG"
echo BACKUP_OK | tee -a "$LOG"
