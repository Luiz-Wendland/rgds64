# RGDS-Port Handoff (P1.7.2 – P1.7.4)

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
| P2 | Open | Native `main` CRT/startup, 12 MM / 8 OoT `p2_deferred_hooks` (SDL2/GLES/ALSA/input/save/thread), and first-boot/generated asset headers |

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

## Test & Verification Results (14/14 PASS + `rgds-port.py check`)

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
- `python3 rgds-port/rgds-port.py check sm64 --sdk /home/luiz/.local/state/oot-arm64-59350/sdk/ --downloads /home/luiz/.local/state/oot-arm64-59350/downloads/ --historical` -> PASS (`archive_hashes_checked=true`, 3 DSO digests verified)
- Buildroot GCC `14.3.0` independent-environment incremental compile + non-PIE `ET_EXEC` link + static GBI seal + `rgds-port.py compat` -> PASS (`elf_sha256: 83c8b041a05598f31f52055361b638fe64b75d1733024f38e272197cd5f98ece`).

## Resume Instructions for P2

1. **Implement P2 native runtime backend (`p2_deferred_hooks` + `main` CRT/startup):** provide real BananaOS SDL2/GLES/ALSA/input/thread/FlashRAM/SRAM implementations for the 12 MM / 8 OoT `PortRgds_*` hooks and native `main` entry point calling `Main`.
2. **Generate XML-backed asset headers & first-boot layout:** wire `source_assets.py` declaration/storage-reservation outputs into generated headers and `.rgds.asset.<segment>` linker sections so `missing-header` (605 MM / 475 OoT) and `GENERATED_SOURCE_BLOCKED` (900 MM / 975 OoT) resolve without embedding proprietary ROM payloads.
3. **Full title link & cross-SDK verification:** compile via `rgds-port.py prepare-objects`, link via `rgds-port.py link-objects`, audit via `source_assets.audit_first_boot_elf` + `source_vrom.py` + `rgds-port.py compat` against both `0.5.3.6` and `0.6.0` SDKs, and validate on physical BananaOS hardware.
