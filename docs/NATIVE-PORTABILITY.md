# RGDS64 native portability

This branch joins the latest v4 OoT renderer (4a051de) with the SM64 recipe
and platform code from experimental/sm64-rgds-menu. It deliberately does not
merge the older renderer revisions from that branch. The isolated SM64 60 Hz
baseline remains available for hardware A/B tests.

## One platform, separate game adapters

| Layer | Shared implementation | Game-specific responsibility |
| --- | --- | --- |
| SDK | tools/banana-sdk.sh; pinned BananaOS 0.5.3.6 / Cortex-A55 | Link profile and additional static archives |
| Platform state | RGDS64::platform, ports/common | Actual game pause/resume and input mapping |
| Frame timing | Shared fractional presentation clock and completed-swap window | Simulation tick rate, interpolation, and time source |
| Device panels | Shared BananaOS Ports handoff and top-panel fallback | Existing renderer and actual per-panel layout |
| SDL services | RGDS64::platform_sdl, ports/common | Mixer rate, audio ownership and scheduler |
| Graphics | RGDS64 low-level GLES library | Fast3D interpreter, command ABI, assets and renderer ownership |
| SM64 | ports/miyoo64/sm64/port.json | Pinned donor, private ROM and patched build |
| OoT | RGDS64::oot_native plus the v4 worker | USA Rev 1.1 assets, native LP64 runtime and canonical VI |
| Storage | Separate per-port local settings and saves | Native game save format |

The menu source and layout are shared. The existing two-rate SM64 API
retains its default and RGDSM1 settings format. New games call
rgds_menu_init_modes with their supported targets (OoT: 20/30/60, default
20). Input is normalized to per-source snapshots. Draw through the same
rectangle callback, not a second display owner. F alone must never exit.
An adapter must actually stop simulation and audio before claiming pause.

The SM64 manifest automatically imports these same common files into its
private prepared work tree. The SDL services are optional CMake targets for native consumers. The
SM64 adapter uses the shared presentation clock and HUD sample; 30 Hz
simulation remains independent from 60 Hz interpolated presentation. The
clock must be called once per presentation, only with timestamps from one
clock domain. Reset on pause/resume; switching the target rate or clock
frequency automatically reanchors. Feed completed gameplay swaps to its
HUD sampler, not duplicate source ticks, paused redraws or panel flips.

The companion-panel helper follows BananaOS's native marker as verified
against Zelda3; SM64 still owns one SDL/GLES stack and falls back to the
top panel if the handoff fails. Do not add it to an OoT launcher unless
that launcher actually presents a companion panel. See
[the menu guide](RGDS-PAUSE-MENU.md) for the installed-port checks.

