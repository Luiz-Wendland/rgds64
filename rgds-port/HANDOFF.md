# RGDS-Port Handoff — P2 integration recovery

**Current work:** follow ROADMAP.md, Active execution plan, P2.10.1 through P2.10.6. The earlier P1/P2 local handoff below is historical. Public baseline is `0bf53dd` plus corrections `6ea904b` and `f3d404d`; complete retest is pending. The AGY quota interruption left P2.10 unfinished; no local unpushed edits have been inspected. Preserve them on reconciliation. Do not start P3. The remote reviewer cannot run the user's SDK or access the local workspace. No new CI build authorized.

## Repository & Commit State

- Workspace: `/home/luiz/dev/rgds-port-workspace`
- Branch: `feat/rgds-port-convert`
- Base commit: `14d0d4de4a368cd8283a1dab9835636eeb12aeca`
- P1.7.2 / P1.7.3 commits: `9bd270e` (P1.7.2), `58a8cf1` (P1.7.3), `d2714ae` (P1.7.2/P1.7.3 handoff)
- Scope: all changes are confined to `rgds-port/`; `rgds64` renderer, kernel, and donor checkouts are unmodified.

## Local Environment, SDK & Donor Paths

- **Local BananaOS v0.5.3.6 SDK (read-only reuse):** `/home/luiz/.local/state/oot-arm64-59350/sdk/`
  - Cross-compiler: `/home/luiz/.local/state/oot-arm64-59350/sdk/toolchain/bin/aarch64-buildroot-linux-gnu-gcc` (`14.3.0`)
  - Downloads: `/home/luiz/.local/state/oot-arm64-59350/downloads/`
  - Provenance restored: `provenance.txt` now includes the 3 verified DSO `sha256sum` lines (`libEGL.so.1.0.0`, `libGLESv2.so.2.0.0`, `libSDL2-2.0.so.0.3200.10`, verified against `rootfs.squashfs`); `rgds-port.py check sm64 --sdk ... --downloads ... --historical` passes with `archive_hashes_checked=true` and all 3 `dso_provenance_digests_checked`.
  - Local BananaOS v0.6.0 SDK: not present locally.
- **Host compilers/tools:** `gcc`/`g++` 16.2.1, `clang`/`clang++` 23.1.5, `ld.lld` 23.1.5, `binutils` + `llvm-{ar,nm,objdump,readelf}`, `python3` 3.14.10 (`ccache`, `aarch64-linux-gnu-gcc`, `aarch64-none-elf-gcc` not installed).
- **Donors (read-only):**
  - MM (`mm-64-3ds-port` @ `f0b6e1380337f01a6a3800872f70ccf4a5b6c4e8`): `/home/luiz/dev/mm-3ds-reference`
  - OoT (`OOT-64-3DS-Port` @ `2e5f586466b95fd64eb82914a1fc5e83e3de3f94`): `/home/luiz/dev/oot-3ds-reference`

## Stage Statuses

