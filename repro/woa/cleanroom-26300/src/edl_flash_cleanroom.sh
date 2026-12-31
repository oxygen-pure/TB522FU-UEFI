#!/usr/bin/env bash
# Flash the cleanroom GPT + helper ESP + 9 GiB win_install partition via EDL.
#
# Prerequisites:
#   - $WORK/backup/{p_hdr,p_ent,b_ent,b_hdr}.bin from edl_backup.sh
#   - $WORK/esp_install_26300_v2.img (helper ESP, 1 GiB)
#   - $WORK/win_install_9g.img (9 GiB NTFS with /install.wim)
#   - device already in EDL 05c6:9008 (use a background watcher to enter)
#
# Usage (destructive: requires explicit CONFIRM_FLASH=1; preflight validates all
# inputs before the first write; stale boot_a backups are rotated automatically):
#   CONFIRM_FLASH=1 YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_flash_cleanroom.sh
# Optional 9008 combined BOOT flash first (backup + readback verified):
#   CONFIRM_FLASH=1 FLASH_BOOT_A=1 BOOT_IMG=/path/to/wrapped_boot_dual2_acpi221_target1.img \
#     YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_flash_cleanroom.sh
# Optional Fedora Cloud root slice write to the generated sunuefi_root start:
#   CONFIRM_FLASH=1 FEDORA_IMG=/path/to/fedora45-lxroot.img \
#     YARP_ROOT=/path/to/YARP WORK=/path/to/cleanroom-work edl_flash_cleanroom.sh
# Layout plans (gpt_resize_win.py --plan, default a):
#   a = A 方案三系统: 128 GiB userdata / 24 GiB Fedora root / ~285 GiB Windows
#   b = B 方案纯 WOA: from the pure stock 076 GPT, keep platform partitions
#       1..15, clear stock slot 16 and build contiguous slots 16..19:
#       16 sunuefi_esp (1 GiB), 17 win_install (9 GiB), 18 MSR (16 MiB),
#       19 Windows (~437 GiB); slots 20..num_entries cleared. Contiguous
#       slots are required for Windows boot volume numbering (holes cause 0x7B).
# Optional overrides:
#   ESP_IMG=/path/to/esp.img        helper ESP image (default $WORK/esp_install_26300_v2.img)
#   PERSIST_IMG=/path/to/persist.img write + verify persist (e.g. cleaned B persist)
#   REUSE_BOOT_BACKUP=1 reuse an existing boot_a_before.img (default: rotate old one)
# All starts come from layout.json; backup GPT entry/header LBAs are read from b_hdr.
set -euo pipefail
YARP_ROOT=${YARP_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd)}
WORK=${WORK:?set WORK to the cleanroom work directory}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd -- "$HERE/../../../.." && pwd)
EDL=${EDL:-$REPO/tools/edl.sh}
BK=$WORK/backup
LOG=$WORK/flash.log
: > "$LOG"
log(){ echo "$(date +%H:%M:%S) $*" | tee -a "$LOG"; }
lsusb | grep -q '05c6:9008' || { log "ERROR: device not in EDL 9008"; exit 1; }

[ "${CONFIRM_FLASH:-0}" = 1 ] || { log "ERROR: destructive flash refused; re-run with CONFIRM_FLASH=1 after verifying backups"; exit 1; }
for f in "$BK/p_hdr.bin" "$BK/p_ent.bin" "$BK/b_hdr.bin" "$BK/b_ent.bin"; do
  [ -s "$f" ] || { log "ERROR: missing/empty GPT backup: $f"; exit 1; }
