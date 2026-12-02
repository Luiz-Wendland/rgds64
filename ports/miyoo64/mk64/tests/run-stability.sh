#!/bin/bash
# ROM-free host/ARM64 fixture lanes. Requires prepared pinned donor.
set -euo pipefail
if [[ $# != 2 ]]; then echo "usage: $0 PREPARED_WORK BANANA_SDK" >&2; exit 2; fi
root="$(cd "$(dirname "$0")/../../../.." && pwd)"
donor="$(realpath "$1")/mario-kart-64/base-psp"
sdk="$(realpath "$2")"
mk="$root/ports/miyoo64/mk64"
common="$root/ports/common"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="$(sed -n 's/^set(CMAKE_C_COMPILER "\([^"]*\)").*/\1/p' "$sdk/toolchain.cmake")"
test -x "$cc"
flags=(-std=gnu11 -O2 -UNDEBUG -D_GNU_SOURCE=1 -D_LANGUAGE_C=1 -DF3DEX_GBI=1 -DF3D_OLD=1 -DNON_MATCHING=1 -DAVOID_UB=1 -DVERSION_US=1 -DNO_SEGMENTED_MEMORY=1 -DTARGET_HANDHELD=1 -DTARGET_PC=1 -DRGDS_BANANAOS=1 -I"$donor/include" -I"$donor/src" -I"$donor/src/racing" -I"$donor/src/port" -I"$donor/src/port/sdl" -I"$donor" -I"$mk/src" -I"$common")
"$cc" "${flags[@]}" -mcpu=cortex-a55 "$mk/tests/test_mk64_race_panel_donor.c" "$mk/src/mk64_race_panel_donor.c" "$mk/src/mk64_race_panel.c" -lm -o "$tmp/donor-test"
qemu-aarch64 -L "$sdk/rootfs" "$tmp/donor-test"
gcc "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=undefined "$mk/tests/test_mk64_race_panel.c" "$mk/src/mk64_race_panel.c" -lm -o "$tmp/hud-test"
"$tmp/hud-test"
gcc "${flags[@]}" "$mk/tests/test_skin_touch.c" "$common/rgds_oot_skin.c" -lm -o "$tmp/touch-test"
"$tmp/touch-test"
read -r -a sdl <<< "$(pkg-config --cflags --libs sdl2 glesv2)"
# Both fixtures use the same compositor, including its HUD draw dependency.
# Keep this source group together so a new dependency cannot break only one lane.
panel_sources=("$common/rgds_gles_panels.c" "$common/rgds_pixel_panel.c" "$common/rgds_menu_draw.c")
gcc "${flags[@]}" "$mk/tests/test_gles_panel.c" "${panel_sources[@]}" "${sdl[@]}" -lm -o "$tmp/panel-test"
gcc "${flags[@]}" "$mk/tests/test_banana_menu.c" "$mk/src/mk64_banana.c" "$mk/src/mk64_race_panel.c" "$mk/src/mk64_fault.c" "${panel_sources[@]}" "$common/rgds_menu.c" "$common/rgds_oot_skin.c" "$common/rgds_sdl_menu_input.c" "$common/rgds_present_clock.c" "${sdl[@]}" -lm -o "$tmp/menu-test"
export SDL_VIDEODRIVER=x11 SDL_VIDEO_X11_FORCE_EGL=1 LIBGL_ALWAYS_SOFTWARE=1
xvfb-run -a -s "-screen 0 1280x1600x24" "$tmp/panel-test"
MK64_RGDS_STACK=1 MK64_TEST_SETTINGS="$tmp/settings" xvfb-run -a -s "-screen 0 1280x1600x24" "$tmp/menu-test"
MK64_RGDS_STACK=1 MK64_TEST_SETTINGS="$tmp/settings" MK64_SETTINGS_READ=1 xvfb-run -a -s "-screen 0 1280x1600x24" "$tmp/menu-test"
MK64_RGDS_STACK=0 MK64_TEST_SETTINGS="$tmp/single-settings" xvfb-run -a "$tmp/menu-test"