| Stage | Status | Notes |
| --- | --- | --- |
| P0 – P1.7.1 | PASS | Baseline host + CI runs `47522988687` (P1.6) & `47526596727` (P1.7 host) |
| P1.7.2 | Lot complete | 13 rules in `9bd270e`; MM 233/849, OoT 332/818 |
| P1.7.3 (Assets & Objects) | Lot complete | `source_assets.py` + incremental `ET_REL` cache (`prepare-objects`) in `58a8cf1` |
| P1.7.4 (Link, LP64 & VROM) | Structural lot complete (title link P2-blocked) | 0 `pointer-width` errors (MM 244/849, OoT 343/818); non-PIE `ET_EXEC`, `PT_LOAD <= 0x100000000`, static GBI seal, VROM/first-boot ELF audit, SDK provenance & binary reproducibility verified |
| P2.1 (Shared Runtime & CRT) | **Complete** | Versioned ABI (`v2.1.0`), native `main` CRT -> `Main`, lifecycle/DAG init/rollback, LIFO resource cleanup, fail-closed 12 `PortRgds_*` dispatchers, incremental `prepare-runtime`/`prepare-objects`, strict `[0x10000000, 0x80000000)` `PT_LOAD` non-PIE `ET_EXEC` verified on host + ARM64 (`qemu-aarch64`) |
| P2.2 (Memory, DMA/VROM, Scheduler & Timers) | **Complete** | `REUSE.md` audit + `RGDS_SUBSYS_CORE` (`rgds_memory`, `rgds_dma_vrom`, `rgds_events`, `rgds_scheduler`, `rgds_core_subsystem`): `[0x10000000, 0x80000000)` arenas, VROM/overlay provenance & unreconstructed rejection, cooperative/priority scheduler + `OSMesgQueue` + deadlock detection + `Main()`/`gGraphThread` fix, `CLOCK_MONOTONIC` 46.875 MHz timers; verified on host ASan/UBSan + ARM64 (`qemu-aarch64`) |
| P2.3 (First-Boot Asset Reconstruction) | **Complete** (live-ROM test pending local ROM) | `REUSE.md` `2.3.1–2.3.3` + `RGDS_SUBSYS_ASSET_RECON` (`rgds_recon_gfx`, `rgds_recon_game`, `rgds_firstboot`), `source_firstboot.py`, `source_vrom.py` (`allow_nobits=True`): `.z64`/`.n64`/`.v64` ID/checksums, gfx/LP64 structural/message/audio-prep reconstruction, atomic cache, `rgds_vrom_bind_reconstructor` + `mprotect(PROT_READ)` `NOBITS`; verified on host ASan/UBSan + ARM64 (`qemu-aarch64`) |
| P2.4 (RGDS64 / GLES3 Graphics) | **Complete** (physical EGL/Panfrost pending hardware) | `RGDS_SUBSYS_VIDEO` (`rgds_video.h`/`.c`): single-owner-thread GLES3/EGL model, shader/TMEM LRU caches, GBI/RDP state, `PortRgds_RunGraphicsTask`; host ASan/UBSan + ARM64 `qemu-aarch64` PASS |
| P2.5 (Audio & Sync) | **Complete** (physical ALSA/SDL2 device pending hardware) | `RGDS_SUBSYS_AUDIO` (`rgds_audio.h`/`.c`): stereo s16 PCM ring, `START_FRAMES=1024` prebuffer, underruns, `aspMain`, `PortRgds_RunAudioTask`/`AudioSetRate`/`AudioQueuedFrames`/`AudioSubmit`; host ASan/UBSan + ARM64 `qemu-aarch64` PASS |
| P2.6 (Dual Screens, Controls & Touch) | **Complete** (physical input/panel pending hardware) | `RGDS_SUBSYS_INPUT` (`rgds_presentation.h`/`.c`): Dobra dual-screen, per-game bottom callback, `320x240` touch transform, physical mapping/deadzones/remap/rumble, BananaOS hotkeys; host ASan/UBSan + ARM64 `qemu-aarch64` PASS |
| P2.7 (Saves & Persistence) | **Complete** | `RGDS_SUBSYS_SAVE` (`rgds_save.h`/`.c`): atomic `temp`+`fsync`+`rename`+dir-`fsync` + `.bak` + CRC32, 32 KiB SRAM + 128 KiB MM FlashRAM (`PortRgds_SramTransfer`/`Flash*`), autosave/suspend, fault-injection PASS on host + ARM64 `qemu-aarch64` |
| P2.8 – P2.10 | Open | Menu/settings/1 Hz telemetry overlay (P2.8), performance & 320×240@60 FPS frame pacing (P2.9), cumulative integration/hook closure/cross-SDK & P3 handoff (P2.10) |

## Verified Diagnostic Coverage (P1.7.4, Buildroot GCC 14.3.0)

