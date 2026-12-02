# Miyoo64 source ports to BananaOS ARM64

Super Mario 64 is the first recipe. This is **source recompilation**:
a pinned source checkout plus per-game patches, built with an AArch64
compiler. It cannot translate an existing ARM32 executable or produce a
port from a ROM alone.

## Super Mario 64: two different GPU paths

- **Native first-boot candidate:** the recipe uses SM64's native PC frontend
  and its full Fast3D shader backend, adapted from desktop GL/GLX to
  SDL2/EGL/GLES on BananaOS. It preserves the game loop and renders at
  320x240, then blits to the top panel of the known RG DS Plus 1024x1536
  stacked drawable. SDL supplies input and audio; there is no X11 requirement.
  Here, the experimental 60 FPS mode inserts one interpolated visual frame
  between original 30 Hz game ticks. This revised recipe has not been linked
  or run as a full game. The 30 FPS reference branch is unchanged.
- **RGDS64 renderer:** the separate handheld frontend adapter understands the
  packed Miyoo vertices, two handheld texture formats and resident color/depth
  targets. It is not wired into the game above. Its ROM-free exerciser remains
  available with `-DRG64_BUILD_SM64_HANDHELD_SMOKE=ON`. Do not use it as
  gameplay or performance evidence. The native GLES source port should serve
  as a baseline before substituting the RGDS64 renderer.

## Private build and staging

