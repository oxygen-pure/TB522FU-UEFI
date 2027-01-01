#!/bin/bash
# Phase 3b: users + config bundle + kernel modules + GPU firmware.
# Run as root with the root built by build-root-on-device.sh.
#
#   NEW=/mnt/top/root-new SRC=/path/to/serve ./finish-root-on-device.sh
#
# SRC must contain fedora-configs.tar.gz, modules.tar.gz and gpu-fw.tar.gz
# (see RUNBOOK; modules.tar.gz is `make modules_install INSTALL_MOD_PATH=...`
# packaged from /lib/modules, gpu-fw is the decompressed gen80000_* set).
# For user configs, SRC/powerdevil-safe.conf and SRC/kscreenlockerrc are used
# if present; otherwise the copies next to this script (repro/fedora/) are used.
set -e
NEW=${NEW:-/mnt/top/root-new}
SRC=${SRC:-/tmp}
[ "$(id -u)" -eq 0 ] || { echo "run as root" >&2; exit 1; }
chroot "$NEW" /usr/sbin/useradd -u 1000 -U -m \
  -G wheel,video,audio,input,render -s /bin/bash mojito || true
printf 'mojito:mojito\n' | chroot "$NEW" /usr/sbin/chpasswd
tar xzf "$SRC/fedora-configs.tar.gz" -C "$NEW"
mkdir -p "$NEW/usr/lib"
tar xzf "$SRC/modules.tar.gz" -C "$NEW/usr/lib" --no-same-owner
mkdir -p "$NEW/usr/lib/firmware"
tar xzf "$SRC/gpu-fw.tar.gz" -C "$NEW/usr/lib/firmware"
# Iris video: load the runtime overlay first; udev then autoloads qcom_iris
# and the decoder/encoder nodes appear.  The overlay module is part of
# modules.tar.gz (built from repro/iris, see RUNBOOK 1.4); the firmware
# (vpu35_p4.mbn) comes from extract-vendor-fw.sh.
mkdir -p "$NEW/etc/modules-load.d"
printf 'mojito_iris_overlay\nqcom_iris\n' > "$NEW/etc/modules-load.d/mojito-iris.conf"
# Screen-off policy: keep the panel powered and initialized, but let the DSI
# link and DPU power down.  The panel has no Linux-accessible reset (GPIO
# 98/86 are TUIC-secure pages) and its init sequence cannot be replayed
# reliably after a power cycle; retaining the panel avoids that, while the
# link re-init works and saves the PHY/PLL/DPU power.  Verified on hardware:
# repeated DPMS off/on cycles restore the desktop (link clk_status 0x8047c3).
# msm.keep_link_on=1 is the full-retention fallback (also keeps the link up).
mkdir -p "$NEW/etc/modprobe.d"
printf 'options panel_novatek_nt36536 keep_panel_on=1\n' \
  > "$NEW/etc/modprobe.d/mojito-display.conf"
chroot "$NEW" /usr/sbin/depmod -a 7.3.0-tb522fu-probe01+
# Import the distro keys into the target rpmdb (dnf --installroot only
# imports one): otherwise rpm logs Header OpenPGP BAD for many packages.
chroot "$NEW" /bin/sh -c 'for k in /usr/share/pki/rpm-gpg/RPM-GPG-KEY-*; do rpm --import "$k" 2>/dev/null || true; done' || true
# Full shadow snapshot for the initramfs-truncation recovery service.
install -m 0000 "$NEW/etc/shadow" "$NEW/etc/shadow.mojito-base"
# User-side safety configs: no idle DPMS (panel state) and no auto-lock
# (the locker blanks the panel and the TDDI storms while it is off).
HERE=$(dirname "$0")
if [ -f "$SRC/powerdevilrc" ]; then
  install -Dm644 "$SRC/powerdevilrc" "$NEW/home/mojito/.config/powerdevilrc"
elif [ -f "$SRC/powerdevil-safe.conf" ]; then
  install -Dm644 "$SRC/powerdevil-safe.conf" "$NEW/home/mojito/.config/powerdevilrc"
elif [ -f "$HERE/powerdevil-safe.conf" ]; then
  install -Dm644 "$HERE/powerdevil-safe.conf" "$NEW/home/mojito/.config/powerdevilrc"
fi
if [ -f "$SRC/kscreenlockerrc" ]; then
  install -Dm644 "$SRC/kscreenlockerrc" "$NEW/home/mojito/.config/kscreenlockerrc"
elif [ -f "$HERE/kscreenlockerrc" ]; then
  install -Dm644 "$HERE/kscreenlockerrc" "$NEW/home/mojito/.config/kscreenlockerrc"
