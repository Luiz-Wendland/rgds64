#!/bin/sh
# Host tests only. The SDL/GLES check uses synthetic frames and SDL dummy audio.
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
common="$repo/ports/common"
run=$(mktemp -d)
trap 'rm -rf -- "$run"' EXIT
compiler=${CC:-cc}
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common" \
    "$repo/tests/banana-menu.c" "$common/rgds_menu.c" "$common/rgds_menu_draw.c" \
    -o "$run/state"
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common"     "$repo/tests/banana-present-clock.c" "$common/rgds_present_clock.c" -o "$run/clock"
"$run/clock"
sh "$repo/tests/banana-panels.sh"
"$run/state"
"$compiler" -std=c11 -Wall -Wextra -Werror -I"$common" "$repo/tests/banana-sm64-lifecycle.c" "$common/rgds_sm64_lifecycle.c" -o "$run/lifecycle"
"$run/lifecycle"
"$compiler" -std=c11 -I"$common" "$repo/tests/banana-rich-menu-logic.c" -lm -o "$run/rich-logic"
"$run/rich-logic"
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common" "$repo/tests/banana-dashboard.c" "$common/rgds_menu_draw.c" -o "$run/dashboard"
"$run/dashboard"
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common" "$repo/tests/banana-pixels.c" -o "$run/pixels"
"$run/pixels"
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common" "$repo/tests/banana-texture-index.c" -o "$run/texture-index"
"$run/texture-index"
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common" "$repo/tests/banana-gpu-fdinfo.c" -lm -o "$run/gpu-fdinfo"
"$run/gpu-fdinfo"
"$compiler" -std=c99 -Wall -Wextra -Werror -I"$common" "$repo/tests/banana-throughput.c" -o "$run/throughput"
"$run/throughput"
[ "$#" -gt 0 ] || exit 0
p=$(CDPATH= cd -- "$1/super-mario-64/port" && pwd)
c="$p/src/pc"
if [ "$#" -gt 1 ]; then
    set -- "-I$2" -l:libSDL2-2.0.so.0 -l:libGLESv2.so.2
else
    # pkg-config emits separate compiler/linker flags, intentionally split.
    # shellcheck disable=SC2046
    set -- $(pkg-config --cflags --libs sdl2 glesv2)
fi
(
    # Prepared trees from before platform extraction keep these units in
    # gfx_sdl2.c. New trees compile the same adapter with separate modules.
    for module in rgds_sdl_menu_input rgds_gles_panels rgds_postfx rgds_sm64_lifecycle; do
        if [ -f "$c/gfx/$module.c" ]; then
            set -- "$c/gfx/$module.c" "$@"
        fi
    done
    "$compiler" -std=gnu11 -O2 -DRGDS_BANANAOS -DENABLE_OPENGL -D_LANGUAGE_C \
        -DNON_MATCHING -DAVOID_UB -DVERSION_US -DTARGET_LINUX \
        -I"$p/include" -I"$p/src" -I"$c/gfx" -I"$c/audio" -I"$c/controller" \
        "$repo/tests/banana-menu-sdl.c" "$c/gfx/gfx_sdl2.c" "$c/gfx/rgds_menu.c" \
        "$c/gfx/rgds_menu_draw.c" "$c/gfx/rgds_present_clock.c" "$c/gfx/rgds_perf.c" "$c/audio/audio_sdl.c" \
        "$c/audio/rgds_pcm.c" "$c/controller/controller_sdl.c" "$c/controller/rgds_sm64_controls.c" \
        -Wl,--wrap=SDL_GL_SwapWindow -Wl,--wrap=SDL_OpenAudioDevice -Wl,--wrap=SDL_PollEvent \
        -Wl,--wrap=rgds_sm64_audio_pause -Wl,--wrap=rgds_present_wait \
        -Wl,--wrap=rgds_perf_present "$@" -lm -o "$run/stack"
)
"$compiler" -std=gnu11 -O2 -DRGDS_BANANAOS -D_LANGUAGE_C \
    -I"$p/include" -I"$c/controller" "$repo/tests/banana-sm64-controller.c" \
    "$c/controller/controller_sdl.c" "$c/controller/rgds_sm64_controls.c" "$@" -o "$run/pad"
