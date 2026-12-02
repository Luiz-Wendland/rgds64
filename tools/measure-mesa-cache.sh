#!/bin/sh
# Private cold / in-process warm / disk-warm / disabled diagnostic.
set -eu
umask 077
if [ "$#" -ne 3 ]; then
    echo "usage: $0 NEW_OUTPUT_DIR GPU_REPLAY TRUSTED_LOCAL_CAP" >&2; exit 2
fi
absolute() { case "$1" in /*) printf '%s\n' "$1" ;; *) printf '%s/%s\n' "$PWD" "$1" ;; esac; }
out=$(absolute "$1"); gpu=$(absolute "$2"); cap=$(absolute "$3")
[ -x "$gpu" ] && [ -f "$cap" ] || exit 2
mkdir "$out"
mkdir "$out/cache" "$out/xdg"
export EGL_PLATFORM=surfaceless RG64_RENDERER_METRICS=1
export MESA_SHADER_CACHE_DIR="$out/cache" XDG_CACHE_HOME="$out/xdg"
export MESA_SHADER_CACHE_MAX_SIZE=64M MESA_SHADER_CACHE_SHOW_STATS=true
unset MESA_SHADER_CACHE_DISABLE SDL_BANANA_READBACK
if [ "${RGDS64_ALLOW_SOFTWARE:-0}" != 1 ]; then unset LIBGL_ALWAYS_SOFTWARE; fi
{
    uname -a; cat /etc/os-release 2>/dev/null || :
    df -k "$out"
    sha256sum "$gpu" "$cap"
    printf 'cache_size_limit=%s\n' "$MESA_SHADER_CACHE_MAX_SIZE"
    printf 'LIBGL_ALWAYS_SOFTWARE=%s\n' "${LIBGL_ALWAYS_SOFTWARE-unset}"
    echo 'Isolated cache; files and stats are observations, not proof of support.'
    echo 'Replay includes GPU wait/readback for correctness. Not a gameplay benchmark.'
} > "$out/environment.txt"
telemetry() {
    for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_cur_freq \
             /sys/class/devfreq/*/cur_freq /sys/class/thermal/thermal_zone*/temp; do
        [ -r "$f" ] || continue; printf '%s=' "$f"; cat "$f" || :
    done
}
run() {
    name=$1
    telemetry > "$out/$name.telemetry"
    if command -v timeout >/dev/null 2>&1; then
        timeout 180 "$gpu" --resident 5 "$cap" "$out/$name.ppm" > "$out/$name.log" 2>&1
    else
        "$gpu" --resident 5 "$cap" "$out/$name.ppm" > "$out/$name.log" 2>&1
    fi
    telemetry >> "$out/$name.telemetry"
    [ -s "$out/$name.ppm" ] && grep -q 'iteration=5 .*rgba_match=1' "$out/$name.log"
    grep -q '\[rg64-renderer-metrics\]' "$out/$name.log"
    { find "$out/cache" "$out/xdg" -type f | wc -l; du -sk "$out/cache" "$out/xdg"; } > "$out/$name.cache"
}
run cold
run disk-warm
export MESA_SHADER_CACHE_DISABLE=true
run disabled
cmp "$out/cold.ppm" "$out/disk-warm.ppm"
cmp "$out/cold.ppm" "$out/disabled.ppm"
{
    echo 'All replay RGB outputs match; each process verified internal full RGBA equality.'
    for name in cold disk-warm disabled; do
        printf '\n[%s]\n' "$name"
        grep -E 'renderer:|Repeat wall ms:|\[rg64-renderer-metrics\]|[Cc]ache.*(hit|miss)' "$out/$name.log" || :
        cat "$out/$name.cache"
    done
    echo 'Cache data retained in the private output directory; no system changes.'
} > "$out/summary.txt"
cat "$out/summary.txt"