fi
chown -R 1000:1000 "$NEW/home/mojito/.config"
# The in-place Cloud-base flow can leave /, /etc and /usr owned by the desktop
# user.  tmpfiles then refuses to create /tmp/.X11-unix (KWin cannot start
# Xwayland, and every X11 helper -- kaccess, xembedsniproxy,
# gmenudbusmenuproxy, xwaylandvideobridge -- aborts at QGuiApplication init
# with "could not connect to display"), and accounts-daemon fails its mount
# namespace with 226/NAMESPACE on a missing /run/systemd/seats.  Repair the
# top-level ownership and seed the runtime directories.
chown root:root "$NEW" "$NEW/etc" "$NEW/usr"
chmod 755 "$NEW" "$NEW/etc" "$NEW/usr"
install -d "$NEW/usr/lib/tmpfiles.d"
cat > "$NEW/usr/lib/tmpfiles.d/mojito-runtime.conf" <<'EOF'
d /run/systemd/seats 0755 root root -
d /tmp/.X11-unix 1777 root root -
d /tmp/.ICE-unix 1777 root root -
EOF
# The global /etc/systemd/user units are instantiated for every user with a
# user manager (including root SSH logins), which made mojito-touch-init.sh
# run kscreen-doctor 120<->144 cycles and destabilize the panel/TDDI.  Keep
# them restricted to the desktop user even when the home unit is unmasked.
for u in mojito-touch-init.service mojito-touch-watchdog.service; do
  f="$NEW/etc/systemd/user/$u"
  [ -f "$f" ] || continue
  sed -i '/^ConditionUser=/d' "$f"
  sed -i '/^\[Unit\]/a ConditionUser=mojito' "$f"
done
# NT36536 pen scanning is off after every firmware download; the mainline
# driver exposes pen_scan as a sysfs attribute that sends EXT 0x7F 0x10.
# Enable it at boot and again whenever the SPI device is reprobed.
install -d "$NEW/etc/udev/rules.d" "$NEW/etc/systemd/system/multi-user.target.wants"
cat > "$NEW/etc/udev/rules.d/99-mojito-pen-scan.rules" <<'EOF'
ACTION=="add", SUBSYSTEM=="spi", KERNEL=="spi0.0", RUN+="/bin/sh -c 'echo 1 > /sys/bus/spi/devices/spi0.0/pen_scan'"
EOF
cat > "$NEW/etc/systemd/system/mojito-pen-scan.service" <<'EOF'
[Unit]
Description=Enable NT36536 pen scanning
After=multi-user.target

[Service]
Type=oneshot
ExecStart=/bin/sh -c "echo 1 > /sys/bus/spi/devices/spi0.0/pen_scan"
RemainAfterExit=yes

[Install]
WantedBy=multi-user.target
EOF
ln -sf ../mojito-pen-scan.service \
  "$NEW/etc/systemd/system/multi-user.target.wants/mojito-pen-scan.service"
# The DSI mode cycle (mojito-touch-init) is not required for touch: it flicks
# the panel through 120/144 at every login and its mode switches have wedged
# the DPU (vblank/frame-done timeouts, then a backlit black screen).  Mask the
# user unit; the touch controller initializes on its own after boot.
install -d -o 1000 -g 1000 "$NEW/home/mojito/.config/systemd/user"
ln -sf /dev/null \
  "$NEW/home/mojito/.config/systemd/user/mojito-touch-init.service"
# Make the PPD/KDE power-saver gear actually save power.  tuned-ppd provides
# the ppd API, but its stock "powersave" profile leaves schedutil at full
# frequencies.  Map power-saver to a profile that caps CPU little/big and GPU;
# balanced keeps full schedutil and performance keeps throughput-performance.
install -d "$NEW/etc/tuned/profiles/mojito-powersave"
cat > "$NEW/etc/tuned/profiles/mojito-powersave/tuned.conf" <<'EOF'
[main]
summary=mojito power-saver: cap CPU little/big and GPU

[script]
script=${i:PROFILE_DIR}/script.sh
EOF
cat > "$NEW/etc/tuned/profiles/mojito-powersave/script.sh" <<'EOF'
#!/bin/bash
P0=/sys/devices/system/cpu/cpufreq/policy0
P6=/sys/devices/system/cpu/cpufreq/policy6
GPU=/sys/class/devfreq/3d00000.gpu
case "$1" in
start)
  echo schedutil > $P0/scaling_governor 2>/dev/null
  echo schedutil > $P6/scaling_governor 2>/dev/null
  echo 2227200 > $P0/scaling_max_freq 2>/dev/null
  echo 2841600 > $P6/scaling_max_freq 2>/dev/null
  echo 832000000 > $GPU/max_freq 2>/dev/null
  ;;
