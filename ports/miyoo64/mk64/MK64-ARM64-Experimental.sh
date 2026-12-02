#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
entry="$root/mk64-arm64-exp"
cd "$entry"
export SDL_VIDEODRIVER=offscreen SDL_BANANA_PANELS=stack MK64_RGDS_STACK=1
export MK64_DATA="$entry" MK64_PRIO=0
mkdir -p data
if [ -f "$entry/data/profile-video" ]; then
    export MK64_RGDS_PROFILE=1
fi
. "$entry/rgds-panels.sh"
if [ -f "$entry/data/test-single-panel" ] || ! rgds_restore_companion_panel /run/banana/panel-off /sys/class/backlight; then
    export MK64_RGDS_STACK=0
    unset SDL_BANANA_PANELS
fi
unset EGL_PLATFORM
if [ -f "$entry/data/benchmark.flag" ]; then
    if [ -r "$entry/banana-benchmark-onexec.sh" ] && [ -r "$entry/banana-sample.sh" ]; then
        sh "$entry/banana-benchmark-onexec.sh" "$$" "$entry/mk64" "$entry/data" \
            >> "$entry/data/run.log" 2>&1 &
    else
        printf '%s\n' 'benchmark: sampler missing; launching without capture' >> "$entry/data/run.log"
    fi
fi
printf '\n--- MK64 startup: stack=%s ---\n' "$MK64_RGDS_STACK" >> "$entry/data/run.log"
exec "$entry/mk64" >> "$entry/data/run.log" 2>&1