done
[ "${FLASH_BOOT_A:-0}" = 1 ] && {
  [ -n "${BOOT_IMG:-}" ] && [ -f "$BOOT_IMG" ] || { log "ERROR: FLASH_BOOT_A=1 needs existing BOOT_IMG"; exit 1; }
  [ "$(stat -c%s "$BOOT_IMG")" = 100663296 ] || { log "ERROR: BOOT_IMG must be 100663296 B"; exit 1; }
}
ESP=${ESP_IMG:-$WORK/esp_install_26300_v2.img}
WIN=$WORK/win_install_9g.img
[ -s "$ESP" ] || { log "ERROR: missing helper ESP image: $ESP"; exit 1; }
[ "$(stat -c%s "$ESP")" = 1073741824 ] || { log "ERROR: ESP image must be 1 GiB: $ESP"; exit 1; }
[ -s "$WIN" ] || { log "ERROR: missing win_install image: $WIN"; exit 1; }
[ "$(stat -c%s "$WIN")" = 9663676416 ] || { log "ERROR: win_install image must be exactly 9 GiB: $WIN"; exit 1; }
if [ -n "${PERSIST_IMG:-}" ]; then
  [ -s "$PERSIST_IMG" ] || { log "ERROR: missing PERSIST_IMG: $PERSIST_IMG"; exit 1; }
fi
if [ -n "${FEDORA_IMG:-}" ]; then
  [ "${LAYOUT_PLAN:-a}" = a ] || { log "ERROR: FEDORA_IMG only valid with LAYOUT_PLAN=a"; exit 1; }
  [ -s "$FEDORA_IMG" ] || { log "ERROR: missing FEDORA_IMG: $FEDORA_IMG"; exit 1; }
fi
log "PREFLIGHT_OK plan=${LAYOUT_PLAN:-a} boot_a=${FLASH_BOOT_A:-0}"
log "[1] generating new GPT from current backup (plan ${LAYOUT_PLAN:-a})"
python3 "$HERE/gpt_resize_win.py" --plan "${LAYOUT_PLAN:-a}" \
  --p-hdr "$BK/p_hdr.bin" --p-ent "$BK/p_ent.bin" \
  --b-ent "$BK/b_ent.bin" --b-hdr "$BK/b_hdr.bin" --outdir "$WORK/gpt_new" | tee -a "$LOG"
LAYOUT=$WORK/gpt_new/layout.json
[ -f "$LAYOUT" ] || { log "ERROR: missing layout.json"; exit 1; }
layout_field(){ python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d.get(sys.argv[2],{}).get(sys.argv[3],""))' "$LAYOUT" "$1" "$2"; }
WIN_START=$(layout_field win_install start)
case "$WIN_START" in ''|*[!0-9]*) log "ERROR: bad win_install start"; exit 1;; esac
if [ "${LAYOUT_PLAN:-a}" = b ] && [ -n "${FEDORA_IMG:-}" ]; then
  log "ERROR: plan B has no sunuefi_root for FEDORA_IMG"; exit 1
fi
if [ -n "${FEDORA_IMG:-}" ]; then
  ROOT_START=$(layout_field sunuefi_root start)
  ROOT_SECTORS=$(layout_field sunuefi_root sectors)
  case "$ROOT_START$ROOT_SECTORS" in ''|*[!0-9]*) log "ERROR: bad root layout values"; exit 1;; esac
  log "layout: root_start=$ROOT_START root_sectors=$ROOT_SECTORS win_install_start=$WIN_START"
else
  log "layout: win_install_start=$WIN_START (no Fedora root write)"
