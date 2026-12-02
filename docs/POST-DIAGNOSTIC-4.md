# Post-diagnostic 4: renderer fidelity, telemetry and interpolation

## GPU metrics
Panfrost's upstream kernel documentation explicitly describes disabled-by-default
job profiling: https://docs.kernel.org/gpu/panfrost.html . The opt-in
`RG64_ZC_PANFROST_PROFILE=1` attempts the documented single-GPU sysfs knob, logs
availability and restores the initial state during normal cleanup. If the
process is killed before cleanup, inspect the knob and restore it manually
only if this session changed it. This is a diagnostic setting, not a clock or
firmware change; avoid concurrent profilers. The kernel must expose and
permit the interface. If neither devfreq load nor fdinfo engine counters
are available the HUD still shows N/A. A client-engine maximum is not
whole-GPU load; zero unprofiled counters are not utilization measurements.
The per-engine lines in the log support comparing fragment and vertex/tiler
activity. Do not infer utilization from frequency.

## Fidelity
The pinned Miyoo donor's `gfx_tri.c` evaluates two-cycle fog in the blender
after the final combiner. The adapter now recognizes the common fog/SHade
alpha + input selector pair, and implements the donor's top-left screen
Bayer alpha test. Synthetic shader checks exercise both. The remaining
framebuffer-dependent blender, exact N64 coverage, Z14 quantization and
presentation races are not solved by this change. Toggle
`RG64_ZC_LEGACY_BLEND=1` for a single-variable comparison in live gameplay.

## Frame interpolation
`rgds64-oot-replay --interpolation FRAME.fi FRAME.cap OUT.ppm` substitutes
matrices, skinned vertices, tile scroll and 2D commands through the pinned
donor's existing lookup hooks. The private little-endian RFI1 sidecar has
fixed addresses and bounds; it is identical across ARMHF and AArch64.
It must match the exact captured task (matching DL address alone cannot
prove frame identity). The replay starts from its own captured RAM and
RDP state, so does not mutate live game state. The CI fixture demonstrates
a changed rendered primitive, not a live 30/60 FPS mode.
Do not replay a live task multiple times against the canonical RDP targets:
CPU depth queries, texture copies, pause portrait, TMEM and VI generation
must remain canonical. The next gate is an isolated scratch render and
paced presentation queue, validated against canonical gameplay. 30/60 Hz
presentation keeps 20 Hz game simulation; benchmark missed deadlines and
latency, not a duplicated-swap counter.

## Donor research and import policy
- https://github.com/cacuracaptors/oot-miyoomini : current interpreter and
  interpolation recorder; reuse the four existing lookup hooks first.
- https://github.com/Andresac90/OOT-64-3DS-Port : native transform
  interpolation and raw vertex/command replay; compare its state-diff
  validation and render-thread design. Its Citro3D backend is not GLES and
  its ROM revision differs; no direct runtime drop-in.
- https://github.com/HarbourMasters/libultraship and
  https://github.com/HarbourMasters/Shipwright : native Fast3D, resource
  lifetime and interpolation references; the game command/address and OTR
  resource models differ from this port. Review licenses per file.
- https://github.com/Emill/n64-fast3d-engine : renderer interface reference.
  Its source-only redistribution terms rule out blindly vendoring into our
  distributed worker.
- https://github.com/mr-finster/miyoo64 and
  https://github.com/sm64-port/sm64-port : low-end native rendering and
  vertex batching; existing miyoo64 adapter is the natural reuse boundary.
- https://github.com/gonetz/GLideN64 : mature HLE graphics plugin, useful
  reference for framebuffer, depth, blender, and fog behavior. It expects
  emulator interfaces rather than our native guest-memory contract.
- https://github.com/rt64/rt64 and
  https://github.com/Zelda64Recomp/Zelda64Recomp : interpolation and
  renderer correctness references; not a direct GLES3/Mali replacement.
- https://github.com/JeodC/RHH-Ports : ARM64 Linux build/packaging examples.
  Use the exact BananaOS SDK/ABI as the acceptance target.

No third-party source is imported by this research note. Preserve licenses
and provenance for any subsequent import. Prefer a narrow tested port of
one feature to replacing the working native runtime in one commit.

### Matched task capture

The worker supports one private pre-task OOTCAP1 snapshot when both game-generated
RFI1 sidecars match the selected task. A capture is opt-in, creates files only in
a private directory, and may include ROM-derived assets and save data. Never
attach these files to a public issue or commit them. Only full-redraw tasks are
suitable initially: resident GPU images, depth and prior render target contents
are not serialized by this diagnostic. It does not change live frame pacing.

## Experimental live FPS targets (protocol v4)

The optional live path sends fixed-width replacement records in two private
IPC slots, renders 1/3 and/or 2/3 passes in independent GPU target pools, and
presents only the matching canonical VI generation. The worker temporarily
uses a private guest mapping during each extra pass; the canonical shared
mapping and logical RDP state are restored before the real task. Color and
depth targets are copied on GPU. Framebuffer-feedback and special preview
operations can reject an intermediate without changing the canonical task.

The original 30 target alternates 1/3+canonical and 2/3-only presentation;
60 schedules both intermediate passes and the canonical image. A late
submission is dropped instead of burst-swapping. Default target remains 20;
no change to game logic or guarantee of physical 30/60 FPS. The menu and
mode use one atomic word; lower-screen diagnostics include separate extra,
dropped, and menu swap counts. RG64_ZC_DISABLE_FI=1 forces canonical rendering.

All version-4 clients and workers must be matched. The new ROM-free live
regression exercises both cadences, canonical color/depth preservation, the
menu-open fallback, malformed packets, and AArch64 host execution under Mesa.
It is not validation of the actual Mali driver, physical scanout or OoT scenes.
