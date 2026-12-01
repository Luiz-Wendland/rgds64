#!/bin/sh
# Full local corpus collection. Never pass untrusted captures or publish output.
set -eu
umask 077
if [ "$#" -lt 3 ]; then
    echo "usage: $0 NEW_OUTPUT_DIR GPU_REPLAY CAPTURE..." >&2
    echo "Optional: RGDS64_PROBE_FILE=FILE (case-NNNN X,Y), RGDS64_REPEAT=10, RGDS64_PROFILE_REPEAT=5" >&2
    exit 2
fi
absolute() { case "$1" in /*) printf '%s\n' "$1" ;; *) printf '%s/%s\n' "$PWD" "$1" ;; esac; }
out=$(absolute "$1"); gpu=$(absolute "$2"); shift 2
[ -x "$gpu" ] || { echo "Not executable: $gpu" >&2; exit 2; }
repeat=${RGDS64_REPEAT:-10}; profile=${RGDS64_PROFILE_REPEAT:-5}
for n in "$repeat" "$profile"; do
    case "$n" in ''|*[!0-9]*) echo "Invalid repeat count" >&2; exit 2;; esac
    [ "$n" -ge 2 ] && [ "$n" -le 100 ] || { echo "Repeat count must be 2..100" >&2; exit 2; }
done
for cap do [ -f "$cap" ] || { echo "Missing capture: $cap" >&2; exit 2; }; done
probe_file=${RGDS64_PROBE_FILE:-}
if [ -n "$probe_file" ]; then
    probe_file=$(absolute "$probe_file")
    [ -f "$probe_file" ] || { echo "Missing probe manifest" >&2; exit 2; }
    awk -v cases="$#" '
        /^[[:space:]]*#/ || NF==0 {next}
        NF!=2 || $1 !~ /^case-[0-9][0-9][0-9][0-9]$/ || $2 !~ /^[0-9]+,[0-9]+$/ {bad=1;next}
        { split($2,p,","); i=substr($1,6)+0;
          if(i<1||i>cases||p[1]>=320||p[2]>=240||++count[$1]>8||
             ++seen[$1 SUBSEP (p[1]+0) SUBSEP (p[2]+0)]>1) bad=1 }
        END {exit bad}
    ' "$probe_file" || { echo "Invalid probe manifest (unique top-left points, max 8/case)" >&2; exit 2; }
fi
mkdir "$out"
# Baseline is the actual driver with a cold on-disk shader cache. Software is
# explicitly allowed only for CI's synthetic fixture, never as hardware proof.
if [ "${RGDS64_ALLOW_SOFTWARE:-0}" != 1 ]; then unset LIBGL_ALWAYS_SOFTWARE; fi
export EGL_PLATFORM=surfaceless MESA_SHADER_CACHE_DISABLE=true
{
    uname -a
    cat /etc/os-release 2>/dev/null || :
    printf 'EGL_PLATFORM=%s\nMESA_SHADER_CACHE_DISABLE=%s\n' "$EGL_PLATFORM" "$MESA_SHADER_CACHE_DISABLE"
    printf 'LIBGL_ALWAYS_SOFTWARE=%s\n' "${LIBGL_ALWAYS_SOFTWARE-unset}"
    printf 'GALLIUM_DRIVER=%s\nMESA_LOADER_DRIVER_OVERRIDE=%s\n' "${GALLIUM_DRIVER-unset}" "${MESA_LOADER_DRIVER_OVERRIDE-unset}"
    printf 'repeat=%s profile_repeat=%s\n' "$repeat" "$profile"
    if command -v timeout >/dev/null 2>&1; then echo 'timeout=180s per invocation'; else echo 'timeout=unavailable'; fi
    ls -l /dev/dri 2>/dev/null || :
} > "$out/environment.txt"
sha256sum < "$gpu" > "$out/binary.sha256"
if [ -n "$probe_file" ]; then cp "$probe_file" "$out/probes.txt"; fi
telemetry() {
    for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_cur_freq \
             /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor \
             /sys/class/devfreq/*/cur_freq /sys/class/devfreq/*/governor \
             /sys/class/thermal/thermal_zone*/type /sys/class/thermal/thermal_zone*/temp; do
        [ -r "$f" ] || continue
        printf '%s=' "$f"
        cat "$f" 2>/dev/null || :
    done
}
run() {
    if command -v timeout >/dev/null 2>&1; then timeout 180 "$@"; else "$@"; fi
}
failed=0
run_mode() {
    mode=$1; shift
    rc=0; comparison=unavailable
    { echo 'before'; telemetry; } > "$d/$mode.telemetry"
    run "$gpu" "$@" "$cap" "$d/$mode.ppm" > "$d/$mode.log" 2>&1 || rc=$?
    { echo 'after'; telemetry; } >> "$d/$mode.telemetry"
    if [ "$rc" = 0 ] && { [ ! -s "$d/$mode.ppm" ] || ! grep -q '^GPU preview:' "$d/$mode.log"; }; then
        rc=125
    fi
    if [ "$rc" = 0 ]; then
        if [ "$mode" = normal ]; then
            comparison=baseline
        elif [ "$baseline_rc" = 0 ]; then
            if cmp -s "$d/normal.ppm" "$d/$mode.ppm"; then comparison=identical; else comparison=changed; fi
        fi
    fi
    printf '%s\t%s\t%s\n' "$mode" "$rc" "$comparison" >> "$d/status.tsv"
    printf '%s/%s: exit=%s image=%s\n' "$case_id" "$mode" "$rc" "$comparison"
    if [ "$mode" = normal ]; then baseline_rc=$rc; fi
    if [ "$rc" != 0 ]; then failed=1
    else
        case "$mode" in
            normal|experiment-*) : ;;
            *) [ "$comparison" = identical ] || failed=1 ;;
        esac
    fi
}
i=0
for input do
    i=$((i+1)); case_id=$(printf 'case-%04d' "$i")
    d="$out/$case_id"; mkdir "$d"; cap=$(absolute "$input")
    sha256sum < "$cap" > "$d/capture.sha256"
    printf '%s\n' "$input" > "$d/capture.name"
    printf 'mode\texit\timage_vs_normal\n' > "$d/status.tsv"
    baseline_rc=1
    run_mode normal
    run_mode timing --timing
    run_mode repeat --repeat "$repeat"
    run_mode profile --profile "$profile"
    run_mode resident --resident "$repeat"
    run_mode resident-profile --resident-profile "$profile"
    run_mode inspect --inspect
    for experiment in decal-no-depth decal-no-alpha skip-blended-fill decal-tolerance; do
        run_mode "experiment-$experiment" --experiment "$experiment"
    done
    if [ -n "$probe_file" ]; then
        points=$(awk -v id="$case_id" '$1==id {split($2,p,","); printf "%d,%d\n",p[1],p[2]}' "$probe_file")
        for point in $points; do run_mode "probe-$point" --probe "$point"; done
    fi
done
exit "$failed"
