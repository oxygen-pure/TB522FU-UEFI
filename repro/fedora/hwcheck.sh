#!/bin/bash
# Hardware capability matrix for the clean-room Fedora root.
# Run as root on the device.  User-session commands go through runuser.
set +e
R() { runuser -u mojito -- env XDG_RUNTIME_DIR=/run/user/1000 "$@"; }
echo "== KERNEL/ROOT"
uname -r; df -h / | tail -1; swapon --show --noheadings | head -2
echo "== DISPLAY/GPU"
R WAYLAND_DISPLAY=wayland-1 kscreen-doctor -o 2>/dev/null | grep -E "Modes|Rotation|Scale" | head -3
cat /sys/class/backlight/ktz8866-backlight/brightness 2>/dev/null
cat /sys/class/drm/card1-DSI-1/dpms 2>/dev/null
R DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus gdbus call --session \
  --dest org.kde.KWin --object-path /KWin --method org.kde.KWin.supportInformation 2>/dev/null \
  | grep -oE "OpenGL renderer string: [^\\\\]*" | head -1
echo "== TOUCH"
grep " nt36536" /proc/interrupts
journalctl -b -k | grep -c "irq storm"
journalctl -b -k | grep -c "idle host read failed"
printf "mojito-touch-init: "; R systemctl --user is-active mojito-touch-init 2>/dev/null
printf "mojito-touch-watchdog: "; R systemctl --user is-enabled mojito-touch-watchdog 2>/dev/null || echo disabled
echo "== AUDIO"
cat /proc/asound/cards | head -2
R DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus wpctl status 2>/dev/null \
  | sed -n "/Sinks/,/Sources/p" | head -3
echo "== WIFI"
ip -br link | grep -E "wlp|wlan"
nmcli -f SSID,SIGNAL device wifi list 2>/dev/null | head -3
echo "== BT"
bluetoothctl show 2>/dev/null | grep -E "Controller|Powered"
bluetoothctl devices 2>/dev/null | wc -l
echo "== POWER/THERMAL"
cat /sys/class/remoteproc/remoteproc0/state 2>/dev/null
upower -i "$(upower -e | grep -i battery | head -1)" 2>/dev/null | grep -E "percentage|state"
for z in /sys/class/thermal/thermal_zone0/temp /sys/class/thermal/thermal_zone1/temp; do
  [ -r "$z" ] && echo "$(basename "$(dirname "$z")") $(( $(cat "$z") / 1000 ))C"
done
echo "== SENSORS"
systemctl is-active mojito-hexagonrpcd iio-sensor-proxy mojito-sensors 2>&1
DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus busctl get-property net.hadess.SensorProxy \
  /net/hadess/SensorProxy net.hadess.SensorProxy HasAccelerometer 2>/dev/null
/usr/local/bin/mojito-sensorsctl 2>/dev/null | head -5
echo "== CAMERA"
ls /dev/media* 2>/dev/null | head -2
R cam -l 2>&1 | grep -E "Failed to create|Adding camera|Available" | tail -2
echo "== USB"
ip -4 -o addr show usb0 | awk '{print $4}'
