# Moving more Miyoo64 ports to BananaOS

Reuse the pinned recipe, script, ELF gate, private staging and SDL platform
before trying to reuse rendering code. The source recipe is not a binary
translator. Keep a working reference and stage each experiment with separate
saves and settings. The working baseline is the control in every test:
extract a reusable module only after identifying which parts don't depend
on the game, and keep independent settings and explicit adapter hooks.
See [issue #5](https://github.com/Luiz-Wendland/rgds64/issues/5) for the
ARM64 matrix and [the extras audit](MIYOO64-EXTRAS-AUDIT.md) for donor behavior.

1. **Inventory the runtime.** Separate native game code and loaded libraries
   from host asset tools, ROM formats and N64 data. Do not translate a host
   asset tool to ARM64 simply because it generates inputs for the device.
   Never replace N64 32-bit indices, command fields or save fields with host
   pointers.
2. **Audit addresses.** Use `uintptr_t` only for actual host pointers.
   Keep fixed-width guest addresses/offsets with explicit conversions. Add a
   fixture above 4 GiB for every native-pointer relocation or serialization
   bridge, and assertions for any native layout crossing object boundaries.
3. **Gate the build.** Cross-compile ROM-free units with the BananaOS AArch64
   toolchain. Separately record ROM-generated units. For the private link,
   require ELF64 AArch64, the BananaOS interpreter and an AArch64
   `DT_NEEDED` chain without RPATH/RUNPATH. Also inventory helper processes
   and firmware libraries opened with `dlopen` on the actual device: a
   static link audit cannot see those.
4. **Compare on the device.** Establish title, gameplay, save, audio and
   clean exit on the stock timing path before testing new frame cadence.
   Keep simulation and audio rates independent from interpolation. Do not
   assume the same Fast3D dialect, tick cadence or renderer hooks across
   games.

## Game-specific blockers to track

- **SM64:** PC frontend display-list and script words use host pointers;
  keep that width. Keep N64 words fixed at 32 bits. The recipe selects the
  AArch64 SDL frontend, not the Miyoo ARMv7 or desktop `-m32` path. These
  donor targets remain available in the archived source and are not shipped
  in the BananaOS port.
- **MK64:** the asset writer reads ELF32 REL/ABS32 records and the loader's
  v1 cache header narrows the base address to `u32`. New native cache format
  and ELF64 RELA decoding come first; retain fixed-width guest offsets.
  Test high-address native relocations before building with assets. Also
  replace or bypass the ELF32 virtual clock fast path on AArch64. An SDL
  probe is not a port link or proof of GLES gameplay.
- **F-Zero X:** inventory the fixed RDRAM mapping, overlay address table
  and N64 ELF-derived metadata. Separate guest overlays from host functions
  and distinguish byte offsets from native pointers.
- **Star Fox 64:** audit `Makefile.handheld`'s desktop `-m32` profile,
  ARMv7 bank objects and 32-bit runtime base-address casts. Validate bank
  data layout separately from ELF64 object generation.

### Exclusive play session on BananaOS

Experimental native SM64 and OoT claim the same nonblocking Linux file lock
(`/tmp/.rgds64-native-play-v1.lock`) before game, SDL, audio or save
initialization. Keep the open descriptor until exit, never unlink the lock
file, and keep the two ports' lock paths in sync. The kernel releases the
claim after a crash; an existing unlocked file is normal. A refusal stops
before initialization with exit status 75. Older builds do not participate,
and external shell-only work (such as panel handoff) does not take the lock.
In the experimental SM64 package, only the process holding the claim may
rotate `run.log` or enter `state/`. Keep the launcher and executable from
the same revision. Logs from earlier sessions are kept as `run.previous.*`;
an existing real state directory and its saves are reused unchanged.
