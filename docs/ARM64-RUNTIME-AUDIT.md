# ARM64 runtime audit — source checkpoint

Reference: [oot-rgds-test at fea05984](https://github.com/Luiz-Wendland/oot-rgds-test/tree/fea05984f4ba56a80c3554409e8fe21583e864d1).
This is a source-level audit, not a compiled AArch64 game or a complete
inventory of ABI assumptions. Preserve the working ARM32 build.

| Evidence | Consequence for native integration |
| --- | --- |
| [tools/oot-build.sh](https://github.com/Luiz-Wendland/oot-rgds-test/blob/fea05984f4ba56a80c3554409e8fe21583e864d1/tools/oot-build.sh#L20-L39) uses x86 -m32 and arm-linux-gnueabihf toolchain paths | A new AArch64 build profile is required, not just replacing the compiler. |
| [Build/link configuration](https://github.com/Luiz-Wendland/oot-rgds-test/blob/fea05984f4ba56a80c3554409e8fe21583e864d1/tools/oot-build.sh#L130-L204) generates overlay-reset and asset swap metadata, builds ARMv7 NEON/hard-float and uses fixed text segment 0x80400000 | Audit generated tables, pointer widths, section layout, native relocations and asset byte swapping independently. A low virtual address does not make native pointers 32-bit. |
| [port_main.c startup](https://github.com/Luiz-Wendland/oot-rgds-test/blob/fea05984f4ba56a80c3554409e8fe21583e864d1/port/port_main.c#L844-L900) maps fixed guest RAM and casts native linker symbols to uint32_t | Check every guest/host address conversion and prevent truncation; define fixed-width guest records and explicit native-pointer translation. |
| [port/savestate.c](https://github.com/Luiz-Wendland/oot-rgds-test/blob/fea05984f4ba56a80c3554409e8fe21583e864d1/port/savestate.c#L258-L349) hashes section addresses and copies native game data, BSS and guest RAM | ARM32 serialized state cannot be assumed compatible with AArch64. Use separate save/config directories, no automatic migration or overwrite. |
| [video_miyoo.c VI hook](https://github.com/Luiz-Wendland/oot-rgds-test/blob/fea05984f4ba56a80c3554409e8fe21583e864d1/port/miyoo/video_miyoo.c#L1878-L1935) queues game framebuffer addresses for a distinct display thread, with actual presentation near 2111–2215 | The game-selected VI image, rather than last RDP color target, must be presented; GL submission and swap must share one owner thread or an explicitly synchronized handoff. |
| [port/rgds/display.c](https://github.com/Luiz-Wendland/oot-rgds-test/blob/fea05984f4ba56a80c3554409e8fe21583e864d1/port/rgds/display.c#L69-L163) uses DRM dumb buffers, CPU mapping and page flips | The new SDL EGL owner must replace that presentation path in the experimental runtime, not open a second DRM master alongside it. |

## Platform evidence

BananaLinux v0.5.3.6's [RG DS Plus defconfig](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/buildroot/configs/banana_rgds_plus_defconfig)
enables SDL2, KMSDRM and GLES. Buildroot 2026.02.3 uses
[SDL2 2.32.10](https://github.com/buildroot/buildroot/blob/2026.02.3/package/sdl2/sdl2.mk)
with the [pinned tarball hash](https://github.com/buildroot/buildroot/blob/2026.02.3/package/sdl2/sdl2.hash).
The firmware has [panel selection](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/buildroot/patches/sdl2/0001-banana-panels.patch)
and [GBM zero-copy presentation with a readback fallback](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/buildroot/patches/sdl2/0002-banana-zero-copy-panels.patch).
The patch documents DSI-2 as the top connector, offscreen dual-panel GLES,
and SDL_BANANA_TRACE. These are source facts; actual panel orientation,
runtime driver and fallback behavior require a controlled physical launch.

## Next runtime work

1. Make a separate AArch64 build target in the game runtime repository. Compile
   representative guest layout and generated-asset checks on both ABIs; fix
   explicit host/guest conversions before linking the game.
2. Replace only the graphics object boundary with the shared adapter. Route
   the actual graphics task and VI swap to a single EGL-owning thread.
   Implement live framebuffer ownership/invalidation, including CPU readers,
   writes, aliases and unsupported operations; do not use capture resets in
   live gameplay. Preserve the ARM32 reference.
3. Boot a ROM-free platform harness and then a separate local game executable
   using verified original game data, distinct saves and no changes to the
   installed launcher entry until it is independently accepted.

The new continuous-capture and SDL2 window paths provide implementation
evidence for the platform boundary, not proof that the full runtime builds,
boots or reaches any gameplay frame rate. The ARM32 bridge remains an
explicitly temporary alternative only if an ABI blocker warrants it.
