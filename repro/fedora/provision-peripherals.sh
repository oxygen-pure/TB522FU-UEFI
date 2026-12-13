#!/bin/bash
# Provision the clean-room Fedora root with the device's own peripheral
# firmware.  Run as root on the device with the modem partition mounted
# read-only (e.g. mount -o ro /dev/disk/by-partlabel/modem_b /mnt/modem).
#
# WiFi (ath12k Peach) mapping is from docs/UEFI-实验8-已装Linux-Fedora.md
# §6.6; sizes/hashes below are the author-device values for a sanity check.
# The kit does NOT ship these binaries: they come from your own modem/
# vendor partitions.
set -e
MODEM=${MODEM:-/mnt/modem}
FWROOT=${FWROOT:-/usr/lib/firmware}
A=$FWROOT/ath12k/PEACH/hw2.0
Q=$FWROOT/qcom/sm8750/lenovo/tb522fu
P=$MODEM/image/peach
mkdir -p "$A" "$Q"

# --- WiFi: seven-file set -------------------------------------------------
cp "$P/amss20.bin"              "$A/amss.bin"             # 6,963,264 270e3be7
cp "$P/phy_ucode20.elf"         "$A/m3.bin"               # 290,816   abadac3b
cp "$P/bdwlan.elf"              "$A/board.bin"            # 125,420   1a6dd9f0
cp "$P/regdb.bin"               "$A/regdb.bin"            # 24,278    780b55e6
cp "$MODEM/image/tmel_peach_20.elf" "$A/tmel.bin"         # 63,780    bdd87062
cp "$P/aux_ucode20.elf"         "$A/aux_ucode.bin"        # 61,440    6bf34205
cp "$P/qdss_trace_config_v2.cfg" "$A/qdss_trace_config.bin" # 6,237   94251904
sha256sum "$A"/*

# --- ADSP (battery/charger PDR) ------------------------------------------
cp "$MODEM"/image/adsp.mdt "$MODEM"/image/adsp.b* "$Q"/
cp "$MODEM"/image/adsp_dtb.mdt "$MODEM"/image/adsp_dtb.b* "$Q"/

# --- Audio topology (binary from repro/audio, 87ab7a2b) ------------------
# Pass TPLG=<path> or pre-place it at /usr/lib/firmware/qcom/sm8750/.
if [ -n "${TPLG:-}" ]; then
  cp "$TPLG" "$FWROOT/qcom/sm8750/TB522FU-tplg.bin"
fi

# --- Bluetooth (WCN7861 / brh*) ------------------------------------------
# The bluetooth partition is on the UFS boot LUN and has no by-partlabel
# symlink on this GPT; find it with `lsblk -o NAME,SIZE,PARTLABEL` (author
# device: /dev/sde7 = bluetooth_a, 8 MiB FAT).  Mount it read-only.
B=${BT_PART:-/mnt/bt}
mkdir -p /usr/lib/firmware/qca/lenovo/tb522fu
cp "$B/image/brhbtfw20.tlv"   /usr/lib/firmware/qca/
cp "$B/image/brhbtnv20.bin"   /usr/lib/firmware/qca/lenovo/tb522fu/
cp "$B/image/brhperifw20.tlv" /usr/lib/firmware/qca/
# 2026-12-13: the driver requests qca/brhperinv20.bin (bare qca/), NOT the
# lenovo/tb522fu/ subdir.  Putting it only under the subdir leaves
# "Peripheral setup failed: -2" and no controller.
cp "$B/image/brhperinv20.bin" /usr/lib/firmware/qca/
cp "$MODEM/image/tmel_peach_20.elf" /usr/lib/firmware/qca/

# --- Services (units come from fedora-configs.tar.gz) --------------------
if [ -n "${NEW:-}" ]; then
  chroot "$NEW" /usr/bin/systemctl enable \
    mojito-wcn-pwrseq-early.service mojito-wifi-coldplug.service \
    NetworkManager bluetooth
else
  systemctl enable mojito-wcn-pwrseq-early.service mojito-wifi-coldplug.service
  systemctl enable NetworkManager bluetooth
fi

echo "provisioned; reboot required for ath12k/Bluetooth to probe with the new firmware"
