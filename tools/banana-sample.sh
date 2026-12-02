#!/bin/sh
# Read-only external process sampler for BananaOS ports, including old builds.
# Run over SSH while the game runs through the normal Ports launcher.
# Raw monotonic uptime and process ticks keep units explicit; no clock writes.
set -eu
pid=${1:-}
seconds=${2:-60}
case "$pid" in ''|0|*[!0-9]*) echo "usage: $0 PID [seconds]" >&2; exit 2;; esac
case "$seconds" in ''|0|*[!0-9]*) exit 2;; esac
[ "$seconds" -le 3600 ] || exit 2
proc=/proc/$pid
cpu=/sys/devices/system/cpu/cpufreq/policy0
gpu=
for g in /sys/class/devfreq/*.gpu; do
    [ -d "$g" ] || continue
    if [ -n "$gpu" ]; then gpu=; break; fi
    gpu=$g
done
token() {
    value=N/D
    if [ -r "$1" ]; then
        IFS= read -r value < "$1" || value=N/D
    fi
    case "$value" in ''|*[!a-zA-Z0-9_./-]*) value=N/D;; esac
}
number() {
    token "$1"
    case "$value" in ''|*[!0-9]*) value=-1;; esac
}
process() {
    IFS= read -r statline < "$proc/stat" || return 1
    # comm may contain blanks or ')'; strip through the final ") ".
    tail=${statline##*) }
    set -- $tail
    [ "$#" -ge 22 ] || return 1
    utime=${12}; stime=${13}; start=${20}
    case "$utime:$stime:$start" in *[!0-9:]*) return 1;; esac
    ticks=$((utime+stime))
}
process || { echo "process is not readable" >&2; exit 1; }
identity=$start
token /etc/banana/version; firmware=$value
token /etc/banana/board; board=$value
token /sys/class/thermal/thermal_zone0/type; thermal=$value
hz=$(getconf CLK_TCK 2>/dev/null || :)
source=getconf
case "$hz" in ''|0|*[!0-9]*)
    # Same fallback used by BananaLinux's ab-cores.sh on RG DS.
    case "$board" in rgds|rgds-plus) hz=100; source=banana_fallback;; *) echo "CLK_TCK unavailable" >&2; exit 1;; esac ;;
esac
checksum=N/D
if hash=$(sha256sum "$proc/exe" 2>/dev/null); then checksum=${hash%% *}; fi
printf '[rgds-external] session schema=1 pid=%s start_ticks=%s clk_tck=%s hz_source=%s firmware=%s board=%s thermal_zone=%s binary_sha256=%s\n' \
    "$pid" "$identity" "$hz" "$source" "$firmware" "$board" "$thermal" "$checksum"
i=0
while [ "$i" -le "$seconds" ]; do
    process || { echo '[rgds-external] stop reason=process_gone'; exit 1; }
    [ "$start" = "$identity" ] || { echo '[rgds-external] stop reason=pid_reused'; exit 1; }
    IFS=' ' read -r uptime idle < /proc/uptime
    number "$cpu/scaling_cur_freq"; khz=$value
    number "$cpu/scaling_min_freq"; lo=$value
    number "$cpu/scaling_max_freq"; hi=$value
    token "$cpu/scaling_governor"; governor=$value
    number /sys/class/thermal/thermal_zone0/temp; temp=$value
    gpu_hz=-1; gpu_governor=N/D
    if [ -n "$gpu" ]; then
        number "$gpu/cur_freq"; gpu_hz=$value
        token "$gpu/governor"; gpu_governor=$value
    fi
    rss=-1
    while IFS=' 	' read -r key val unit; do
        if [ "$key" = "VmRSS:" ] && [ "$unit" = "kB" ]; then
            case "$val" in ''|*[!0-9]*) ;; *) rss=$val;; esac
            break
        fi
    done < "$proc/status"
    printf '[rgds-external] sample=%s uptime_s=%s cpu_ticks=%s cpu_khz=%s cpu_min_khz=%s cpu_max_khz=%s cpu_governor=%s gpu_hz=%s gpu_governor=%s temp_mc=%s rss_kib=%s\n' \
        "$i" "$uptime" "$ticks" "$khz" "$lo" "$hi" "$governor" "$gpu_hz" "$gpu_governor" "$temp" "$rss"
    [ "$i" -lt "$seconds" ] || break
    sleep 1
    i=$((i+1))
done
echo '[rgds-external] complete'
