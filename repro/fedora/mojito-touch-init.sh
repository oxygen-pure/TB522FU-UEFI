#!/bin/bash
# One-time DSI mode cycle so the NT36536 touch controller initializes.
#
# 2026-12-13 in-place clean room: a single 120->144 cycle at login did not
# always settle the controller; it kept storming at ~780 IRQ/s every 27 s
# (driver reloaded firmware each time) until a second cycle was issued by
# hand.  Measure the IRQ rate after each cycle and repeat, up to 3 times.
#
# NOT auto-enabled since 2026-12-14: the touch controller initializes without
# this cycle (verified), while the 120/144 switches make the panel flicker at
# every login and have wedged the DPU (vblank/frame-done timeouts, then a
# backlit black screen).  finish-root-on-device.sh masks the user unit; keep
# this script for a manual storm-window experiment only.
set -u
OUT=DSI-1
KSCREEN=/usr/bin/kscreen-doctor
AWK=/usr/bin/awk
SLEEP=/usr/bin/sleep

cycle() {
  "$KSCREEN" "output.${OUT}.mode.3840x2560@120" || exit 0
  "$SLEEP" 2
  "$KSCREEN" "output.${OUT}.mode.3840x2560@144" || exit 0
}

irq_count() {
  "$AWK" '/nt36536/{print $2; exit}' /proc/interrupts 2>/dev/null
}

"$SLEEP" 20
# A storm starts after ~27 s of idle; measure past that window.
i=0
while [ "$i" -lt 3 ]; do
  cycle
  "$SLEEP" 25
  a=$(irq_count)
  "$SLEEP" 3
  b=$(irq_count)
  if [ -n "${a:-}" ] && [ -n "${b:-}" ] && [ $(( (b - a) / 3 )) -lt 300 ]; then
    exit 0
  fi
  i=$((i + 1))
done
exit 0
