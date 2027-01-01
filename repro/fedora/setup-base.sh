#!/bin/bash
# Phase 3a (post-shrink clean room): turn the official Fedora Cloud base
# into the project root IN PLACE.
#
# Starting point: Fedora Cloud Base aarch64 written to sunuefi_root
# (/dev/sda17, A-plan 24 GiB since 2026-12-24; 48/128G historical), booted
# through the UEFI/UKI/initramfs chain, root
# serial console available (initramfs injects serial-getty autologin).
# Run as root ON THE DEVICE: bash setup-base.sh
#
# Host side: HTTP server on <HOST_NCM_IP>:8001 serving this bundle and a
# user-level HTTP CONNECT proxy on <HOST_NCM_IP>:8899
# (tools/mojito_usb_proxy.py). Set HOST_NCM to your host USB-NCM address.
set -ex
HOST_NCM=${HOST_NCM:?set HOST_NCM to your host USB-NCM IP}
export https_proxy=http://$HOST_NCM:8899 http_proxy=$https_proxy
S=/var/tmp/serve
btrfs filesystem resize max / || true
df -h /
curl -o /var/tmp/serve.tar.gz http://$HOST_NCM:8001/serve.tar.gz || exit 1
mkdir -p $S && tar xzf /var/tmp/serve.tar.gz -C $S
cp /etc/dnf/dnf.conf /tmp/dnf-clean.conf
sed -i '/^proxy=/d' /tmp/dnf-clean.conf
# The Cloud base has no usable clock (no RTC; it boots on the image build
# date).  Fedora 45's release key only becomes valid on 2026-10-16, so with
# the stale date rpm rejects every package ("signature is not live, not
# live until ...").  Take the time from the host's HTTP Date header.
HOST_DATE=$(curl -sI http://$HOST_NCM:8001/ | sed -n 's/^Date: //p' | tr -d '\r')
if [ -n "$HOST_DATE" ]; then
  date -s "$HOST_DATE" >/dev/null 2>&1 || true
  echo "clock set from host: $(date)"
fi
# dnf5 does not reliably apply http_proxy to plain-http repos (the openh264
# repo is http, and the device has no DNS); force the proxy for everything.
# The openh264 mirror (codecs/ciscobinary) is often unreachable through the
# NCM relay, so fall back to the Fedora repos only; those two packages are
# skipped by --skip-unavailable and can be installed later.
DNF_COMMON="--config=/tmp/dnf-clean.conf --releasever=45 --use-host-config
  --setopt=proxy=$https_proxy --setopt=install_weak_deps=False -y
  install --skip-unavailable $(cat $S/packages.txt)"
if dnf $DNF_COMMON --repo=fedora,updates,fedora-cisco-openh264; then
  echo DNF_EXIT=0
elif dnf $DNF_COMMON --repo=fedora,updates; then
  echo "DNF_EXIT=0 (openh264 repo skipped)"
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