- **MM (`/home/luiz/dev/mm-3ds-reference` @ `f0b6e138`):**
  - `candidate_units`: 849 | `OBJECT_DIAGNOSTIC_PASS`: **244** | `COMPILE_BLOCKED`: **605** (`missing-header`: 605, **`pointer-width`: 0**, `abi-or-declaration`: 0)
  - `GENERATED_SOURCE_BLOCKED`: 900 | `REVIEWED_GRAPH_EXCLUSION`: 203 | `duplicates`: 0
  - `startup_provider_candidates` (`main`): `[]` (`port/src/3ds_main.c` is `excluded-native`) | `game_entry_provider_candidates` (`Main`): `['src/code/main.c']`
  - `p2_deferred_hooks` (12): `PortRgds_AudioQueuedFrames`, `PortRgds_AudioSetRate`, `PortRgds_AudioSubmit`, `PortRgds_CurrentThread`, `PortRgds_FlashErase`, `PortRgds_FlashOpen`, `PortRgds_FlashRead`, `PortRgds_FlashWriteAtomic`, `PortRgds_RunAudioTask`, `PortRgds_RunGraphicsTask`, `PortRgds_SramTransfer`, `PortRgds_ThreadTransition`
- **OoT (`/home/luiz/dev/oot-3ds-reference` @ `2e5f5864`):**
  - `candidate_units`: 818 | `OBJECT_DIAGNOSTIC_PASS`: **343** | `COMPILE_BLOCKED`: **475** (`missing-header`: 475, **`pointer-width`: 0**)
  - `GENERATED_SOURCE_BLOCKED`: 975 | `REVIEWED_GRAPH_EXCLUSION`: 464 | `duplicates`: 0
  - `startup_provider_candidates` (`main`): `[]` (`port/src/3ds_main.c` is `excluded-native`) | `game_entry_provider_candidates` (`Main`): `['src/code/main.c']`
  - `p2_deferred_hooks` (8): `PortRgds_AudioQueuedFrames`, `PortRgds_AudioSetRate`, `PortRgds_AudioSubmit`, `PortRgds_CurrentThread`, `PortRgds_RunAudioTask`, `PortRgds_RunGraphicsTask`, `PortRgds_SramTransfer`, `PortRgds_ThreadTransition`

## Test & Verification Results (16/16 PASS + `rgds-port.py check` + Host/ARM64 C Lifecycle)

- `python3 rgds-port/tests/native-sdk.py` -> PASS
- `python3 rgds-port/tests/verifier.py` -> PASS
- `python3 rgds-port/tests/vrom-linked.py` (host) -> PASS
- `python3 rgds-port/tests/vrom-linked.py --sdk /home/luiz/.local/state/oot-arm64-59350/sdk/` -> PASS
- `python3 rgds-port/tests/platform-census.py` -> PASS
- `python3 rgds-port/tests/source-asset-headers.py` -> PASS
- `python3 rgds-port/tests/source-geometry-headers.py` -> PASS
- `python3 rgds-port/tests/source-assets.py` -> PASS (including AArch64 LP64 `_Static_assert`s, VROM reservations, static GBI seal/ELF audit)
- `python3 rgds-port/tests/source-graph.py` -> PASS
- `python3 rgds-port/tests/source-link.py` -> PASS (including PIE & `0x100000000` high-base rejection)
- `python3 rgds-port/tests/object-pipeline.py` -> PASS (including `link_from_preparation` & `diagnostic-probe` rejection)
- `python3 rgds-port/tests/source-prepare.py` -> PASS
- `python3 rgds-port/tests/source-selection.py` -> PASS
- `python3 rgds-port/tests/conversion.py --mm /home/luiz/dev/mm-3ds-reference --oot /home/luiz/dev/oot-3ds-reference` -> PASS
- `python3 rgds-port/tests/runtime-p2_1.py` -> PASS (incremental `prepare-runtime`/`prepare-objects`, GBI static seal, strict `[0x10000000, 0x80000000)` `PT_LOAD` non-PIE `ET_EXEC` link, negative controls, `qemu-aarch64` donor-style `Main` execution)
- `python3 rgds-port/tests/runtime-p2_2.py` -> PASS (`RGDS_SUBSYS_CORE`, low-arena GBI bounds, VROM/DMA queue completion + unreconstructed rejection, 46.875 MHz clock, `Main()` -> `gGraphThread` -> `Graph_ThreadEntry`, fail-closed P2.4/P2.5/P2.7 hooks, `qemu-aarch64` execution)
- `python3 rgds-port/tests/runtime-p2_3.py` -> PASS (`source_firstboot.py` ROM ID/swap/cache/invalidation, `source_vrom.py` `NOBITS` controls, MM/OoT donor diagnostics, host ASan/UBSan + ARM64 `qemu-aarch64`; `local_rom_diagnostics: no_local_rom_skipped`)
- `rgds-port/runtime/tests/`: `test_runtime_lifecycle.c`, `test_p2_2_memory_dma.c`, `test_p2_2_events.c`, `test_p2_2_scheduler.c`, `test_p2_3_recon_gfx.c`, `test_p2_3_recon_game.c`, `test_p2_3_firstboot.c` (Host GCC ASan/UBSan + Buildroot AArch64 GCC `14.3.0` `-no-pie -Wl,-Ttext-segment=0x10000000` via `qemu-aarch64`) -> PASS (0 warnings, all positive & negative controls passed)
- `python3 rgds-port/rgds-port.py check sm64 --sdk /home/luiz/.local/state/oot-arm64-59350/sdk/ --downloads /home/luiz/.local/state/oot-arm64-59350/downloads/ --historical` -> PASS (`archive_hashes_checked=true`, 3 DSO digests verified)
- Buildroot GCC `14.3.0` independent-environment incremental compile + non-PIE `ET_EXEC` link + static GBI seal + `rgds-port.py compat` -> PASS (`elf_sha256: 83c8b041a05598f31f52055361b638fe64b75d1733024f38e272197cd5f98ece`).

