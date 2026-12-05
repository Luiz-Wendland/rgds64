# RGDS-Port Handoff (P1.7.2 & P1.7.3)

## Repository & Commit State

- Workspace: `/home/luiz/dev/rgds-port-workspace`
- Branch: `feat/rgds-port-convert`
- Base commit: `14d0d4de4a368cd8283a1dab9835636eeb12aeca`
- Scope: all changes are confined to `rgds-port/`; `rgds64` renderer, kernel, and donor checkouts are unmodified.

## Local Environment, SDK & Donor Paths

- **Local BananaOS v0.5.3.6 SDK (read-only reuse):** `/home/luiz/.local/state/oot-arm64-59350/sdk/`
  - Cross-compiler: `/home/luiz/.local/state/oot-arm64-59350/sdk/toolchain/bin/aarch64-buildroot-linux-gnu-gcc` (`14.3.0`)
  - **Known local SDK note:** `/home/luiz/.local/state/oot-arm64-59350/sdk/provenance.txt` predates DSO `sha256sum` lines (`libEGL.so.1.0.0`, `libGLESv2.so.2.0.0`, `libSDL2-2.0.so.0`), so `rgds-port.py` `sdk_check` rejects it with `RG64_EGL_LIBRARY` digest mismatch (do not relax `sdk_check`; use a fresh `banana-sdk.sh` SDK or CI for full `sdk_check` validation).
  - Local BananaOS v0.6.0 SDK: not present locally.
- **Host compilers/tools:** `gcc`/`g++` 16.2.1, `clang`/`clang++` 23.1.5, `ld.lld` 23.1.5, `binutils` + `llvm-{ar,nm,objdump,readelf}`, `python3` 3.14.10 (`ccache`, `aarch64-linux-gnu-gcc`, `aarch64-none-elf-gcc` not installed).
- **Donors (read-only):**
  - MM (`mm-64-3ds-port` @ `f0b6e1380337f01a6a3800872f70ccf4a5b6c4e8`): `/home/luiz/dev/mm-3ds-reference`
  - OoT (`OOT-64-3DS-Port` @ `2e5f586466b95fd64eb82914a1fc5e83e3de3f94`): `/home/luiz/dev/oot-3ds-reference`

## Stage Statuses

| Stage | Status | Notes |
| --- | --- | --- |
| P0 – P1.7.1 | PASS | Baseline host + CI runs `47522988687` (P1.6) & `47526596727` (P1.7 host) |
| P1.7.2 | Lot complete (title closure open) | 13 new exact-context rules; MM 233/849 PASS, OoT 332/818 PASS |
| P1.7.3 (Assets) | Lot complete (first-boot runtime open) | `source_assets.py` 10 categories, 4-stage separation, `FirstBootReconstructor` |
| P1.7.3 (Objects) | Lot complete (full-title selection open) | Incremental `ET_REL` cache, `-MD` hash checks, `prepare-objects`, reproducible |
| P1.7.4 | Open | Controlled non-PIE title link, `.rgds.asset.*` VROM sections, static seal |
| P2 | Open | Native SDL2/GLES/ALSA/input/save/thread runtime backend (`p2_deferred_hooks`) |

## Verified Diagnostic Coverage (P1.7.2, Buildroot GCC 14.3.0)

- **MM (`/home/luiz/dev/mm-3ds-reference` @ `f0b6e138`):**
  - `candidate_units`: 849 | `OBJECT_DIAGNOSTIC_PASS`: **233** | `COMPILE_BLOCKED`: **616** (605 `missing-header`, 11 `pointer-width`, 0 `abi-or-declaration`)
  - `GENERATED_SOURCE_BLOCKED`: 900 | `REVIEWED_GRAPH_EXCLUSION`: 203 (7 `excluded-native`, 196 `excluded-donor`)
  - Missing headers: 318/318 `asset-or-generated-header`
  - Remaining 11 `pointer-width`: `port/src/audio_microcode.c`, `src/audio/code_8019AF00.c`, `src/audio/lib/{heap,load,playback,synthesis,thread}.c`, `src/audio/sequence.c`, `src/audio/tables/sequence_table.c`, `src/code/audio_thread_manager.c`, `src/boot/fault.c`
  - `startup_provider_candidates` (`main`): `[]` | `game_entry_provider_candidates` (`Main`): `['src/code/main.c']` | `duplicates`: 0
  - `p2_deferred_hooks` (12): `PortRgds_AudioQueuedFrames`, `PortRgds_AudioSetRate`, `PortRgds_AudioSubmit`, `PortRgds_CurrentThread`, `PortRgds_FlashErase`, `PortRgds_FlashOpen`, `PortRgds_FlashRead`, `PortRgds_FlashWriteAtomic`, `PortRgds_RunAudioTask`, `PortRgds_RunGraphicsTask`, `PortRgds_SramTransfer`, `PortRgds_ThreadTransition`