timeout 12 "$run/pad"
# Use the real prepared Fast3D import/flush functions with synthetic data.
# Dead sections avoid linking unrelated gameplay/render entry points.
"$compiler" -std=gnu11 -O2 -ffunction-sections -fdata-sections \
    -DRGDS_BANANAOS -D_LANGUAGE_C -DNON_MATCHING -DAVOID_UB -DVERSION_US -DTARGET_LINUX \
    -DUSE_SYSTEM_MALLOC -DNO_SEGMENTED_MEMORY -DF3DEX_GBI_2E \
    -I"$p" -I"$p/include" -I"$p/src" -I"$c/gfx" \
    "$repo/tests/banana-sm64-fast3d.c" -Wl,--gc-sections -lm -o "$run/fast3d"
"$run/fast3d"
export LIBGL_ALWAYS_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true
"$compiler" -std=gnu11 -O2 -DRGDS_BANANAOS -DENABLE_OPENGL -D_LANGUAGE_C \
    -DNON_MATCHING -DAVOID_UB -DVERSION_US -DTARGET_LINUX \
    -I"$p/include" -I"$p/src" -I"$c/gfx" \
    "$repo/tests/banana-sm64-shaders.c" "$c/gfx/gfx_cc.c" "$@" -lm -o "$run/shaders"
RGDS_SM64_VERTEX_STREAM=0 timeout 12 "$run/shaders"
RGDS_SM64_VERTEX_STREAM=1 timeout 12 "$run/shaders"
for panel in bottom top; do
    mkdir "$run/$panel"
    (cd "$run/$panel"; RGDS_SM64_OVERLAY=compact RGDS_MENU_PANEL="$panel" timeout 12 "$run/stack")
done
mkdir "$run/controller"
(cd "$run/controller"; RGDS_SM64_OVERLAY=compact RGDS_MENU_PANEL=bottom RGDS_TEST_VIRTUAL_PAD=1 timeout 12 "$run/stack")
"$compiler" -std=gnu11 -I"$common" "$repo/tests/banana-pcm-recovery.c" \
    "$common/rgds_pcm.c" -Wl,--wrap=SDL_OpenAudioDevice "$@" -o "$run/pcm"
SDL_AUDIODRIVER=dummy timeout 12 "$run/pcm"

for panel in bottom top; do
    mkdir "$run/rich-$panel"
    (cd "$run/rich-$panel"; RGDS_SM64_OVERLAY=miyoo RGDS_TEST_RICH=1 RGDS_MENU_PANEL="$panel" timeout 12 "$run/stack")
done

# A second process loads exactly the first rich-bottom run's preferences.
before=$(sha256sum "$run/rich-bottom/rgds-menu.cfg")
(cd "$run/rich-bottom"; RGDS_TEST_RELOAD=1 RGDS_MENU_PANEL=bottom timeout 12 "$run/stack")
test "$before" = "$(sha256sum "$run/rich-bottom/rgds-menu.cfg")"

# Native EEPROM round trip across two processes; injected rename failure.
"$compiler" -std=gnu11 -O2 -DRGDS_BANANAOS -D_LANGUAGE_C -DNON_MATCHING -DAVOID_UB \
    -DVERSION_US -DTARGET_LINUX -I"$p" -I"$p/include" -I"$p/src" \
    "$repo/tests/banana-sm64-eeprom.c" "$c/ultra_reimplementation.c" \
    -Wl,--wrap=rename -o "$run/eeprom"
mkdir "$run/eeprom-state"
(cd "$run/eeprom-state"; "$run/eeprom" write; "$run/eeprom" read)

mkdir "$run/basics"
(cd "$run/basics"; RGDS_SM64_OVERLAY=miyoo RGDS_TEST_BASICS=1 RGDS_MENU_PANEL=bottom timeout 12 "$run/stack")

# Actual single drawable, in addition to top overlay in the stacked drawable.
mkdir "$run/single"
(cd "$run/single"; RGDS_SM64_OVERLAY=miyoo RGDS_TEST_RICH=1 RGDS_TEST_SINGLE=1 RGDS_MENU_PANEL=top timeout 12 "$run/stack")