## Resume Instructions for P2.4

1. **P2.4 RGDS64 / GLES3 / Panfrost Integration:** implement `PortRgds_RunGraphicsTask` (`OSTask` -> GBI decode -> `rgds64` single-owner-thread `rg64_attach_current` / `rg64_present_color`), `osViSwapBuffer`, and `RGDS_SUBSYS_VIDEO` registration without modifying `rgds64` renderer semantics unnecessarily.
2. **P2.5–P2.10 Backends & Pending Validations:** implement ALSA/SDL2 audio (`PortRgds_RunAudioTask`, `AudioSetRate`, `AudioQueuedFrames`, `AudioSubmit` with `START_FRAMES = 1024` prebuffer), dual-screen/touch (`dobra_present`, `PadMgr` bypassing `PadMgr_HandleRetrace`), SRAM/MM FlashRAM (`rgds_autosave.c` atomic pattern), menu/overlay, 320×240@60 FPS pacing (`frame_clock.c`), live-ROM extraction comparison when a local ROM is supplied, and cross-SDK validation (`0.5.3.6` and `0.6.0`, note `0.6.0` SDK not present locally).


### P2.3 corrective audit (pre-P2.10)

Corrected MM YAR framing against the pinned donor's `tools/extract_yars.py`: first word is header length, following words are relative block end offsets, not absolute starts. Bounded Yaz0 output; reject overrun rather than clipping backreferences. DMA now requires a complete terminator and valid physical extents; SYMS entries are not readable ROM payloads. ROM byte swapping avoids boxing millions of Python integers. Corrected donor JP metadata (MM DMA 0x1C050 and the pinned decompressed checksum for each JP profile); USA builds remain the target, JP runtime support is not certified. `tests/rom-formats.py` passed locally with the exact new decoder blob and synthetic donor-format controls. The older P2.3 Python test fixture is corrected; complete suite and real title reconstruction still pending. P2.10 remains not started as a cumulative acceptance gate; finish the individual subsystem corrections first.


### P2.2 corrective audit (pre-P2.10)

