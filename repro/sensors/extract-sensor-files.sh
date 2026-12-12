#!/bin/bash
# Extract the Android sensor configs and the persist registry for hexagonrpcd.
# Run as root on the Fedora side.  Android partitions are only read-only
# mounted; nothing is written to them.  The extracted files are vendor data
# and must not be published.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root" >&2
    exit 1
fi

SUPER=${SUPER:-/dev/disk/by-partlabel/super}
PERSIST=${PERSIST:-/dev/disk/by-partlabel/persist}
DEST=${DEST:-/usr/share/qcom/sm8750/Lenovo/TB522FU}
TMP=${TMP:-/var/tmp/mojito-sensors}
HWP=${HWP:-MTP}

need() {
    command -v "$1" >/dev/null 2>&1 || {
        echo "missing $1 (install android-tools for lpunpack)" >&2
        exit 1
    }
}
need lpunpack

mkdir -p "$TMP/vendor_out" "$TMP/vendor" "$TMP/persist"
mkdir -p "$DEST/sensors/config" "$DEST/sensors/registry" "$DEST/socinfo"

# Extract only vendor_a; the super partition is ~23 GiB and vendor_a ~2.3 GiB.
lpunpack -p vendor_a "$SUPER" "$TMP/vendor_out"
mount -o ro,loop "$TMP/vendor_out/vendor_a.img" "$TMP/vendor"
mount -o ro "$PERSIST" "$TMP/persist"

cp -a "$TMP/vendor/etc/sensors/config/." "$DEST/sensors/config/"
cp -a "$TMP/vendor/etc/sensors/sns_reg_config" "$DEST/sensors/sns_reg.conf"
cp -a "$TMP/persist/sensors/registry/registry/." "$DEST/sensors/registry/"

for f in soc_id machine family revision; do
    [ -e "/sys/devices/soc0/$f" ] && cp "/sys/devices/soc0/$f" "$DEST/socinfo/"
done
echo "$HWP" > "$DEST/socinfo/hw_platform"

umount "$TMP/vendor"
umount "$TMP/persist"
rm -rf "$TMP"

echo "sensor files extracted to $DEST (hw_platform=$HWP)"
