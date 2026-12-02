# In-game menu for RG DS Plus native ports

This guide describes the shared BananaOS menu contract and the checks a port
must pass to use it. It is not a claim that the overlay, controller mapping,
suspend/resume or 60 FPS has been verified on the handheld. See
[NATIVE-PORT-CHECKLIST.md](NATIVE-PORT-CHECKLIST.md) for the ordinary source
recipe, ABI and private staging checks.

## Super Mario 64: first adapter

The isolated `SM64-GLES-Menu-exp.sh` entry keeps its own `state/`, with
`rgds-menu.cfg` separate from its ordinary game saves. F+START pauses or
closes the port menu. D-pad moves, physical A or START selects, and physical
B goes back. In SM64 gameplay, the left analog stick moves Mario, the
D-pad drives the original C-button camera, physical A jumps and B
attacks. The right analog stick is ignored by that camera. Releasing
menu navigation buttons before gameplay prevents stray actions.
Keyboard fallback: Esc opens/closes, arrows move, Space/Enter
select, Backspace goes back. The FPS row switches at a frame boundary;
the setting and optional HUD persist per port. A `RGDS_SM64_FPS=30` or `60`
startup override does not save itself; choosing a setting in the menu does.
The HUD reports **completed SDL swaps/s** and worst interval in its sample,
not display flips, unique frames or GPU activity.

The stock 0.5.3.6 [input contract][banana-input] documents physical F as
evdev `BTN_MODE`. The SM64 adapter queries BTN_MODE and BTN_START together
on its selected SDL pad's event device, without grabbing it or modifying
system settings. When unavailable it uses SDL GUIDE; an explicit
`RGDS_MENU_F_BUTTON=back|guide|misc1` selects the mapped SDL alternative.
F alone never exits. Hold F before pressing START. Both orders work when
detected before the next game tick; a START already sent to the game can
still open the original game pause screen.

