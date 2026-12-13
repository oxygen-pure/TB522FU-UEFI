#!/bin/bash
# Build/install libssc + hexagonrpc + patched iio-sensor-proxy.
# Run as root on the device AFTER sensors/extract-sensor-files.sh.
# Sources must be in /var/tmp:
#   libssc.tar.gz hexagonrpc.tar.gz iio-sensor-proxy-ssc-claim.patch
# (fetch them on the host; the device's Codeberg throughput is ~1 KB/s)
set -e
[ "$(id -u)" -eq 0 ] || { echo "run as root" >&2; exit 1; }
mkdir -p /var/tmp/sensors-src
cd /var/tmp/sensors-src
for f in libssc.tar.gz hexagonrpc.tar.gz iio-sensor-proxy-ssc-claim.patch; do
  [ -f "/var/tmp/$f" ] || { echo "missing /var/tmp/$f" >&2; exit 1; }
done
cp /var/tmp/libssc.tar.gz /var/tmp/hexagonrpc.tar.gz /var/tmp/iio-sensor-proxy-ssc-claim.patch .
rm -rf libssc hexagonrpc-main
tar xzf libssc.tar.gz
( cd libssc && meson setup build --prefix=/usr/local && ninja -C build && meson install -C build )
tar xzf hexagonrpc.tar.gz
( cd hexagonrpc-main && meson setup build --prefix=/usr/local && ninja -C build && meson install -C build )
mkdir -p /etc/ld.so.conf.d
echo /usr/local/lib64 > /etc/ld.so.conf.d/mojito-local.conf
ldconfig
dnf download --source --enablerepo=fedora-source --destdir=/var/tmp/sensors-src iio-sensor-proxy
rpm2cpio iio-sensor-proxy-*.src.rpm | cpio -idm
tar xf iio-sensor-proxy-3.9.tar.*
cd iio-sensor-proxy-3.9
patch -p1 < /var/tmp/iio-sensor-proxy-ssc-claim.patch
PKG_CONFIG_PATH=/usr/local/lib64/pkgconfig meson setup build --prefix=/usr/local \
  -Dssc-support=enabled -Dtests=false
ninja -C build src/iio-sensor-proxy
mkdir -p /var/lib/mojito
cp -a /usr/libexec/iio-sensor-proxy /var/lib/mojito/iio-sensor-proxy.orig
install -m755 build/src/iio-sensor-proxy /usr/libexec/iio-sensor-proxy
udevadm control --reload-rules
udevadm trigger --subsystem-match=misc
systemctl daemon-reload
systemctl enable mojito-hexagonrpcd iio-sensor-proxy mojito-sensors
echo SENSORS_DONE "reboot to initialize SSC/QMI"