fi
if [ "${FLASH_BOOT_A:-0}" = 1 ]; then
  [ -n "${BOOT_IMG:-}" ] || { log "ERROR: FLASH_BOOT_A=1 needs BOOT_IMG"; exit 1; }
  [ -f "$BOOT_IMG" ] || { log "ERROR: BOOT_IMG missing: $BOOT_IMG"; exit 1; }
  BOOT_IMG=$(realpath "$BOOT_IMG")
  [ "$(stat -c%s "$BOOT_IMG")" = 100663296 ] || { log "ERROR: BOOT_IMG must be 100663296 B"; exit 1; }
  if [ -f "$BK/boot_a_before.img" ] && [ "${REUSE_BOOT_BACKUP:-0}" != 1 ]; then
    OLD="$BK/boot_a_before.$(date +%Y%m%d-%H%M%S).img"
    mv -f "$BK/boot_a_before.img" "$OLD"
    log "[0] rotated stale boot_a backup to $OLD (set REUSE_BOOT_BACKUP=1 to reuse)"
  fi
  if [ ! -f "$BK/boot_a_before.img" ]; then
    log "[0] backing up current boot_a (LUN4)"
    timeout 180 "$EDL" r boot_a "$BK/boot_a_before.img" --lun=4 > "$WORK/read_boot_a.log" 2>&1 || { log "ERROR: boot_a backup failed"; exit 1; }
    [ "$(stat -c%s "$BK/boot_a_before.img")" = 100663296 ] || { log "ERROR: boot_a backup wrong size"; exit 1; }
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

edl_ws(){ local start="$1" file="$2" name="$3" ok=0; for i in 1 2 3 4 5; do
  timeout 300 "$EDL" ws "$start" "$file" --lun=0 > "$WORK/ws_${name}_$i.log" 2>&1 || true
  if grep -q 'Wrote ' "$WORK/ws_${name}_$i.log"; then ok=1; log "WS_OK $name attempt $i"; break; fi
  log "WS_FAIL $name attempt $i"; sleep 2; done; [ "$ok" = 1 ]; }

log "[2] writing GPT entries/headers"
BENT_LBA=$(python3 -c 'import struct,sys; d=open(sys.argv[1],"rb").read(); print(struct.unpack_from("<Q", d, 72)[0])' "$WORK/gpt_new/b_hdr.bin")
BHDR_LBA=$(python3 -c 'import struct,sys; d=open(sys.argv[1],"rb").read(); print(struct.unpack_from("<Q", d, 24)[0])' "$WORK/gpt_new/b_hdr.bin")
case "${BENT_LBA}${BHDR_LBA}" in ''|*[!0-9]*) log "ERROR: bad backup GPT geometry"; exit 1;; esac
log "GPT backup geometry: entries@${BENT_LBA} header@${BHDR_LBA}"
edl_ws 2 "$WORK/gpt_new/p_ent.bin" pent
edl_ws 1 "$WORK/gpt_new/p_hdr.bin" phdr
edl_ws "$BENT_LBA" "$WORK/gpt_new/b_ent.bin" bent
edl_ws "$BHDR_LBA" "$WORK/gpt_new/b_hdr.bin" bhdr
timeout 120 "$EDL" printgpt > "$WORK/printgpt_new.log" 2>&1 || true
grep -q 'win_install' "$WORK/printgpt_new.log" && log GPT_PRINT_OK || { log GPT_PRINT_MISSING; exit 1; }

if [ -n "${PERSIST_IMG:-}" ]; then
  [ -f "$PERSIST_IMG" ] || { log "ERROR: missing PERSIST_IMG: $PERSIST_IMG"; exit 1; }
  PERSIST_IMG=$(realpath "$PERSIST_IMG")
  PERSIST_SHA=$(sha256sum "$PERSIST_IMG" | awk '{print $1}')
  log "[2a] writing persist image ($(stat -c%s "$PERSIST_IMG") B): $PERSIST_SHA"
  PERSIST_OK=0
  for i in 1 2 3; do
    timeout 300 "$EDL" w persist "$PERSIST_IMG" --lun=0 > "$WORK/persist_write_$i.log" 2>&1 || true
    if grep -q 'Wrote ' "$WORK/persist_write_$i.log"; then PERSIST_OK=1; log "PERSIST_WRITE_OK attempt $i"; break; fi
    log "PERSIST_WRITE_FAIL attempt $i"; sleep 2
  done
  [ "$PERSIST_OK" = 1 ] || { log PERSIST_WRITE_FAILED; exit 1; }
  rm -f "$WORK/persist_verify.img"
  timeout 300 "$EDL" r persist "$WORK/persist_verify.img" --lun=0 > "$WORK/persist_verify.log" 2>&1 || true
  if [ -f "$WORK/persist_verify.img" ] && [ "$(sha256sum "$WORK/persist_verify.img" | awk '{print $1}')" = "$PERSIST_SHA" ]; then log PERSIST_VERIFY_OK; else log PERSIST_VERIFY_MISMATCH; exit 1; fi
