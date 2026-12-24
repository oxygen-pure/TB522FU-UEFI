#!/usr/bin/env bash
# Flash the cleanroom GPT + helper ESP + 9 GiB win_install partition via EDL.
#
# Prerequisites:
#   - $WORK/backup/{p_hdr,p_ent,b_ent,b_hdr}.bin from edl_backup.sh
#   - $WORK/esp_install_26300_v2.img (helper ESP, 1 GiB)
#   - $WORK/win_install_9g.img (9 GiB NTFS with /install.wim)
#   - device already in EDL 05c6:9008 (use a background watcher to enter)
#
# Usage:
#   YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_flash_cleanroom.sh
# Optional acpi221 combined BOOT flash first (backup + readback verified):
#   FLASH_BOOT_A=1 BOOT_IMG=/path/to/wrapped_boot_dual2_acpi221_target1.img \
#     YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_flash_cleanroom.sh
set -euo pipefail
YARP_ROOT=${YARP_ROOT:?set YARP_ROOT to the workspace containing tools/edl.sh}
WORK=${WORK:?set WORK to the cleanroom work directory}
EDL=${EDL:-$YARP_ROOT/tools/edl.sh}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
BK=$WORK/backup
LOG=$WORK/flash.log
: > "$LOG"
log(){ echo "$(date +%H:%M:%S) $*" | tee -a "$LOG"; }
lsusb | grep -q '05c6:9008' || { log "ERROR: device not in EDL 9008"; exit 1; }

if [ "${FLASH_BOOT_A:-0}" = 1 ]; then
  [ -n "${BOOT_IMG:-}" ] || { log "ERROR: FLASH_BOOT_A=1 needs BOOT_IMG"; exit 1; }
  [ -f "$BOOT_IMG" ] || { log "ERROR: BOOT_IMG missing: $BOOT_IMG"; exit 1; }
  [ "$(stat -c%s "$BOOT_IMG")" = 100663296 ] || { log "ERROR: BOOT_IMG must be 100663296 B"; exit 1; }
  if [ ! -f "$BK/boot_a_before.img" ]; then
    log "[0] backing up current boot_a (LUN4)"
    timeout 180 "$EDL" r boot_a "$BK/boot_a_before.img" --lun=4 > "$WORK/read_boot_a.log" 2>&1 || { log "ERROR: boot_a backup failed"; exit 1; }
    ls -l "$BK/boot_a_before.img" | tee -a "$LOG"
    sha256sum "$BK/boot_a_before.img" | tee -a "$LOG"
  fi
  BOOT_SHA=$(sha256sum "$BOOT_IMG" | awk '{print $1}')
  log "[0] writing boot_a (LUN4): $BOOT_SHA"
  BOOT_OK=0
  for i in 1 2 3; do
    timeout 180 "$EDL" w boot_a "$BOOT_IMG" --lun=4 > "$WORK/boot_a_write_$i.log" 2>&1 || true
    if grep -q 'Wrote ' "$WORK/boot_a_write_$i.log"; then BOOT_OK=1; log BOOT_A_WRITE_OK; break; fi
    log BOOT_A_WRITE_FAIL; sleep 2
  done
  [ "$BOOT_OK" = 1 ] || { log "ERROR: boot_a write failed"; exit 1; }
  rm -f "$WORK/boot_a_verify.img"
  timeout 180 "$EDL" r boot_a "$WORK/boot_a_verify.img" --lun=4 > "$WORK/boot_a_verify.log" 2>&1 || true
  if [ -f "$WORK/boot_a_verify.img" ] && [ "$(sha256sum "$WORK/boot_a_verify.img" | awk '{print $1}')" = "$BOOT_SHA" ]; then
    log BOOT_A_VERIFY_OK
  else
    log "ERROR: boot_a verify mismatch"; exit 1
  fi
fi

log "[1] generating new GPT from current backup"
python3 "$HERE/gpt_resize_win.py" --p-hdr "$BK/p_hdr.bin" --p-ent "$BK/p_ent.bin" \
  --b-ent "$BK/b_ent.bin" --b-hdr "$BK/b_hdr.bin" --outdir "$WORK/gpt_new" | tee -a "$LOG"
