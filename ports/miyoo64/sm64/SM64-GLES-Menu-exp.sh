#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
entry="$root/sm64-gles-menu-exp"
if [ ! -x "$entry/sm64" ]; then
    printf '%s\n' 'Missing private SM64 ARM64 executable.' >&2
    exit 1
fi
mkdir -p "$entry/state"
cd "$entry/state"
export SDL_VIDEODRIVER=offscreen
export SDL_BANANA_PANELS=stack
export SM64_RGDS_STACK=1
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
exec "$entry/sm64" >"$entry/run.log" 2>&1
