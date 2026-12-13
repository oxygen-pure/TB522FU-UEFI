#!/bin/bash
# Adreno 830 status for mojito.  KDE's system monitor cannot show this GPU:
# its plugin only enumerates PCI devices with AMD/Intel/NVIDIA vendor IDs, and
# the msm GPU is a platform device with no gpu_busy_percent attribute.  This
# reports the frequency, the GPU thermal zones and an activity estimate derived
# from the devfreq residency table (time spent above the lowest frequency).
D=/sys/class/devfreq/3d00000.gpu
[ -d "$D" ] || { echo "GPU devfreq node missing"; exit 1; }
cur=$(cat "$D/cur_freq"); max=$(cat "$D/max_freq"); gov=$(cat "$D/governor")
tmax=0; tname=""
for z in /sys/class/thermal/thermal_zone*; do
  t=$(cat "$z/type" 2>/dev/null); case "$t" in gpuss*) v=$(cat "$z/temp" 2>/dev/null); [ "${v:-0}" -gt "$tmax" ] && { tmax=$v; tname=$t; } ;; esac
done
read -r busy tot < <(awk '
NR<=2 { next }
{ n=NF; t=$n+0; f=$1; sub(/^\*/,"",f);
  tot+=t; if (f==min) idle+=t; if (min==""||f+0<min+0) { min=f } }
END { if (tot>0) printf "%.0f %d\n", (tot-idle)*100/tot, tot; else print "0 0" }
' "$D/trans_stat" 2>/dev/null)
printf "GPU      %s  %s MHz / %s MHz  governor=%s\n" "Adreno 830" "$((cur/1000000))" "$((max/1000000))" "$gov"
printf "temp     %s (%s)\n" "$(awk -v t=$tmax "BEGIN{printf \"%.1f C\", t/1000}")" "$tname"
printf "active   %s%% (devfreq residency, %s s sampled)\n" "${busy:-0}" "$(( ${tot:-0} / 1000 ))"
printf "note     no GPU memory/utilisation counters in mainline msm\n"