edl_ws(){ local start="$1" file="$2" name="$3" ok=0; for i in 1 2 3 4 5; do
  timeout 300 "$EDL" ws "$start" "$file" --lun=0 > "$WORK/ws_${name}_$i.log" 2>&1 || true
  if grep -q 'Wrote ' "$WORK/ws_${name}_$i.log"; then ok=1; log "WS_OK $name attempt $i"; break; fi
  log "WS_FAIL $name attempt $i"; sleep 2; done; [ "$ok" = 1 ]; }

log "[2] writing GPT entries/headers"
edl_ws 2 "$WORK/gpt_new/p_ent.bin" pent
edl_ws 1 "$WORK/gpt_new/p_hdr.bin" phdr
edl_ws 123871230 "$WORK/gpt_new/b_ent.bin" bent
edl_ws 123871231 "$WORK/gpt_new/b_hdr.bin" bhdr
timeout 120 "$EDL" printgpt > "$WORK/printgpt_new.log" 2>&1 || true
grep -q 'win_install' "$WORK/printgpt_new.log" && log GPT_PRINT_OK || { log GPT_PRINT_MISSING; exit 1; }

log "[3] writing ESP image"
ESP=${ESP_IMG:-$WORK/esp_install_26300_v2.img}
ESP_SHA=$(sha256sum "$ESP" | awk '{print $1}')
ESP_OK=0
for i in 1 2 3 4 5; do
  timeout 300 "$EDL" w sunuefi_esp "$ESP" --lun=0 > "$WORK/esp_write_$i.log" 2>&1 || true
  if grep -q 'Wrote ' "$WORK/esp_write_$i.log"; then ESP_OK=1; log "ESP_WRITE_OK attempt $i"; break; fi
  log "ESP_WRITE_FAIL attempt $i"; sleep 3
done
[ "$ESP_OK" = 1 ] || { log ESP_WRITE_FAILED; exit 1; }
rm -f "$WORK/esp_verify.img"
timeout 300 "$EDL" r sunuefi_esp "$WORK/esp_verify.img" --lun=0 > "$WORK/esp_verify.log" 2>&1 || true
if [ -f "$WORK/esp_verify.img" ] && [ "$(sha256sum "$WORK/esp_verify.img" | awk '{print $1}')" = "$ESP_SHA" ]; then log ESP_VERIFY_OK; else log ESP_VERIFY_MISMATCH; exit 1; fi

log "[4] writing win_install 9 GiB image"
WIN=$WORK/win_install_9g.img
WIN_SHA=$(sha256sum "$WIN" | awk '{print $1}')
WIN_OK=0
for i in 1 2 3; do
  timeout 1800 "$EDL" ws 102393856 "$WIN" --lun=0 > "$WORK/win_write_$i.log" 2>&1 || true
  if grep -q 'Wrote ' "$WORK/win_write_$i.log"; then WIN_OK=1; log "WIN_WRITE_OK attempt $i"; break; fi
  log "WIN_WRITE_FAIL attempt $i"; sleep 3
done
[ "$WIN_OK" = 1 ] || { log WIN_WRITE_FAILED; exit 1; }
rm -f "$WORK/win_verify_head.bin"
timeout 120 "$EDL" rs 102393856 1 "$WORK/win_verify_head.bin" --lun=0 > "$WORK/win_verify.log" 2>&1 || true
head -c 4096 "$WIN" > "$WORK/win_expect_head.bin"
if cmp -s "$WORK/win_verify_head.bin" "$WORK/win_expect_head.bin"; then log WIN_HEAD_OK; else log WIN_HEAD_MISMATCH; exit 1; fi
log "hashes: esp=$ESP_SHA win=$WIN_SHA"
log "[5] reset"
timeout 60 "$EDL" reset > "$WORK/reset.log" 2>&1 || true
log RESET_DONE
