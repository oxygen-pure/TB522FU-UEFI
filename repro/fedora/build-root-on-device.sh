#!/bin/bash
# Phase 3a: build the Fedora 45 root on the device from packages.txt,
# over the USB-NCM link.  Run as root on the device.
#
#   PROXY=http://<HOST_NCM_IP>:8899 NEW=/mnt/top/root-new PKGS=/root/packages.txt \
#     ./build-root-on-device.sh
#
# The target must be a top-level btrfs subvolume: the initramfs mounts
# subvol=root by name after the rename in phase 3c.
set -e
PROXY=${PROXY:?set PROXY=http://HOST_NCM_IP:8899 (/mnt/top/root-new flow needs the host proxy)}
NEW=${NEW:-/mnt/top/root-new}
PKGS=${PKGS:-/root/packages.txt}
[ "$(id -u)" -eq 0 ] || { echo "run as root" >&2; exit 1; }
export https_proxy=$PROXY http_proxy=$PROXY all_proxy=$PROXY
export no_proxy=localhost,127.0.0.1
ROOTDEV=$(findmnt -n -o SOURCE / | sed 's/\[.*//')
mkdir -p /mnt/top
mountpoint -q /mnt/top || mount -t btrfs -o subvolid=5 "$ROOTDEV" /mnt/top
if ! btrfs subvolume show "$NEW" >/dev/null 2>&1; then
  btrfs subvolume create "$NEW"
fi
mkdir -p "$NEW"/{proc,sys,dev,run,etc,var/tmp,root}
for m in proc sys dev run; do
  mountpoint -q "$NEW/$m" || mount --bind "/$m" "$NEW/$m"
done
cp /etc/resolv.conf "$NEW/etc/resolv.conf"
cp /etc/dnf/dnf.conf /tmp/dnf-clean.conf
sed -i '/^proxy=/d' /tmp/dnf-clean.conf
dnf --config=/tmp/dnf-clean.conf --installroot="$NEW" \
  --releasever=45 --use-host-config \
  --repo=fedora,updates,fedora-cisco-openh264 \
  --setopt=install_weak_deps=False -y \
  install --skip-unavailable $(cat "$PKGS")
echo DNF_EXIT=$?