The [OoT shared-platform branch](https://github.com/Luiz-Wendland/oot-rgds-test/tree/experimental/arm64-shared-platform)
uses the same F+START recognition and release latch in the optional private
ARM64 profile. Its native input, 20/30/60 presentations, audio and saves
are still game-specific; the existing worker and tested builds are unchanged.

The SM64 RG DS profile maps the left stick to movement and the D-pad to
the original N64 C buttons. The right stick does not feed camera input.
Physical A jumps, B attacks, and the menu masks held controls until release.
Non-BananaOS controller mappings are unchanged.

OoT's worker and in-process direct API are separate render routes. A
ROM-free direct test validates the API; it is not evidence that the game
has been linked and booted in that mode. The SM64 renderer is not replaced
with OoT's command decoder: they use different command and guest-memory
contracts.

## Acceptance order

1. Complete the private ARM64 OoT build in oot-rgds-test using its pinned
   renderer. Do not change the currently tested worker or the stable port.
2. Validate direct canonical rendering on x86_64 and AArch64 without ROMs;
   compile against the release SDK before an on-device attempt.
3. Integrate the direct renderer into a new OoT build profile. Audit
   duplicate donor symbols, the ELF static/guest ranges, game-thread
   synchronization and dynamic EGL/SDL ABI versus the current static game.
4. Wire the shared menu and PCM lifecycle only at a verified safe frame
   boundary. Preserve saves and the proven speaker route during A/B.
5. Implement safe native intermediate state isolation. Compare matched
   scenes against the v4 worker before enabling the direct 30/60 targets.
6. Keep each game recipe, assets and timing independent. Do not advertise
   an N64 game as portable simply because the common platform compiles.

The direct adapter currently targets trusted 16 MiB guest addresses and one
graphics-owner thread. It is not a general emulator core and does not
replace game-specific asset handling. The CI is ROM-free; keep generated
game binaries, ROMs, private data and saves out of published artifacts.

## Local transport batch

The new RGDS64::owner service serializes graphics operations in-process.
RGDS64::oot_local_shared exports a small versioned ELF ABI in
librgds64-oot-local.so.1; internal donor symbols are hidden. It owns the
Linux SDL/GBM video thread or a headless EGL context, and uses the same
SM64 menu drawing module. Only 20 FPS canonical rendering is offered.
The local VI mailbox retains the latest notification sequence, retries a
not-ready target, and does not present a changed generation without a new
VI notification. Statistics distinguish submitted presents, actual SDL
swaps, and menu redraws; none are physical panel flips.

The optional librgds64-oot-local-compat.a replaces zc_client.c for a native
OoT consumer and preserves its existing game-facing API. It uses a
single allocation fd for the initial guest RAM map only, with no child,
socket, graphics mirror, shared control pages or static scanning. Link
against the local DSO with the **dynamic AArch64 game profile**, not the
current static first-boot executable. Pass NULL instead of a worker
path, force 20 FPS, disable RGDS_ZC_SHARE_STATICS and FI capture/replay,
and keep CPU/Gfx ownership barriers. The DSO must stay loaded until all
game/VI threads are quiescent. Do not dlopen a second libc/SDL stack into
the existing statically linked executable. Keep the v4 worker build as
the separate recovery profile. No native game binary is published.

The single build batch tests the actual synthetic display lists with both
the low-level and compatible v4 interfaces, the shared menu, multiple
producer threads, the SDL window and intentionally conflicting gx_ symbols.
The BananaOS package includes the native DSO, compatibility archive and
headers with checksum and ELF ABI audit. The cross package check validates
CPU fixtures and loader dependencies, not actual Mali gameplay. The
game-side dynamic link/stage profile and physical boot are separate
integration gates; do not report the local backend as playable before them.

## Native runtime consolidation

The new `experimental/native-runtime` branch keeps the v4 and ABI 1
compatibility entry points but adds a direct menu view in ELF symbol
version RGDS64_LOCAL_2. The native game no longer needs a compatibility
client to allocate memory or call graphics. The old DSO SONAME remains
stable; ABI 1 configuration and statistics structs are unchanged.

The shared platform now owns private fixed-memory allocation, Linux
mapping snapshots, panel aspect-fit, SDL/GLES lifecycle, owner-thread
mailbox wakeups and the presentation clock/host swap window used by
SM64. The snapshot checks public render/read/write ranges; it assumes
trusted nested donor display-list pointers and stable mappings. No
full Fast3D memory sandbox is claimed. RGDS_NATIVE_PACE=1 optionally
limits burst swaps on the window path with interval 0. Default is off:
the native game's VI already supplies cadence and hardware needs A/B.
The new menu view draws the full shared menu, confirmation, help and
optional host-swap HUD. Only canonical 20 FPS is advertised for OoT.
It blocks game input; it is not a true pause.

`tools/rgds_sdk.py` is shared by the existing SM64 Makefile recipe and
the new manifest-driven `tools/native-library-package.py` recipe.
Build only the DSO with the already-prepared release SDK:
```sh
python3 tools/native-library-package.py oot-local "$OOT_MIYOO_PINNED" "$BANANA_SDK" "$PRIVATE/oot-local-dso"
```
The SDK is not rebuilt or edited. The shared library link uses explicit
firmware search paths; the artifact contains the pinned source receipt,
SDK provenance, headers and hashes. The SM64 renderer/PCM implementation
itself is not replaced. The new generic helpers are available for other
ports without binding them to OoT's guest address model.
