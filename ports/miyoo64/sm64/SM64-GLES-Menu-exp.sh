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
case "$RGDS_PERF" in
    1|summary) export SDL_BANANA_TRACE=1 ;;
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
