#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
entry="$root/sm64-gles-menu-exp"
if [ ! -x "$entry/sm64" ]; then
    printf '%s\n' 'Missing private SM64 ARM64 executable.' >&2
    exit 1
fi
cd "$entry"
export SM64_RGDS_PACKAGED=1
export SDL_VIDEODRIVER=offscreen
export SDL_BANANA_PANELS=stack
export SM64_RGDS_STACK=1
# A dedicated test is explicitly armed by a level/area marker. The game
# itself validates the target and exits after its frozen-scene measurement.
if [ -z "${RGDS_PERF_THROUGHPUT+x}" ] && [ -f "$entry/state/throughput.flag" ]; then
    if IFS= read -r scene < "$entry/state/throughput.flag"; then
        export RGDS_PERF_THROUGHPUT="$scene"
    fi
fi
# Capture useful metrics from normal Ports launches. Detailed benchmarking
# is explicit; never change clock governors or force SDL readback.
if [ -z "${RGDS_PERF+x}" ]; then
    if [ -f "$entry/state/benchmark.flag" ]; then
        export RGDS_PERF=1
        export RGDS_PERF_GPU="${RGDS_PERF_GPU:-1}"
    else
        export RGDS_PERF=summary
    fi
fi
# An empty benchmark.flag still records an unrestricted diagnostic session.
# A nonempty LEVEL AREA arms one automatic 5s+60s efficiency capture.
if [ -z "${RGDS_PERF_EFFICIENCY+x}" ] && [ -s "$entry/state/benchmark.flag" ]; then
    if IFS= read -r scene < "$entry/state/benchmark.flag"; then
        export RGDS_PERF_EFFICIENCY="$scene"
    fi
fi
if [ -n "${RGDS_PERF_EFFICIENCY:-}" ] && [ -n "${RGDS_PERF_THROUGHPUT:-}" ]; then
    printf '%s\n' 'Choose one timed benchmark: benchmark.flag or throughput.flag.' >&2
    exit 2
fi
case "$RGDS_PERF" in
    1|summary)
        export SDL_BANANA_TRACE=1
        # Hash once before game startup; never read the binary per frame.
        if checksum=$(sha256sum "$entry/sm64" 2>/dev/null); then
            export RGDS_PERF_BINARY_SHA256="${checksum%% *}"
        else
            unset RGDS_PERF_BINARY_SHA256
        fi ;;

esac
case "${RGDS_MENU_PANEL:-bottom}" in
    top) ;; # keep BananaOS's one-panel policy when top is requested
    *) if [ -r "$entry/rgds-panels.sh" ]; then
           . "$entry/rgds-panels.sh"
           rgds_restore_companion_panel /run/banana/panel-off /sys/class/backlight ||
               export RGDS_MENU_PANEL=top
       else
           export RGDS_MENU_PANEL=top
       fi ;;
esac
unset EGL_PLATFORM
exec "$entry/sm64"