The MM donor n64-us `tools/filelists/n64-us/all.csv` (blob `568749e0`) lists 1552 rows; actor/effect tables contain 574 `DEFINE_ACTOR` and 32 `DEFINE_EFFECT_SS` declarations (OoT 426 and 36 respectively, source census, not a runtime count). Previous 256 VROM / 128 overlay caps could not represent title-scale tables. Bounded caps now 4096 / 1024. VROM and overlay table registration roll back a rejected batch; conflicting duplicate overlay keys are rejected, identical registration preserves the original snapshot. Reconstructed VROM requires nonzero caller provenance marker and checked span (not cryptographic content verification). Exact patched module/header and `test_vrom_atomic.c` ran on host GCC `-Wall -Wextra -Werror -fsanitize=address,undefined -no-pie`, with 1552 VROM and 606 overlay synthetic rows, rollback, missing provenance and reset controls: PASS. Full SDK and real donor runtime remain pending.


### P2.1 corrective audit (pre-P2.10)

Fixed stale hook ownership after failed initialization/shutdown, duplicate resource addresses, registration during cleanup, and callbacks that fault the runtime while returning RGDS_OK (init/pre-main/post-main/suspend/resume). A successful init callback that faults is included in rollback; STOPPED is not resurrected by a late fault. Existing resource-cap fixture now registers distinct addresses instead of 128 duplicate ownership claims. Exact patched runtime + `test_runtime_faults.c` passed isolated host GCC `-Wall -Wextra -Werror -fsanitize=address,undefined -no-pie`. Full existing lifecycle suite, SDK and title integration still require rerun. No P2.10 cumulative acceptance claimed.


### P2.3 native ROM container decoding (corrective review)

Added `rgds_rom_wire.h/.c`: native bounded Yaz0, DMA table and segment extraction, MM relative YAR archive unpacking. Reuses the P1 `wire.yaz0-bounded@1` two-pass algorithm; avoids duplicate donor symbol. Caller-owned buffers, measurement mode, no malloc, no partial output on malformed immutable input, explicit SYMS rejection and size/capacity checks. Host GCC `-std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie` with exact `test_rom_wire.c`: PASS (compressed backrefs, malformed/truncated data, output bounds/overlap, YAR relative framing and corrupt later block, DMA sentinels and extent mismatch). Integrated source inventory and host/ARM64 test commands; SDK run pending. Raw extraction is not LP64 reconstruction or actual title provider integration. No ROM, assets, private build or CI marker. P2.10 not started.


### P2.3/P2.4 texture storage parity (corrective review)

The existing OoT native adapter patch `0027-donor-native-texture-byte-order.patch` at `b5258455` (blob `3e1951ef`) explicitly reads compiled u64/u32 texture arrays via address ^7/^3. Previous P2.3 per-texel endian conversion (or raw CI/I/IA copy) was incompatible. C reconstruction now reverses each declared storage word for all nine formats; Python asset reconstruction uses the matching public metadata alignment. Updated original synthetic expectations, added compiler-array parity test and host/ARM64 suite commands. Exact changed C texture fragment, original header and `test_texture_storage.c` passed host GCC ASan/UBSan; Python helper passed u32/u64 parity and invalid span tests. Full reconstruction suite and actual donor image parity are still pending. Provider manifests must change their reconstruction version/rules digest before accepting caches built with the obsolete transform. No change to renderer fidelity policy or P2.10 status.


### P2.4/P2.5 shared OSTask ABI (corrective review)

Both pinned donors declare an OSTask union; the former independent video/audio runtime mirrors were structs with different guards and incompatible combined includes. Shared `rgds_ostask.h` now supplies a single union and checks LP64 size 120, alignment 8, field offsets and union overlap. `rgds_port_hooks.h` uses the matching union forward declaration. Host GCC `-std=c11 -Wall -Wextra -Werror`: exact new full video/audio headers compiled and `test_task_abi.c` ran in both inclusion orders. Also passed both orders with each pinned donor sptask.h included first, after applying the existing `abi.n64-scalars@1` LP64 transformations to the exact pinned ultratypes.h files. Six runs PASS. Reproduce the standalone fixture with `cc -std=c11 -Wall -Wextra -Werror -Irgds-port/runtime/include rgds-port/runtime/tests/test_task_abi.c -o /tmp/rgds-task-abi && /tmp/rgds-task-abi`, and repeat with `-DRGDS_AUDIO_FIRST`. For donor tests use the converted include directory and `-D_LANGUAGE_C -include PR/sptask.h` (MM) or `-include ultra64/sptask.h` (OoT). This closes the header/ABI collision only; real RGDS64 rendering and audio backends, full ARM64 runtime build and hardware acceptance remain pending. No CI build was launched. P2.10 not started.