- **OoT (`/home/luiz/dev/oot-3ds-reference` @ `2e5f5864`):**
  - `candidate_units`: 818 | `OBJECT_DIAGNOSTIC_PASS`: **332** | `COMPILE_BLOCKED`: **486** (475 `missing-header`, 11 `pointer-width`)
  - `GENERATED_SOURCE_BLOCKED`: 975 | `REVIEWED_GRAPH_EXCLUSION`: 464 (6 `excluded-native`, 458 `excluded-donor`)
  - Missing headers: 349/349 `asset-or-generated-header`
  - Remaining 11 `pointer-width`: `port/src/audio_microcode.c`, `src/audio/internal/{heap,load,playback,synthesis,thread}.c`, `src/audio/tables/sequence_table.c`, `src/code/fault_n64.c`, `src/code/z_DLF.c`, `src/code/z_ss_sram.c`, `src/libc64/__osMalloc_n64.c`
  - `startup_provider_candidates` (`main`): `[]` | `game_entry_provider_candidates` (`Main`): `['src/code/main.c']` | `duplicates`: 0
  - `p2_deferred_hooks` (8): `PortRgds_AudioQueuedFrames`, `PortRgds_AudioSetRate`, `PortRgds_AudioSubmit`, `PortRgds_CurrentThread`, `PortRgds_RunAudioTask`, `PortRgds_RunGraphicsTask`, `PortRgds_SramTransfer`, `PortRgds_ThreadTransition`

## Test & Verification Results (14/14 PASS)

- `python3 rgds-port/tests/native-sdk.py` -> PASS
- `python3 rgds-port/tests/verifier.py` -> PASS
- `python3 rgds-port/tests/vrom-linked.py` (host) -> PASS
- `python3 rgds-port/tests/vrom-linked.py --sdk /home/luiz/.local/state/oot-arm64-59350/sdk/` -> PASS
- `python3 rgds-port/tests/platform-census.py` -> PASS
- `python3 rgds-port/tests/source-asset-headers.py` -> PASS
- `python3 rgds-port/tests/source-geometry-headers.py` -> PASS
- `python3 rgds-port/tests/source-assets.py` -> PASS (including 8 real public OoT XMLs)
- `python3 rgds-port/tests/source-graph.py` -> PASS
- `python3 rgds-port/tests/source-link.py` -> PASS
- `python3 rgds-port/tests/object-pipeline.py` -> PASS
- `python3 rgds-port/tests/source-prepare.py` -> PASS
- `python3 rgds-port/tests/source-selection.py` -> PASS
- `python3 rgds-port/tests/conversion.py --mm /home/luiz/dev/mm-3ds-reference --oot /home/luiz/dev/oot-3ds-reference` -> PASS
- Real OoT 4-TU Buildroot GCC 14.3.0 incremental reproducibility (`sleep_shim.c`, `sched_shim.c`, `gfx_pc.c`, `vrom_map.c`): cold cache (0 hits, 4 misses), warm cache (4 hits, 0 misses), independent workspace (0 hits, 4 misses) -> byte-identical `.o` files and receipts.

## Resume Instructions for P1.7.4 & P2

1. **Close remaining P1.7.2 `pointer-width` blockers (11 MM / 11 OoT):** address audio microcode/heap/playback/synthesis/thread/sequence_table LP64 pointer-width casts and N64 fault/overlay/sram units (`fault.c`, `fault_n64.c`, `z_DLF.c`, `z_ss_sram.c`, `__osMalloc_n64.c`) with exact-context rules or justified native exclusions.
2. **Generate XML-backed asset declarations & first-boot layout (P1.7.3 -> P1.7.4):** wire `source_assets.py` declaration/storage-reservation outputs into generated headers and `.rgds.asset.<segment>` linker sections so `missing-header` (605 MM / 475 OoT) and `GENERATED_SOURCE_BLOCKED` (900 MM / 975 OoT) resolve without embedding proprietary ROM payloads.
3. **Provide native `main` startup + `p2_deferred_hooks` (P2 + P1.7.4):** implement the 12 MM / 8 OoT `PortRgds_*` runtime hooks and native `main` entry point calling `Main`, compile via `rgds-port.py prepare-objects`, and link non-PIE AArch64 ELF via `source_link.link_objects` + `source_vrom.py` + `rgds-port.py compat` against fresh `0.5.3.6` and `0.6.0` SDKs.
