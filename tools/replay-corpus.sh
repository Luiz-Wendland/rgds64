#!/bin/sh
# Run trusted, locally produced OOTCAP1 captures with existing binaries.
set -eu
umask 077
if [ "$#" -lt 4 ]; then
    echo "usage: $0 NEW_OUTPUT_DIR SOFTWARE_REPLAY|- GPU_REPLAY|- CAPTURE..." >&2
    exit 2
fi
absolute() { case "$1" in /*) printf '%s\n' "$1" ;; *) printf '%s/%s\n' "$PWD" "$1" ;; esac; }
out=$(absolute "$1"); sw=$2; gpu=$3; shift 3
[ "$sw" != - ] || [ "$gpu" != - ] || { echo 'At least one replay executable is required' >&2; exit 2; }
if [ "$sw" != - ]; then sw=$(absolute "$sw"); [ -x "$sw" ] || exit 2; fi
if [ "$gpu" != - ]; then gpu=$(absolute "$gpu"); [ -x "$gpu" ] || exit 2; fi
for cap do [ -f "$cap" ] || { echo "Missing capture: $cap" >&2; exit 2; }; done
# Never reuse an output directory; failed runs must not inherit old images.
mkdir "$out"
{
    uname -a
    cat /etc/os-release 2>/dev/null || :
    if [ "$sw" != - ]; then sha256sum "$sw"; fi
    if [ "$gpu" != - ]; then sha256sum "$gpu"; fi
    printf 'Resolution: 320x240; software reference (no --fast); repeat=1\n'
    printf 'GPU: EGL_PLATFORM=surfaceless; LIBGL_ALWAYS_SOFTWARE unset\n'
    printf 'Shader cache override: %s\n' "${MESA_SHADER_CACHE_DISABLE-unset}"
} > "$out/environment.txt"
run() {
    if command -v timeout >/dev/null 2>&1; then timeout 60 "$@"; else "$@"; fi
}
# Process duration is not frame duration. Do not require a time utility.
measure() {
    if command -v time >/dev/null 2>&1; then
        if command -v timeout >/dev/null 2>&1; then time -p timeout 60 "$@"; else time -p "$@"; fi
    else run "$@"; fi
}
i=0; failed=0
for input do
    cap=$(absolute "$input")
    i=$((i+1)); d=$(printf '%s/case-%04d' "$out" "$i"); mkdir "$d"
    sha256sum < "$cap" > "$d/capture.sha256"
    printf '%s\n' "$input" > "$d/capture.name"
    s=skipped; g=skipped
    if [ "$sw" != - ]; then
        s=0; measure "$sw" "$cap" --resolucao 320 --repeat 1 --out "$d/software.png" > "$d/software.log" 2>&1 || s=$?
    fi
    if [ "$gpu" != - ]; then
        g=0; (unset LIBGL_ALWAYS_SOFTWARE; export EGL_PLATFORM=surfaceless; measure "$gpu" "$cap" "$d/gpu.ppm") > "$d/gpu.log" 2>&1 || g=$?
    fi
    # The donor can exit 0 despite invalid commands or a failed image dump.
    if [ "$s" = 0 ] && { [ ! -s "$d/software.png" ] || ! grep -Eq 'ruins=0([[:space:]]|$)' "$d/software.log"; }; then s=125; fi
    if [ "$g" = 0 ] && { [ ! -s "$d/gpu.ppm" ] || ! grep -q '^GPU preview:' "$d/gpu.log"; }; then g=125; fi
    printf 'software=%s\ngpu=%s\n' "$s" "$g" > "$d/status.txt"
    printf 'case-%04d: software=%s gpu=%s\n' "$i" "$s" "$g"
    if { [ "$s" != 0 ] && [ "$s" != skipped ]; } || { [ "$g" != 0 ] && [ "$g" != skipped ]; }; then failed=1; fi
done
exit "$failed"
