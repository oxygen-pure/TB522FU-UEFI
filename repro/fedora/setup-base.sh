#!/bin/bash
# Phase 3a (post-shrink clean room): turn the official Fedora Cloud base
# into the project root IN PLACE.
#
# Starting point: Fedora Cloud Base aarch64 written to sunuefi_root
# (/dev/sda17, 128G), booted through the UEFI/UKI/initramfs chain, root
# serial console available (initramfs injects serial-getty autologin).
# Run as root ON THE DEVICE: bash setup-base.sh
#
# Host side: HTTP server on 10.42.0.215:8001 serving this bundle, user-level
# CONNECT proxy on 10.42.0.215:8899 (tools/mojito_usb_proxy.py).
set -ex
export https_proxy=http://10.42.0.215:8899 http_proxy=$https_proxy
S=/var/tmp/serve
btrfs filesystem resize max / || true
df -h /
curl -o /var/tmp/serve.tar.gz http://10.42.0.215:8001/serve.tar.gz || exit 1
mkdir -p $S && tar xzf /var/tmp/serve.tar.gz -C $S
cp /etc/dnf/dnf.conf /tmp/dnf-clean.conf
sed -i '/^proxy=/d' /tmp/dnf-clean.conf
# dnf5 does not reliably apply http_proxy to plain-http repos (the openh264
# repo is http, and the device has no DNS); force the proxy for everything.
if dnf --config=/tmp/dnf-clean.conf --releasever=45 --use-host-config \
  --repo=fedora,updates,fedora-cisco-openh264 \
  --setopt=proxy="$https_proxy" \
  --setopt=install_weak_deps=False -y \
  install --skip-unavailable $(cat $S/packages.txt); then
  echo DNF_EXIT=0
else
  echo DNF_EXIT=$?
  exit 1
fi
NEW=/ SRC=$S bash $S/finish-root-on-device.sh
FW=/usr/lib/firmware bash $S/extract-vendor-fw.sh
mkdir -p /mnt/modem /mnt/bt
mountpoint -q /mnt/modem || mount -o ro /dev/disk/by-partlabel/modem_b /mnt/modem
BTDEV=/dev/$(lsblk -lno NAME,PARTLABEL | awk '$2=="bluetooth_a"{print $1; exit}')
mountpoint -q /mnt/bt || mount -o ro "$BTDEV" /mnt/bt
FWROOT=/usr/lib/firmware NEW=/ MODEM=/mnt/modem BT_PART=/mnt/bt \
  TPLG=$S/TB522FU-tplg.bin bash $S/provision-peripherals.sh
DEST=/usr/share/qcom/sm8750/Lenovo/TB522FU bash $S/extract-sensor-files.sh
mkdir -p /etc/modprobe.d
# Use YOUR OWN device's Bluetooth address (the vendor firmware writes it once).
# Pass it as BT_ADDR=... or put it in $S/bt_addr; never commit a real address.
BT_ADDR=${BT_ADDR:-$(cat "$S/bt_addr" 2>/dev/null)}
if [ -n "$BT_ADDR" ]; then
  printf 'options hci_uart qca_bdaddr=%s\n' "$BT_ADDR" > /etc/modprobe.d/qca-bdaddr.conf
  chmod 600 /etc/modprobe.d/qca-bdaddr.conf
else
  echo "BT_ADDR not set; skipping qca_bdaddr (Bluetooth will use the default address)"
fi
# The sensor/camera build scripts read their sources from /var/tmp.
cp $S/libssc.tar.gz $S/hexagonrpc.tar.gz $S/iio-sensor-proxy-ssc-claim.patch /var/tmp/
cp $S/libcamera-0.7.2.tar.gz $S/libcamera-ov02b10-helper.patch \
   $S/libcamera-software-isp-max-size.patch /var/tmp/
SRC=$S bash $S/build-sensors-on-device.sh
bash $S/build-camera-on-device.sh
echo SETUP_DONE