Use a local [Miyoo64 checkout](https://github.com/mr-finster/miyoo64/tree/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64)
that contains the pinned commit. Run from RGDS64:

```sh
python3 tools/miyoo64-port.py prepare sm64 /path/to/miyoo64 /tmp/sm64-private
sh /tmp/sm64-private/super-mario-64/tools/decomp_data.sh
# Optional: check the platform/frontend units before providing a ROM.
python3 tools/miyoo64-port.py preflight sm64 /tmp/sm64-private --sdk /path/to/banana-sdk
# Optional: compile all available C units and link the platform, still without ROM.
python3 tools/miyoo64-romfree.py sm64 /tmp/sm64-private /path/to/banana-sdk /tmp/sm64-romfree.json
# Copy your own unmodified USA ROM to:
# /tmp/sm64-private/super-mario-64/port/baserom.us.z64
python3 tools/miyoo64-port.py build sm64 /tmp/sm64-private /path/to/banana-sdk
python3 tools/miyoo64-port.py stage sm64 /tmp/sm64-private /tmp/sm64-ports-private
python3 tools/miyoo64-port.py verify sm64 /tmp/sm64-ports-private --sdk /path/to/banana-sdk --work /tmp/sm64-private
```

For compile-only work, preflight also accepts `--compiler` and `--headers` instead
of an SDK. It compiles the frontend/graphics/audio units; it never links or runs the game.

The SDK is the release-derived BananaOS SDK made by
`tools/banana-sdk.sh DOWNLOAD_DIR SDK_DIR`, which requires the pinned
firmware/toolchain downloads and extraction utilities. For linking and preflight,
use `RG64_SDK_RUNTIME_ONLY=1 bash tools/banana-sdk.sh DOWNLOAD_DIR SDK_DIR`
to extract just the matching library directories, without sudo. The driver checks
the ROM revision locally, reads the SDK paths without evaluating CMake,
keeps host asset tools separate from the cross compiler, and refuses a
non-AArch64 or RPATH-bearing result. Staging requires the matching build
receipt. The desktop-derived executable embeds assets produced by the
local build: keep the executable, extracted game data, ROM and private
staging output off GitHub and CI.

After a successful private build, copy the staged `SM64-GLES-Menu-exp.sh`
and `sm64-gles-menu-exp/` to the Ports folder as a **new** entry, never on top of
an existing installation. The launcher keeps config and saves in its own
`state/` and records `run.log`. On first acceptance, confirm the title screen,
movement into a level, audio, and clean exit through the confirmed Exit row.
This menu recipe has not been installed on a device. See the [pause menu
guide](RGDS-PAUSE-MENU.md) for F+START, keyboard fallback and panel selection.

## Experimental 60 FPS and verification

The display-list interpolation is adapted from
[sm64-port's 60 FPS enhancement](https://github.com/sm64-port/sm64-port/blob/2b17d08/enhancements/60fps.patch).
It interpolates transforms, the camera, and effects, and presents the
intermediate state followed by the current state. It does not run movement,
physics, input simulation or audio mixing twice. The BananaOS path schedules
each completed frame against a 60 Hz software deadline. Set
`RGDS_SM64_FPS=30` **before launching** for one current-pose render per tick.
In the menu-enabled build, F+START also lets you switch without a restart.
Keep the original 30 FPS build for A/B testing,
because this mode still uses code from the interpolation patch.

A fresh ROM-free preparation compiled **225** AArch64 C units. The remaining
**68** need generated game assets; there were no other compiler failures.
The unexecuted SDL2/GLES probe linked to the BananaOS 0.5.3.6 runtime. Its
AArch64 loader and all ten ELF objects in its dependency chain (including
the loader and not counting the probe) passed the architecture check;
none had RPATH/RUNPATH. Build now repeats the check on the **game** ELF
before generating the build receipt. The check covers the loader and
declared shared libraries, not drivers or plugins opened at runtime.

For device testing, compare 30 and 60 using the same view, then capture motion
during a level, a camera turn, a warp and a transition. Check for fewer visible
duplicates rather than relying on the swap count, compare game speed and
audio, and record p95/max frame intervals. At 60, 16.67 ms is the target, not
a benchmark result. An earlier build reached the device; this exact candidate
has no linked game, playback or stable-60 result yet.

## Recipe for another game

See [issue #5](https://github.com/Luiz-Wendland/rgds64/issues/5) for the
source-port matrix and working hardware references. The
[extras audit](MIYOO64-EXTRAS-AUDIT.md) records reusable features and
game-specific limits across all 15 donors. Keep simulation, native saves
and guest ABI in each game; share the platform pieces that already pass
the same tests across games. Preserve the known-working renderer until a
replacement has comparable hardware evidence.

Add `ports/miyoo64/<game>/port.json` and recipe-local patches. Pin the exact
upstream commit, build subdirectory, target, input revision and acceptance
steps. The common driver prepares an isolated source tree, applies the
ordered patches, validates the SDK and input, runs a supported build driver,
checks the ELF and stages a private Ports entry. Only the Makefile-based
driver is implemented. Add another driver only when a donor needs it.

Keep game-specific differences in its recipe and patches: compiler/ABI
assumptions, asset preparation, renderer dialect, save layout, input and
audio. For a handheld graphics adapter, audit the **handheld** API header,
not the desktop header: at the pinned revision SM64 and MK64 both carry the
texture type in the handheld upload callback. The handheld vertex length
is bytes, whereas the desktop callback receives a float count. Do not
cast those formats or run the N64 combiner again on already-combined
handheld colors. Start a second recipe only after the first reaches
gameplay. Keep code, licenses and credits reviewable; never push ROM-derived
data, executable output from this build, saves or raw traces.

The roadmap separates source/ABI checks, correct local link, actual game
boot and verified play on hardware. None substitutes for the next gate.

## Native audio on BananaOS

The SM64 recipe installs the shared queued-PCM module during `prepare`;
no separate helper is copied at staging. The compiled game mixer still
produces S16LE stereo at 32 kHz. SDL uses BananaOS's native ALSA
`default` route and handles any required output format conversion.
This follows the route used by the Zelda ARM64 audio helper without
needing its ARM32 bridge, Miyoo MI_AO, fixed card number, or a global mixer
change. It keeps the backend active if the device is briefly busy or if
the queue stops draining, then retries with bounded cadence.

The launcher preserves its environment. Start with the default route.
If audio is still silent, set `RGDS_AUDIO_TRACE=1` for a short run and
check `sm64-gles-menu-exp/run.log` for `[rgds-audio]`: open/retry messages,
PCM peak, queued frames, and recovery attempts. A nonzero peak with a
draining queue does not certify audible speaker output. A zero peak in
a scene with music can point upstream of SDL. Only override routing
with `RGDS_AUDIO_DEVICE` after identifying the correct ALSA PCM on the
actual device; do not assume a portable `hw:N,0`.

Recovery was exercised with SDL dummy output on a PC, and the helper
linked as AArch64 against the official SDL2 DSO. The reported silent
speaker symptom has not been reproduced or verified fixed on the RG DS.
The recipe changed, so make a fresh private prepared directory; keep the
original ROM outside source control. If updating an existing experimental
install later, preserve its `state/`.

## First device build and timing

[Issue #4](https://github.com/Luiz-Wendland/rgds64/issues/4#issuecomment-7333087259)
records a private build of the earlier recipe: ELF64 AArch64, native
SDL2/GLES, no RPATH/RUNPATH and a launch through Ports. The two source
fixes from that report (host armips's `<cstdint>` and the AArch64 C++
link driver) are applied by `prepare` now. The recorded ALSA error was
an open-time busy device on a pre-recovery build; that log is not
evidence of an in-game dropout or a retest of the new audio module.

For a short, controlled run, start with `RGDS_AUDIO_TRACE=1 RGDS_PERF=1`.
The existing launcher inherits these variables. `run.log` will have
`[rgds-perf] scene` markers and one-second samples including completed SDL
swap rate, interval p95/max, Fast3D submission, pacing, present setup,
swap wait, process CPU as a percentage of one core, and queued audio.
The `swap_fps` estimate counts completed swaps, not panel flips, and the
submission time is host time, not a GPU timer. GPU fragment and
vertex/tiler percentages are read separately from Panfrost fdinfo only
when the counters advance for a single DRM client; otherwise `gpu=N/D`.
This code never enables profiling or writes sysfs. See
[the Panfrost kernel documentation](https://www.kernel.org/doc/html/next/gpu/panfrost.html).
Detailed diagnostics remain opt-in logs. The optional menu HUD uses a
separate lightweight sampler for swaps/s and maximum frame interval.