fi

if [ -n "${FEDORA_IMG:-}" ]; then
  [ -f "$FEDORA_IMG" ] || { log "ERROR: missing FEDORA_IMG: $FEDORA_IMG"; exit 1; }
  FEDORA_IMG=$(realpath "$FEDORA_IMG")
  FEDORA_BYTES=$(stat -c%s "$FEDORA_IMG")
  [ "$FEDORA_BYTES" -le $((ROOT_SECTORS * 4096)) ] || { log "ERROR: FEDORA_IMG larger than sunuefi_root"; exit 1; }
  FEDORA_SHA=$(sha256sum "$FEDORA_IMG" | awk '{print $1}')
  log "[2b] writing Fedora root image to sunuefi_root LBA $ROOT_START: $FEDORA_SHA"
  FEDORA_OK=0
  for i in 1 2 3; do
    timeout 900 "$EDL" ws "$ROOT_START" "$FEDORA_IMG" --lun=0 > "$WORK/fedora_write_$i.log" 2>&1 || true
    if grep -q 'Wrote ' "$WORK/fedora_write_$i.log"; then FEDORA_OK=1; log "FEDORA_WRITE_OK attempt $i"; break; fi
    log "FEDORA_WRITE_FAIL attempt $i"; sleep 3
  done
  [ "$FEDORA_OK" = 1 ] || { log FEDORA_WRITE_FAILED; exit 1; }
  rm -f "$WORK/fedora_sb_verify.bin"
  timeout 120 "$EDL" rs $((ROOT_START + 16)) 1 "$WORK/fedora_sb_verify.bin" --lun=0 > "$WORK/fedora_verify.log" 2>&1 || true
  dd if="$FEDORA_IMG" bs=4096 skip=16 count=1 of="$WORK/fedora_sb_expect.bin" status=none
  if [ -f "$WORK/fedora_sb_verify.bin" ] && cmp -s "$WORK/fedora_sb_verify.bin" "$WORK/fedora_sb_expect.bin"; then
    log FEDORA_SB_VERIFY_OK
  else
    log FEDORA_SB_VERIFY_FAIL; exit 1
  fi
fi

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
  timeout 1800 "$EDL" ws "$WIN_START" "$WIN" --lun=0 > "$WORK/win_write_$i.log" 2>&1 || true
  if grep -q 'Wrote ' "$WORK/win_write_$i.log"; then WIN_OK=1; log "WIN_WRITE_OK attempt $i"; break; fi
  log "WIN_WRITE_FAIL attempt $i"; sleep 3
done
[ "$WIN_OK" = 1 ] || { log WIN_WRITE_FAILED; exit 1; }
rm -f "$WORK/win_verify_head.bin"
timeout 120 "$EDL" rs "$WIN_START" 1 "$WORK/win_verify_head.bin" --lun=0 > "$WORK/win_verify.log" 2>&1 || true
head -c 4096 "$WIN" > "$WORK/win_expect_head.bin"
if cmp -s "$WORK/win_verify_head.bin" "$WORK/win_expect_head.bin"; then log WIN_HEAD_OK; else log WIN_HEAD_MISMATCH; exit 1; fi
log "hashes: esp=$ESP_SHA win=$WIN_SHA"
log "[4b] resetting LUN4 A/B slot metadata (boot_a successful, max retries)"
python3 "$HERE/fix_boot_slot.py" "$EDL" "$WORK/slotfix" --slot a | tee -a "$LOG"

log "[5] reset"
timeout 60 "$EDL" reset > "$WORK/reset.log" 2>&1 || true
log RESET_DONE
