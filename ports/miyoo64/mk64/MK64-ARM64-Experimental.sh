#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
entry="$root/mk64-arm64-exp"
cd "$entry"
export SDL_VIDEODRIVER=offscreen SDL_BANANA_PANELS=stack MK64_RGDS_STACK=1
export MK64_DATA="$entry" MK64_PRIO=0
export SDL_BANANA_TOP=${BANANA_TOP:-DSI-2}
export SDL_KMSDRM_FIRST=${BANANA_TOP:-DSI-2}
export SDL_AUDIODRIVER=${SDL_AUDIODRIVER:-alsa}
# A set SDL_BANANA_READBACK (even 0) disables GBM in BananaOS.
unset SDL_BANANA_READBACK SDL_BANANA_TRACE
mkdir -p data
if [ -f "$entry/data/profile-video" ]; then
    export MK64_RGDS_PROFILE=1 SDL_BANANA_TRACE=1
fi
if [ -f "$entry/data/test-native-hud" ]; then
    export MK64_RGDS_NATIVE_HUD=1
fi
. "$entry/rgds-panels.sh"
if [ -f "$entry/data/test-single-panel" ] || ! rgds_restore_companion_panel /run/banana/panel-off /sys/class/backlight; then
    export MK64_RGDS_STACK=0 SDL_VIDEODRIVER=kmsdrm
    unset SDL_BANANA_PANELS
fi
unset EGL_PLATFORM
printf '\n--- MK64 startup: stack=%s video=%s audio=%s ---\n' "$MK64_RGDS_STACK" "$SDL_VIDEODRIVER" "$SDL_AUDIODRIVER" >> "$entry/data/run.log"
exec "$entry/mk64" >> "$entry/data/run.log" 2>&1