stop)
  echo 3532800 > $P0/scaling_max_freq 2>/dev/null
  echo 4089600 > $P6/scaling_max_freq 2>/dev/null
  echo 1100000000 > $GPU/max_freq 2>/dev/null
  ;;
esac
EOF
chmod +x "$NEW/etc/tuned/profiles/mojito-powersave/script.sh"
if [ -f "$NEW/etc/tuned/ppd.conf" ]; then
  sed -i 's/^power-saver=.*/power-saver=mojito-powersave/' "$NEW/etc/tuned/ppd.conf"
fi
chroot "$NEW" /usr/bin/systemctl try-restart tuned-ppd || true
# UPower starts ~1 s after boot, before qcom_battmgr has ADSP data.  It then
# reads charge_full=0 with no voltage ("no valid voltage ... assuming 10V"),
# latches energy-full/design to 0 and reports battery health 0% for the whole
# boot (KDE shows 0%).  Re-read the battery once it reports a real value.
install -Dm755 /dev/stdin "$NEW/usr/local/sbin/mojito-upower-refresh" <<'EOF'
#!/bin/bash
B=/sys/class/power_supply/qcom-battmgr-bat
for _ in $(seq 1 60); do
  v=$(cat "$B/charge_full" 2>/dev/null || echo 0)
  if [ "${v:-0}" -gt 0 ] 2>/dev/null; then
    sleep 2
    systemctl restart upower
    exit 0
  fi
  sleep 2
done
exit 0
EOF
cat > "$NEW/etc/systemd/system/mojito-upower-refresh.service" <<'EOF'
[Unit]
Description=Re-read the battery once qcom_battmgr has ADSP data (UPower boots too early)
After=multi-user.target upower.service

[Service]
Type=oneshot
ExecStart=/usr/local/sbin/mojito-upower-refresh
RemainAfterExit=yes

[Install]
WantedBy=multi-user.target
EOF
chroot "$NEW" /usr/bin/systemctl enable mojito-upower-refresh.service || true
# The msm GPU is a platform device with no PCI vendor ID and no
# gpu_busy_percent attribute, so KDE's system-monitor GPU plugin (AMD/Intel/
# NVIDIA only) can never show it; its "gpu/all/usage" reference is what makes
# the overview page warn about missing sensors.  Turn the GPU face in the
# user's page into a separator to silence that (see RUNBOOK).
chroot "$NEW" /usr/bin/systemctl set-default graphical.target
chroot "$NEW" /usr/bin/systemctl enable plasmalogin.service systemd-networkd sshd
chroot "$NEW" /usr/bin/systemctl enable mojito-shadow-restore.service || true
chroot "$NEW" /usr/bin/systemctl enable NetworkManager bluetooth \
  mojito-wcn-pwrseq-early.service mojito-wifi-coldplug.service \
  mojito-camera.service mojito-hexagonrpcd.service iio-sensor-proxy.service \
  mojito-sensors.service || true
# The helper script for mojito-boot-fixes is not shipped in the bundle; the
# verified minimal fix is the timer disabled plus Relogin=false.  Enabling
# the service would fail with 203/EXEC (missing /usr/local/sbin helper) on
# every boot, so keep the unit but leave it disabled.
chroot "$NEW" /usr/bin/systemctl disable mojito-boot-fixes.timer || true
chroot "$NEW" /usr/bin/systemctl disable mojito-boot-fixes.service || true
# Known-harmless: firewalld cannot start on this kernel (no nftables); the
# author root keeps it stopped, so don't leave a failed unit behind.
chroot "$NEW" /usr/bin/systemctl disable firewalld || true
# uresourced aborts on this kernel (SIGABRT) and its core dump then makes
# drkonqi-coredump-processor@* fail every boot; keep it disabled like the
# author root.
chroot "$NEW" /usr/bin/systemctl disable uresourced || true
# Suspend does not resume on this port: s2idle hangs at "PM: suspend entry"
# (journald is already frozen, and the kernel console is tty0 with no pstore,
# so the hang point is invisible) and deep powers down a panel that Linux
# cannot reset.  Mask the sleep targets until a serial/netconsole debug
# channel and the PM driver work land.  The power button still toggles the
# screen through DPMS, which is independent of system suspend.
chroot "$NEW" /usr/bin/systemctl mask sleep.target suspend.target \
  hibernate.target hybrid-sleep.target || true
# The Cloud image strips some empty package-owned directories; logrotate
# fails with "error creating stub state file" without this one.
mkdir -p "$NEW/var/lib/logrotate"
echo FINISH_EXIT=0