### P2.3 first-boot cache v2 (corrective review)

Separated actual cache read/write from firstboot flow and moved the original SHA-256 implementation unchanged. Format v2 intentionally invalidates v1 after the texture-order correction. Validate header, identity, version, extent and rules before allocating the payload; one exact-sized allocation, no full-file copy. Require a pinned ROM digest for cache-only startup; ENOENT at the configured ROM path may fall back to that verified cache, not malformed ROM, permissions or other I/O errors. Bound provider output before hashing; don't retry OOM or I/O as cache invalidation. Unique same-directory temporary file, fsync then atomic rename, directory fsync; post-rename directory-fsync failure is an uncertain durability outcome, not guaranteed rollback. Reject special/symlink cache files and avoid blocking on FIFO. SHA-256 is integrity/identity checking, not cryptographic authentication of an attacker-rewritten cache; real title providers must validate the actual reconstructed layout/content before publishing/consuming it.

Verified exact new cache and SHA modules with GCC ASan/UBSan and Clang (-Wall -Wextra -Werror), malloc-wrap assertion of one payload allocation, six fault-injection paths, stale version, wrong identity, corrupt/oversize/FIFO/symlink controls. Exact C/Python cache bytes identical, bidirectional cross-read and negative controls PASS. Full patched firstboot.c compiled and actual firstboot flow linked with existing VROM module, GCC ASan/UBSan PASS: synthetic .v64 cold/warm boot, pinned cache-only boot after removing ROM, wrong ROM, missing identity, oversized provider rejection. No fake runtime stubs; linker discards unused subsystem registration path for this targeted fixture. Updated complete P2.3 suite and source inventory for ARM64 validation; the complete suite, BananaOS SDK/QEMU, actual title providers and physical tests are still pending. No CI trigger, ROM or payload published. P2.10 remains not started.

### P2.3 donor structural ABI and NES message profiles (corrective review)

Reviewed the pinned MM donor `f0b6e1380337f01a6a3800872f70ccf4a5b6c4e8` (z64animation.h, z64path.h, z64bgcheck.h, message_data_fmt_nes.h) and OoT donor `2e5f586466b95fd64eb82914a1fc5e83e3de3f94` (animation.h, path.h, bgcheck.h, message_data_fmt.h). FlexSkeletonHeader nests SkeletonHeader: wire dListCount offset 8, native offset 16, native size 24, not 16. MM Path keeps additionalPathIndex and signed customValue; OoT padding is deterministically zeroed. Path reconstruction now requires an explicit family in C and Python. Collision relocation metadata no longer substitutes polygon count for an address; nonzero counts require backing pointers and native BgCamInfo must meet LP64 extent/alignment. Regular NES messages now use family-specific framing and skip control arguments; MM uses an 11-byte header and 0xBF end, not OoT's 0x02. JP/wide/staff profiles are not certified. Providers must regenerate affected declarations and change their reconstruction rules identity before consuming old structural caches.

Exact updated test_p2_3_recon_game.c compiled and executed with real runtime, hooks and memory modules, GCC and Clang, ASan/UBSan, -Wall -Wextra -Werror: PASS. Exact updated source_assets.py independently exercised with synthetic flex/path/collision/message bytes and malformed controls: PASS. Transcribed donor layouts compiled with freestanding AArch64 Clang static assertions: PASS (not donor game or BananaOS SDK execution). Previous cache, firstboot flow and C/Python cache parity executables rerun: PASS. Updated source-assets.py test expectations and added structural C suite to runtime-p2_3.py host/ARM64 loop. Complete source-assets.py ELF/static audit and complete SDK/QEMU suite not rerun in this environment. No ROM, private CI or hardware test. P2.3 remains open: scene-command native layout and audio tables need donor review, real title providers/relocation and generated-source closure remain unproven. P2.10 not started.
