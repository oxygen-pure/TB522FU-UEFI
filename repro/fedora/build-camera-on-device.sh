#!/bin/bash
# Build/install patched libcamera 0.7.2 on the device.
# Sources in /var/tmp: libcamera-0.7.2.tar.gz plus the two patches from
# repro/camera/.  Run as root.
set -e
[ "$(id -u)" -eq 0 ] || { echo "run as root" >&2; exit 1; }
for f in libcamera-0.7.2.tar.gz libcamera-ov02b10-helper.patch \
         libcamera-software-isp-max-size.patch; do
  [ -f "/var/tmp/$f" ] || { echo "missing /var/tmp/$f" >&2; exit 1; }
done
cd /var/tmp
rm -rf libcamera-0.7.2
tar xzf libcamera-0.7.2.tar.gz
cd libcamera-0.7.2
patch -p1 < /var/tmp/libcamera-ov02b10-helper.patch
patch -p1 < /var/tmp/libcamera-software-isp-max-size.patch
meson setup build -Dpipelines=simple -Dipas=simple -Dcam=disabled \
  -Dqcam=disabled -Dgstreamer=disabled -Dpycamera=disabled -Dtest=false \
  -Ddocumentation=disabled -Dlc-compliance=disabled
ninja -C build
mkdir -p /var/lib/mojito/libcamera-ipa-backup
cp -a /usr/lib64/libcamera.so.0.7.2 /var/lib/mojito/libcamera-ipa-backup/libcamera.so.0.7.2.orig
cp -a /usr/lib64/libcamera/ipa/ipa_soft_simple.so /var/lib/mojito/libcamera-ipa-backup/ipa_soft_simple.so.orig
cp -a /usr/lib64/libcamera/ipa/ipa_soft_simple.so.sign /var/lib/mojito/libcamera-ipa-backup/ipa_soft_simple.so.sign.orig
install -m755 build/src/libcamera/libcamera.so.0.7.2 /usr/lib64/libcamera.so.0.7.2
mkdir -p /usr/local/lib64/libcamera/ipa /usr/local/share/libcamera/ipa/simple
install -m755 build/src/ipa/simple/ipa_soft_simple.so /usr/local/lib64/libcamera/ipa/
install -m644 build/src/ipa/simple/ipa_soft_simple.so.sign /usr/local/lib64/libcamera/ipa/
install -m644 src/ipa/simple/data/uncalibrated.yaml /usr/local/share/libcamera/ipa/simple/
ldconfig
systemctl enable --now mojito-camera.service
echo CAMERA_DONE "restart wireplumber in the user session"
