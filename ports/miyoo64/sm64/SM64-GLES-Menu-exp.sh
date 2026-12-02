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
unset EGL_PLATFORM
exec "$entry/sm64" >"$entry/run.log" 2>&1
