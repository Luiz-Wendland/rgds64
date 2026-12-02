# Miyoo64 to BananaOS AArch64: Super Mario 64 first

Donor: [mr-finster/miyoo64 at 68202e0](https://github.com/mr-finster/miyoo64/tree/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64).
This is a source port, not a conversion of the Miyoo executable.
Mario Kart 64 is parked; its early upload entry point remains a compatibility
alias. Zelda's renderer and build are not part of this branch.

## First exerciser (no game data)

```sh
cmake -S . -B build-sm64-probe -DRG64_BUILD_SM64_HANDHELD_SMOKE=ON
cmake --build build-sm64-probe --target rgds64-sm64-handheld-smoke
EGL_PLATFORM=surfaceless ./build-sm64-probe/rgds64-sm64-handheld-smoke
```

A native build needs EGL/GLES headers and libraries. To build for BananaOS,
use a separate build directory and pass the existing release-derived
`-DCMAKE_TOOLCHAIN_FILE=/path/to/banana-sdk/toolchain.cmake`. Running the
binary on the handheld also needs the matching system runtime. It draws three
small surfaceless frames and checks one pixel plus a scissored pixel; no
ROM, installed game, window, or launcher ownership changes. Its texture uploads exercise both donor formats, in-place updates and
size-changing replacement behind the same game-side slot. The readback is deliberately diagnostic only. This executable
has not been compiled or run as part of these commits.

## Donor boundary

Use the **handheld**, not the desktop, `gfx_rendering_api.h`. The handheld
configuration accepts the four-argument texture callback, just like MK64's.
In `src/hh/gfx/gfx_pc.c`, the emitted batch length is in bytes and the
non-PSP `psp_fast_t` carries 28 bytes per vertex. This does not describe
the desktop float VBO. The importer emits 5551 and 8888 after its decode
and optional baked mirror:

- `rg64_hh_upload` expands little-endian A1B5G5R5 and accepts RGBA bytes
  directly. Do not decode ROM indices or apply the baked mirror a second
  time. The texture bank maintains a stable game-side slot across in-place
  updates and size-changing GPU image replacement. Resolve its GPU ID when
  submitting a draw, not when the donor first allocates its slot.
- `rg64_hh_frame_*` owns a resident color/depth pair and queues packed
  draws with affine shade and normalized UV. The platform owns EGL and
  presents the finished frame; this layer never performs a swap or
  a normal-frame readback.

## Next acceptance gate: wire the source port

1. Use a separate AArch64 target in the donor platform layer, with the
   pinned BananaOS toolchain and its SDL2/EGL/GLES runtime. Keep Miyoo
   ARMHF intact. Do not pass its ARMv7/NEON flags to AArch64. Inventory
   fixed addresses, save-state serialization and generated asset layouts.
2. Wire texture IDs, selected upload tile, scissor and draw callbacks to
   this library. The donor shade values can already contain software
   combiner results, so do not blindly reapply the original RDP combiner.
   Resolve sampler, fog, decal, 2D and direct-backend call semantics
   before calling the vtable an interchangeable renderer.
3. Confirm an isolated first boot with local user-supplied assets, normal
   game speed and a safe return to Ports. Validate HUD/transitions and
   controls before publishing a playable build. Never commit the ROM,
   generated game data, saves or private traces.
