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
  stacked drawable. SDL supplies input and audio. There is no game-loop
  interpolation or requirement to use X11. This source route has not yet
  produced a linked game or a device-confirmed boot.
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
```

For compile-only work, preflight also accepts `--compiler` and `--headers` instead\nof an SDK. It compiles six AArch64 objects; it never links or runs the game.\n\nThe SDK is the release-derived BananaOS SDK made by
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

After a successful private build, copy the staged `SM64-GLES-exp.sh`
and `sm64-gles-exp/` to the Ports folder as a **new** entry, never on top of
an existing installation. The launcher keeps config and saves in its own
`state/` and records `run.log`. On first acceptance, confirm the title screen,
movement into a level, audio, and clean exit using Escape or controller
Back (when mapped). No device install has been performed.

## Verified on December 2, 2026

The recipe prepared a fresh tree from the pinned Miyoo64 commit. The six
platform/frontend C units compiled into AArch64 objects with the pinned
Bootlin compiler, SDL 2.32.10 and Mesa headers. A separate link probe
containing the actual SDL/GBM platform translation unit linked against
BananaOS 0.5.3.6's SDL2 and GLES libraries with no embedded library
search path. The probe was not executed. This verifies the front-end
compile and platform symbol link, not the complete game. The full build
still gates on the user's local USA ROM, with no shared binary to stage.

The broader ROM-free sweep generated non-ROM text/level headers, then
compiled **223 of 291** C translation units into AArch64 objects.
The remaining **68** stopped on missing generated asset includes; there
were no other compiler failures in that sweep. A separate host run
initialized the adapted GLES backend, compiled 12 representative
SM64 startup shaders and swapped a frame via SDL offscreen with software
Mesa. This does not exercise the real game's draw lists, audio, controls,
BananaOS scanout or hardware performance.

## Recipe for another game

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
check `sm64-gles-exp/run.log` for `[rgds-audio]`: open/retry messages,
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
The diagnostic is opt-in log output, not an on-screen overlay. The game
logic and rendering rate have not been changed.