On the stacked drawable, the last frame stays on top, the menu uses the
lower panel, and the top gets a small close hint. As noted in
[RGDS64 issue #5][issue-5], BananaOS Ports starts in one-panel mode.
The shared staged `rgds-panels.sh` helper restores only the panel
specified by BananaOS's [one-panel marker][banana-one-panel]. It uses the
same lifecycle as the tested [Zelda3 launcher][zelda-launcher], with no
second SDL window or second DRM master. It removes the marker after a
successful power-on so bananad does not darken the panel again on wake.
The launcher automatically uses the top overlay if the handoff fails,
and `RGDS_MENU_PANEL=top` explicitly retains single-panel mode.
The renderer does not manage brightness, suspend, touch, clocks or snapshots.
Verify both panels and a lid-close/wake on the actual device.

## What to keep from the Miyoo64 menu

The pinned Miyoo64 [menu implementation][miyoo-menu] has Resume, Save State,
Load State, Controls and Exit. It draws a small, dimmed overlay over the last
frame, supports directional selection and confirmations, and can render its
zones without a game for visual checks. Its README lists the core menu but
omits Controls. Use the implementation, not the older menu header comment,
when comparing behavior.

| Donor feature | RG DS Plus decision |
| --- | --- |
| Dimmed game, compact type, clear focus and short status notices | Keep the interaction and look; draw using the port's existing SDL2/GLES pipeline and a small bitmap font. Do not read pixels back from the GPU on every menu frame. |
| D-pad, A/Start to confirm, B to go back; confirmed Exit | Keep. Use F+START to open or close; F alone must not exit. Return selected controls to normal behavior after releasing the menu buttons. |
| Controls and remapping | Show the actual per-port mapping first. Remapping is opt-in and belongs to the port's input profile, not an assumed common N64 layout or Miyoo key map. Never allow ordinary remapping to make the system menu inaccessible. |
| Save/Load State, numbered slots, sleep autosave and launch-time Resume/New Game | Omit by default. They are memory snapshots, not the game's normal save system. Keep native saves and provide a separate capability only if the port has a compatible snapshot backend. |
| SDL 1.2 surfaces, Miyoo-specific evdev keycodes, software framebuffer capture, stock launcher scripts, per-Miyoo sleep/power, clock, MI_GFX and worker tuning | Do not port. Reuse BananaOS SDL2, the existing GLES context, and the system's own power, volume, brightness and clocks. |

## Integration contract

1. **Separate menu state from the game.** The shared menu owns open/closed,
   selection, confirmation, and generic actions. Give it normalized input
   edges and expose a read-only view to the active renderer. Keep SDL,
   native save formats, per-game bindings, settings paths, renderer details,
   and optional capabilities in the port/platform layers. Use per-port
   callbacks for applying frame rate, toggling performance HUD, listing
   controls, pausing/resuming, and requesting orderly exit. Do not expose
   unsupported items as if they worked.
2. **Normalize F and START before gameplay sees them.** Confirm on the RG DS
   Plus which SDL GameController event F generates; the old SDL BACK-to-exit
   binding is not proof of the physical mapping. Remove direct F exit.
   Trigger a chord once when both buttons are down, in either press order.
   Suppress its START edge and any repeat until the relevant buttons are
   released; process/drain current local events before feeding the game.
   Ordinary START must still pause the game. If one game requires full
   reverse-order acceptance across gameplay ticks, measure latency before
   adding a short START grace period.
   Reset held state on hotplug, focus loss or suspend. Controller button
   names are logical; publish only the physical labels checked on the device.
3. **Pause game updates, not the platform loop.** On opening, stop game
   simulation, gameplay input and mixer production at a consistent frame
   boundary. Pause/drain the audio through the backend's supported path;
   do not allow stale queued audio, duplicate mixer ticks or a silent device
   reopen on each menu frame. Keep SDL events and presentation alive. On
   resume reset scheduler deadlines, timing fractional remainder and affected
   input edges so the pause is not treated as game time or a missed frame.
   Confirmed exit returns through normal cleanup, including save handling.
4. **Present through the existing renderer.** Draw on the active game panel
   or an already-owned companion panel, respecting its viewport and input legend. Retain the
   last game color target if the backend can do so safely. Draw the menu in
   an existing render pass or a final overlay pass owned by the same SDL/GL
   thread. Restore or explicitly re-establish GL state (viewport, scissor,
   blend, depth, texture and framebuffer) on the next frame. Do not open a
   second DRM owner or assume that the unused panel can be opened without
   cooperation from BananaOS. Keep pause-menu presents out of gameplay FPS
   aggregates (or label/tag them separately).
5. **Persist only settings.** Store small validated per-port options in a
   writable configuration path separate from ROM/data/save files. Persist
   30/60 mode only on ports supporting both; expose the performance HUD
   independently. A temporary environment/launcher override is useful for
   A/B testing; document precedence and avoid overwriting the saved
   preference just because an override was supplied. Handle malformed or old
   settings with defaults; write through a temporary file and rename it in
   the same directory. A settings-write failure should not prevent play.
6. **Do not fake sensor data.** FPS is measured presentation cadence, not
   simulation Hz. GL render duration and swap wait do not equal GPU
   utilization. If firmware does not provide a readable, interpretable GPU
   counter, show unavailable rather than 0%. The HUD is optional; compare
   perf captures with it both off and on.

## Port-specific gates

- **Super Mario 64:** keep the US game's 30 Hz simulation and audio even
  when presenting 60 FPS. The experimental path draws interpolated and
  current poses from the same tick, not a second simulation step. Apply
  30/60 only at a safe tick boundary; reset frame pacing when toggled.
  In 30 mode show current poses. Check dialog, title/level transitions,
  camera cuts, HUD, shadows, particles and moving platforms in both modes.
  Its PC frontend saves through its native EEPROM-backed file
  (`sm64_save_file.bin` in the donor PC path); Miyoo's handheld
  `eeprom.bin` and its pause-menu snapshot are different paths. Keep an
  isolated test package and verify the installed build's actual save path
  and reload behavior rather than copying or renaming save files blindly.
- **Mario Kart 64:** the native SDL2 compile gate does not yet prove a
  running AArch64 game. Resolve its ELF32 asset relocation/cache first,
  then verify original game-menu, controller, one race, multiplayer/second
  controller handling where supported, and its native progress save.
  Measure game tick timing before enabling a frame-rate option; don't reuse
  SM64 pose/command patches. Establish a single input owner for each gamepad
  before intercepting the menu chord.
- **Ocarina of Time / Star Fox 64 / F-Zero X:** reuse normalized menu
  actions and the shell only after each port establishes its own ABI,
  renderer, timing, save ownership and input baseline. Install the menu
  above the native input/update boundary, not the ARM32/Miyoo video or
  suspend hooks. Keep a 30/60 selector hidden if the port uses a different
  cadence or can't present a second visual frame without changing gameplay.

### Snapshot backends (future, opt-in)

A native save is designed by the game for portable progress. A process
memory image is not: the [Miyoo snapshot code][miyoo-state] explicitly ties
images to the exact executable, fixed section addresses and function
pointers, and its header records addresses in 32-bit fields. Do not import,
automatically load, or overwrite these images on AArch64. An optional later
backend should serialize explicit game state at a safe simulation boundary,
version the format, identify the game/data/compatible build, and validate
sizes, version and integrity before mutating runtime state. Prefer stable
IDs/offsets to pointers. Never serialize raw SDL/GL/audio or kernel handles;
rebuild such resources. Write snapshots atomically, keep them distinct from
native saves, and leave failure paths and old images intact. Suspend itself
is an OS event, not authorization to add a snapshot feature.

## Verification gates

`sh tests/banana-panels.sh` checks the native marker handoff with a local
fixture. It verifies missing/invalid markers, a missing panel target and
successful restore. It does not exercise real backlight sysfs.
`tools/test-banana-menu.sh` runs the portable input/layout/config checks.
Pass a freshly prepared SM64 work directory to also compile the real
platform adapter on a Linux host with SDL2/GLES and run the stacked-drawable
checks with software Mesa and dummy audio. The smoke test uses synthetic
frames and injected keyboard input. It validates top/bottom rendering,
paused ticks, inputs not leaking on resume, switching to 30, a visible
persisted HUD, exit confirmation, and separate PCM retry/pause tests.
It does not exercise evdev, physical backlights, real speakers or the game.
The ARM64 sweep is **227 compiled C units, 68 ROM-generated asset blockers,
no other failures**, and a linked but unexecuted SDL/GLES/PCM platform probe.

- **Host, no ROM:** test chord in both press orders, held/repeated events,
  partial release/re-press, F alone, START alone, back/cancel, confirmation
  and quit callbacks, hotplug/losing focus, unsupported capability entries,
  and invalid/missing settings. Exercise menu views through a fake renderer
  or headless capture (if supported). Cross-compile the shared C code and
  each adapter for AArch64; compilation is not a runtime test.
- **RG DS Plus, private build:** enter actual gameplay from a separate
  BananaOS Ports entry. Record build ID, OS version, SDL F mapping, and
  whether a native save and old installation were left intact. Verify F
  alone doesn't quit, START alone still pauses, both chord orders work,
  one held chord doesn't reopen, controls match the labels and Exit requires
  confirmation. Test open/resume during title, hub and a playable stage,
  then across suspend/resume or a reconnect. Confirm the scene does not
  progress while paused; audio and gameplay inputs recover after resume.
  Make a native game save, exit cleanly, relaunch and verify the reload.
- **RG DS Plus, cadence:** in each mode, compare comparable sessions with
  HUD off and optionally on. Measure actual swap/present cadence and p95/p99
  frame interval (about 16.67 ms nominal at 60 FPS), rendered and simulated
  rates, frame drops, audio/minimal glitch evidence and firmware/GPU counter
  availability. Capture a gameplay clip and telemetry for reproducible
  problems. No ROM, derived assets, native saves or executable in public
  logs/attachments. Any later scheduled device check should report only
  what an authorized hardware session actually verified.

[miyoo-menu]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64/port/kit/platform/miyoo_menu.c
[miyoo-state]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64/port/kit/platform/savestate.c

[issue-5]: https://github.com/Luiz-Wendland/rgds64/issues/5
[banana-input]: https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/docs/EMULATORS.md

[banana-one-panel]: https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/system/rootfs/usr/libexec/banana/one-panel
[zelda-launcher]: https://github.com/Luiz-Wendland/zelda3-rgds/blob/2400d086412e062d6963b5cace9bd14265c5c6bd/packaging/bananaos/Zelda3.sh

### Title-specific descriptions

The SM64 adapter adds a two-line context area below the selected row, a classic
controls page, and a reminder to use the game's normal save before exiting.
The display-rate row distinguishes 30 FPS original presentation from 60 FPS
interpolation; either keeps the 30 Hz game update. The performance HUD describes
swaps and the worst swap interval, not unique frames. The shared draw helper
has no knowledge of Mario, Zelda, camera policy, save formats, or simulation
rate. Existing users of the compact menu do not need to opt in. This change
does not add save-state or fast-forward support.

The SM64 Video page offers sharp/smooth output and fit-4:3/integer scaling.
These apply immediately at the final GLES blit; they do not alter texture
sampling inside the game, the 320x240 render target, or the simulation.
Integer mode falls back to aspect fit if the target panel is smaller than
one source frame. Previous settings files are accepted; the optional RGDSV1 line preserves
backward compatibility with the original FPS/HUD record. Save states, full remapping and Mario-specific gameplay assists
are separate capabilities, not inactive menu entries.

UI reference: [OoT Miyoo Mini's options menu][oot-miyoo-options] for grouping
and per-option descriptions; [sm64ex][sm64ex-options] and [OMM][omm-options]
for comparison of presentation, control and scaling options. These references
do not imply that their code, camera behavior, or gameplay changes were ported.

[oot-miyoo-options]: https://github.com/cacuracaptors/oot-miyoomini#in-game-options-menu-menustart
[sm64ex-options]: https://github.com/sm64pc/sm64ex
[omm-options]: https://github.com/PeachyPeachSM64/sm64ex-omm/blob/master/options.md

### Mario red skin (default in the experimental build)

This replaces the compact card with a port of the original OoT Miyoo layout.
The same 640×480 canvas, DejaVu raster tables, pill tabs, rounded list, button
hints, focus animation and expanding help are drawn in Mario red (dark and
light). On RG DS Plus the canvas is shown on the lower panel and the upper
panel keeps the frozen game. On opening, the adapter reads the existing GLES
game target once and dims it for the menu backdrop. It never reads back per
frame. Rendering and input stay on the existing SDL/GLES thread.

Navigation: F+START opens/closes; L/R switch tabs; D-pad selects or adjusts;
A changes or confirms; B or START closes. Keyboard: Page Up/Down switches
tabs. Ordinary gameplay keeps the original stick and digital C-button map.
`RGDS_SM64_OVERLAY=compact` is the rollback switch. Language is English in
this build. General and Graphics are live; Controls is a reference page.
Save/Load use the original 10-slot visuals but are disabled until a native
Mario state backend is verified. Enhance/Fixes/Cheats are reserved pages
with no actions; no OnionOS update function was copied.

Reference comparison for an existing checkout of OoT Miyoo pinned to
`2a7f3799fc56d76db6587f0770b2585de25bf8a5`:

```sh
D=/path/to/oot-miyoomini/port/miyoo
cc -std=gnu99 -I"$D" -Iports/common -x c tests/oot-skin-parity.c \
   ports/common/rgds_oot_skin.inc "$D/menu_miyoo.c" -lm -o /tmp/oot-skin-parity
/tmp/oot-skin-parity
```

The comparison uses the original colors and the same synthetic backdrop,
normalizes the Miyoo's 180° framebuffer rotation, and checks Save/Load
list, scroll, thumbnail placeholder and footer pixels. The custom help
text for unavailable actions is excluded. This is not evidence of gameplay
or of the physical panels. See [the retained credits and licenses](../ports/common/rgds_oot_skin.NOTICE.md).

### SM64 retro display extension

The red original-layout overlay from f2dc3ca is retained, including the
compact fallback, shared SDL controller owner, and launch/session guard.
The Graphics tab adds Off, Scanlines and CRT (RGB aperture mask), with
Low/Medium/High strength. There is no LCD Grid. The GLES3 single-pass shader
uses one source texture lookup and an analytic 240-line reference grid.
It replaces only the game-plane blit; the menu, panel handoff, simulation,
audio, and native save backend are unchanged. Off uses the existing blit.
The independent RGDSCRT1 record defaults to Off / Medium; existing config
records stay readable. Conceptual reference: [zfast-crt](https://github.com/libretro/glsl-shaders/blob/master/crt/shaders/zfast_crt.glsl), no copied shader code.

The native-retro-postfx fixture checks synthetic pixels and GL state.
The menu regression checks persistence, wraparound and malformed mode 3.
The rich SDL smoke exercises the new settings. Physical panel quality,
GPU cost and all game scenes remain hardware validation gates.

### Basic runtime controls candidate

Fast-forward is a session-only option in General: target twice the original
simulation rate, draw current poses only, mute/clear PCM until disabled,
and reset the pacing clock on closing the menu. The normal 30/60 selection
is preserved. The 2x target is not guaranteed on the physical device.
Status panel (enabled by default, session toggle) uses the live HUD and
read-only course star flags. A cached 320x240 card is updated only on value
changes, blitted to the lower panel; the rich menu takes precedence. No
minimap, altered missions or other gameplay changes. Hardware comparison
and full build are pending.

### Native controller mapping candidate

Controls in the rich red overlay exposes twelve physical SDL controls,
including both triggers and D-pad directions, each mapped to an N64 button
or None. The original bindings and radial deadzone are the defaults. Left
stick movement remains independent, with a 10/15/20/25/30 percent threshold.
F+START and ordinary START remain reserved. The menu samples physical input
before gameplay remaps; release latching operates on physical identities,
including X/Y, so remapping cannot leak a different N64 action on close.
Settings are a separate atomic per-port rgds-sm64-controls.cfg. Rumble uses the original game's Rumble Pak event queue, advanced at two
VI updates per US game tick, with bounded SDL controller pulses and an
Off/Low/Medium/High setting. It is off by default and suppressed during
pause and fast-forward. Actual RG DS vibration capability remains to be
tested; an unsupported SDL controller stays silent.
The compact fallback retains its read-only controls screen.

### BananaOS sleep / termination contract

BananaOS bananad stops the game's process group before sleep (SIGSTOP) and
continues it after waking (SIGCONT). The native frontend registers signal
flags only and services them between complete simulation ticks; no I/O or
SDL calls in a signal handler. Resume clears stale PCM, resets timing,
clears keyboard and overlay repeat state, and requires neutral physical
input. The kernel owns sleep and panel power. SIGTERM exits cleanly at the
owner boundary; ordinary EEPROM writes use an atomic replace. A real
suspend-to-RAM/lid, audio route, GPU context and power-off recovery test
remains required. This is not an automatic save state implementation.

### Menu review: capability and input contracts

The SM64 rich overlay now exposes only General, Controls and Graphics.
Save/Load are omitted until a real snapshot provider exists; Enhance/Fixes/
Cheats are omitted because they do not provide runtime actions. The shared
OOT skin and its donor layout remain intact for other ports. General defaults reset all port settings,
never the original game's save. Switch Left=off, Right=on, A=toggle. Repeating
an already-selected value does not write an unchanged config to the SD card.
L/L2 and R/R2 have separate physical latches; the rich menu aliases triggers
to tab navigation without aliasing gameplay remaps. START and F+START remain
reserved. The synthetic controller test covers independent shoulder/trigger
release. Runtime flags are not persisted as if they were graphics preferences.

### Stability closure gates (69bd0ba device report)

A clean launch must log an actual PCM open and queue drain, followed by
audible game audio on the RG DS speakers and after F+START pause/resume.
A busy ALSA device is retried without changing the device route; a queue
drain is not evidence of physical sound. The host fixture injects EBUSY
and confirms immediate retry on explicit resume. The SDL test uses the
owner event loop, not callbacks running during SDL/GL teardown. Test both
stacked/top fallback and an actual single drawable. A passing host smoke
does not explain the reported local SIGSEGV 139; reproduce with a
backtrace if it recurs. Reopen the same isolated save and preferences on
the actual device; compare the same scene at 30 and 60, then separately
test CRT, fast-forward and rumble.

### Measured performance dashboard

Performance HUD works without RGDS_PERF=1; either option enables the same
one-second collector; only RGDS_PERF=1 writes continuous benchmark logs. The display separates completed
SDL swaps from completed game-loop iterations, with the selected targets
(30/30, 60/30 interpolated, or 60/60 fast-forward). These are not physical
panel flips or unique rendered poses. P95 and maximum use swap intervals;
the 48-interval graph marks the selected presentation budget, orange for
over 110%, red for over 150%. CPU is percent of one logical core (can exceed
100%); RSS is resident process memory. Panfrost fragment and vertex/tiler
counters are shown separately only when valid; missing counters say N/D.
Work is host time between start-frame and pacing, including simulation or
audio on the original pose; the historical log field fast3d_submit_ms
is kept for existing parsers, not a measurement of pure Fast3D or GPU time.
Setup, pace and swap are separate wall-clock spans. PCM frames are queue
depth, not sound audibility. Windows reset on pause/resume and mode changes.
No GL readback or forced GPU synchronization is added. Text/graph share a
cached CPU-drawn RGBA surface and upload only on status/measurement changes.
Lower screen is used when available, compact top card on fallback.

The dashboard fixture checks clipped drawing and interval graph colors in
both surface sizes. The SDL fixture distinguishes the modal menu from the
lower-screen HUD using the actual paused audio device rather than assuming
that any non-black lower panel is a menu.

The relaunch fixture starts a second SDL process with the first run's
settings and no FPS override, checks 30 FPS, integer scaling and the visible
HUD, and confirms the config checksum is unchanged. A separate ROM-free
fixture calls the real native EEPROM API in two processes, injects rename
failure, and verifies the prior 512-byte save survives. A malformed existing
EEPROM is not used as a zero-filled base for a partial write. These are
host persistence tests, not a playthrough or proof of SD-card durability.

### Maintenance baseline

45110e5 is the reference with successful public CI and private full ARM64
build. No gameplay feature or save format is changed by this maintenance
pass. SM64 uses one performance collector even when the dashboard fails;
the old per-swap HUD window and superseded N64-button mask are removed
from its adapter only. Shared clock helpers remain for other ports and
their regression tests. The SDL smoke now asserts a new measurement serial
on resume using the actual collector. It navigates only working tabs.

### Low-risk hot-path cleanup

The optional postprocess owns its program and sampler. Cache uniform and
sampler values across draws; on an unchanged viewport, mode, strength and
filter, skip four uniform and two sampler parameter calls per filtered
present. Do not skip the actual GL-state save/restore or change shader
output. The EGL fixture verifies repeated output and settings transitions.
PCM service returns the queue size it already sampled, removing redundant
queue queries from buffered() and play(). The post-submit observation,
retry, stall detection and pause semantics stay intact. No measured device
FPS or CPU improvement is claimed from the reduced call count alone.

### Fast3D housekeeping

Removed the donor's unused clock calls surrounding every nonempty triangle
flush, every texture-cache miss, and every gfx_run. The only consumers were
commented-out printf statements. The measured platform HUD remains the
supported timing path. No vertex arithmetic, draw order, texture-cache
keys, buffer streaming policy, interpolation or optimization flags changed.
Exact saved work: two clock reads per nonempty flush, two per import miss,
and two window timer calls per render. Actual CPU time saved needs hardware
A/B measurements; do not infer a percentage from static inspection.

### UI memory and transfer ownership

Reuse the 640x480 CPU page as raw pause-capture scratch and as bottom-up
RGBA upload storage after drawing the skin. The next redraw restores it
from the original background. Removes one 1,228,800-byte allocation
(1.171875 MiB) after first menu open; two retained CPU pages instead of three.
No new readback, no change to the overlay artwork or screenshot size. Both
cached UI textures use immutable GLES3 storage. A shared pixel-transfer
guard temporarily clears pack/unpack PBO and non-default pixel-store state
for host buffers and restores it afterwards; avoids interpreting CPU pointers
as PBO offsets. The status renderer writes one packed RGBA word per pixel.
Tests verify odd/even-sized in-place conversion, bounds, and actual GLES3
transfer-state restoration. This is a memory/correctness cleanup, not proof
of faster gameplay.

### Fast3D texture and batch maintenance

The native texture index replaces the donor's full-pool reset (which left
bucket pointers into recycled nodes) with bounded per-slot FIFO eviction,
never replacing the other active tile. Texture identity includes address,
format, size, loaded byte count, pitch and CI palette identity/content
fingerprint. Original texture data is assumed immutable, as in the donor;
this is not a general mutable RDRAM texture tracker. Identical repeated
texture commands no longer flush an otherwise compatible triangle batch.
Sampler/state changes still flush before modification. The index test drives
thousands of evictions with a deliberately tiny cache, verifies all chains
and ensures the protected tile survives. Device A/B and visual verification
of palette-heavy scenes remain mandatory.

### Experimental vertex streaming

RGDS_SM64_VERTEX_STREAM=1 enables an append-only 1 MiB VBO per render.
Each batch is aligned to its actual vertex stride and drawn at a matching
first vertex. Orphan at first batch and capacity wrap, never overwrite
in-flight ranges. Original glBufferData-per-batch remains default because
Mali/Panfrost allocation and upload behavior needs real A/B measurements.
A mixed-stride GLES3 fixture compares all rendered pixels against the donor
upload strategy. No shader inputs or draw order change.

### Pacing under load

SM64 reanchors its fractional deadline after a full missed presentation
period instead of keeping up to 250 ms of catch-up debt. A sub-frame delay
keeps the original phase. Sleep uses a relative nanosecond duration without
busy waiting, replacing truncation to whole SDL milliseconds. The shared
OOT pacing policy remains unchanged. The synthetic test covers late and
on-time deadlines, reset, and exact 20/25/30/60 Hz fractions. A blocking
SDL swap still depends on the BananaOS display backend; do not infer physical
vsync or flip counts from this software scheduler.

### Companion composition and dirty bands

Prepare the cached status surface before the compositor. Both planes are
blitted within one default-framebuffer ownership scope and a single swap;
no separate scissor query/bind sequence for the companion. No assumption
about previous back-buffer contents. With combined status/HUD, a game-only
change uploads rows 0..107 (138,240 bytes), a metric-only change uploads
108..224 (149,760 bytes), instead of 307,200 bytes for the full texture.
The compact HUD uploads only its 120 visible rows. Layout transitions
redraw the full visible surface. RGDS_SM64_SKIP_COVERED_CLEAR=1 is an A/B
experiment only: skip clear when ordinary blits provably cover the entire
output. Integer borders, missing lower plane, effects and fallback menus
retain the clear. Default keeps the tile driver's fast-clear path.

### Measurement overhead and A/B counters

HUD-only sampling avoids continuous SD-card benchmark writes and backs off
unavailable DRM counters for five seconds. Explicit RGDS_PERF=1 keeps full
one-second logs, now including render calls, submitted batches, triangles,
vertex bytes, cache hits/misses/reuses/evictions. Collect these renderer
counters only in trace mode; no additional timestamp per batch. The paired
comparison tool reports counters normalized per render and tick rate, with
unknown values omitted. Partial dashboard redraws are checked against a
complete redraw for pixel equality. Trace and HUD settings must match in
both A/B runs, along with scene, rate, resolution and firmware.

### Compiler optimization experiment

The default remains O2/Cortex-A55. Prepare a separate private worktree per
profile using tools/miyoo64-port.py --profile o3 (or o2-lto, o3-lto) before
prepare, preflight, build, stage and verify. The ROM-free tool accepts
--profile as well. The profile is hashed into the preparation identity,
so a mixed-profile build or stage cannot reuse another receipt. Each
profile uses the same ABI, original arithmetic flags and source revision;
no Ofast, fast-math, unsafe aliasing or relaxed floating-point behavior is
explicitly enabled. O3 and O2+LTO are separate experiments. Full compiler
validation and same-scene device comparison decide whether either becomes
the default. Compilation alone cannot establish gameplay parity.

The prepared-source Fast3D fixture includes the actual donor translation
unit (not a copy of its algorithm). Synthetic RGBA16 and CI4 inputs check
that duplicate texture commands preserve queued triangles, pitch changes
flush and upload, a protected bound tile survives repeated real imports,
and a changed TLUT at the same address refreshes decoded color. This is
ROM-free and does not demonstrate full-scene visual parity.

### Final renderer pass

Following vitaGL's layout-cache approach, each SM64 GLES shader owns one
VAO with its exact interleaved layout. Shader switches bind it instead of
disabling and re-enabling every attribute and restating all pointers.
The existing postprocess preserves VAO bindings. Context destruction
reclaims the shader and VAO objects. Shader error logs are bounded.
Following Arm's tiled-rendering guidance, the game depth attachment is
invalidated only at the end of a rendered pose, before presenting color.
The next game render clears depth. This does NOT apply to the RGDS64 OOT
renderer, which retains live/sampleable depth. RGDS_SM64_KEEP_DEPTH=1
restores the old store policy for A/B or driver regression isolation.
The prepared-source SDL/GLES fixture switches different shader layouts,
checks their real pixels, verifies color after depth discard and a fresh
depth-tested frame, under both upload strategies. No hardware gain assumed.

### Current BananaOS performance capture

The packaged launcher now records schema-2 summary metrics by default,
even when the HUD is off. state/benchmark.flag enables detailed trace
and requests GPU profiling. RGDS_PERF=0 disables recording explicitly.
This supersedes older trace-only logging instructions. See
[PORT-PERF-AB.md](PORT-PERF-AB.md) for the release-specific protocol.
