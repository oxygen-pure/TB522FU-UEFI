#!/bin/bash
# Extract GPU zap / audio ACF / touch / video firmware from the device's own
# vendor partition (inside super).  Run as root on the device.
#   lpunpack needs ~2.3 GB in $OUT; the vendor image is only read.
set -e
SUPER=${SUPER:-/dev/disk/by-partlabel/super}
OUT=${OUT:-/var/tmp/vendor_fw}
FW=${FW:-/usr/lib/firmware}
[ "$(id -u)" -eq 0 ] || { echo "run as root" >&2; exit 1; }
mkdir -p "$OUT" "$FW/qcom/sm8750/lenovo/tb522fu" "$FW/qcom/vpu"
lpunpack -p vendor_a "$SUPER" "$OUT"
IMG=$OUT/vendor_a.img
mkdir -p /mnt/vendor
mount -o ro,loop "$IMG" /mnt/vendor
ls -l /mnt/vendor/firmware/ | head -20
cp /mnt/vendor/firmware/gen80000_zap.mbn "$FW/qcom/sm8750/lenovo/tb522fu/"
cp /mnt/vendor/firmware/aw882xx_acf.bin "$FW/qcom/sm8750/lenovo/tb522fu/aw88461_acf.bin"
cp /mnt/vendor/firmware/novatek_ts_38_new_fw.bin "$FW/"
cp /mnt/vendor/firmware/vpu35_4v.mbn "$FW/qcom/vpu/vpu35_p4.mbn"
umount /mnt/vendor
sha256sum "$FW/qcom/sm8750/lenovo/tb522fu/gen80000_zap.mbn" \
          "$FW/qcom/sm8750/lenovo/tb522fu/aw88461_acf.bin" \
          "$FW/novatek_ts_38_new_fw.bin" \
          "$FW/qcom/vpu/vpu35_p4.mbn"
echo VENDOR_FW_DONE
