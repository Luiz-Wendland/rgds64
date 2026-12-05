# RGDS-Port roadmap and phase acceptance

## Active execution plan — P2 integration recovery

**Current gate: corrective review of P2.1–P2.9. P2.10 cumulative integration has NOT started.** This section supersedes older P2 acceptance
summaries below; the latter record historical implementation/test reports, not
production acceptance. Preserve the original P0–P5 milestones and P2.1–P2.10
numbering. Do not start P3 or another console/architecture yet.

Baseline: AGY published P2.4–P2.7 at `4b77501`, P2.8–P2.9 at `0bf53dd`.
Follow-up corrections `6ea904b` (explicit diagnostic video, reject unsupported
GBI/unterminated lists) and `f3d404d` (single authoritative save envelope)
are published but have not yet had their complete host/SDK regression suites
rerun. The local AGY workspace and its unfinished P2.10 edits are not available
to the remote reviewer. Do not reset, overwrite or claim those edits.

### Planned P2.10 execution order (after subsystem correction)

The entries below are prospective integration gates, not work already accepted. First correct and validate the individual P2.1–P2.9 subsystems; do not count corrective commits as beginning P2.10.

| Gate | Scope / action | Exit evidence |
| --- | --- | --- |
| P2.10.1 | Baseline and corrective regression: review the two follow-up commits, run exact changed C tests, ASan/UBSan, existing P1/P2 suites; preserve AGY work | Clean build, negative tests, immutable SHA and logs; no regressions |
| P2.10.2 | P2.3 real title asset providers + P2.2 startup/DMA: connect actual MM and OoT builders; generate declarations/storage contracts without ROM; audit VROM mapping, lifetime, scheduler and Main/Graph_ThreadEntry | Real donor compile census and selected-object closure; explicit address translation; ROM-free build; real extraction comparison only with legitimate local ROM, otherwise pending |
| P2.10.3 | P2.4 + P2.6 real graphics/presentation: integrate existing donor interpreter and RGDS64 adapter; use shared Dobra and existing display owner; connect SDL input/touch | A real GLES/EGL submission and pixel readback in test, real two-layer composition, no diagnostic decoder/headless in production; hardware presentation/touch smoke when available |
| P2.10.4 | P2.5 + P2.7 audio and persistence: integrate SDL PCM sink and validated donor synthesis; validate saves/FlashRAM recovery and compatibility, failure propagation | Actual SDL device/queue path, reference PCM comparison, interrupted write/restart tests and raw-save import/export; hardware audio smoke when available |
| P2.10.5 | P2.1/2.8/2.9 wiring: explicit game descriptor + subsystem ownership/dependency graph; menu/settings/overlay/frame clock connected to real providers | All required hooks and vtables have real owners; missing provider prevents launch; settings affect real runtime; logic/presentation cadence validated; GPU utilization not inferred from clock |
| P2.10.6 | Cumulative integration and handoff | Full P0/P1/P2 regression, real donor selection/link/startup to available boundary, reproduced non-PIE AArch64 ELF + GBI/VROM/provenance audits, SDK compatibility and explicit hardware evidence/remaining blockers |

P2.10.3 and P2.10.4 may proceed in parallel after the baseline is clean;
P2.10.2 owns title asset and startup dependencies. Do not rebuild the same
graphics, audio, layout or pacing engine under a new name. Use the audited
local/GitHub sources in REUSE.md; pin revisions and distinguish tested
production code from experimental branches. Preserve the original project
license/credits and the user-defined two-screen, GLES/Panfrost, 320x240/60 Hz
presentation target (original logic cadence, interpolation only where supported).

### Status and evidence ledger

| Phase | Module state | Integration / acceptance |
| --- | --- | --- |
| P0/P1 | Structural foundation reported accepted | Full title link not proven |
| P2.1 | Lifecycle fixes `77150f4`; new fault test and updated original lifecycle suite PASS on host ASan/UBSan | Real title startup and full registration pending |
| P2.2 | VROM/overlay capacity and atomic registration fixes `b5a703d`; 1552/606 synthetic rows PASS on host ASan/UBSan | Real donor blocking/lifetime and startup pending |
| P2.3 | Container/VROM/cache corrections; donor flex/path/collision/NES message corrections PASS in targeted host tests, AArch64 layout assertions PASS | Scene/audio contracts, full suites, real MM/OoT builders, generated-source closure and real ROM comparison pending |
| P2.4 | Diagnostic decoder only; production path explicitly rejected | Real RGDS64/GLES adapter and validated render output pending |
| P2.5 | Audio core and sink interface implemented; mock tests reported | Actual SDL/ALSA output and donor PCM fidelity pending |
| P2.6 | Layout/input module implemented; isolated tests reported | Shared Dobra, real display/event/touch path pending |
| P2.7 | Save module implemented; corrected transaction candidate published | Re-test corrected envelope, migration/recovery and game integration |
| P2.8 | Menu/overlay module published; isolated tests reported | Connect options/rendering/telemetry to real runtime |
| P2.9 | Pacing module published; isolated tests reported | Connect real title frame loop; no physical FPS claim |
| P2.10 | Not started | Await corrective review and real backend/provider closure |

Each gate reports separately IMPLEMENTED, INTEGRATED, TESTED_HOST,
TESTED_ARM64 and TESTED_HARDWARE (with exact revision, test, environment and
outcome); unavailable evidence is PENDING, not PASS. A mocked backend can
verify a contract but cannot certify production integration. An excluded
donor candidate is not a compiled object, and diagnostic counts are not
approved title object counts. Keep all known generated-source blockers
visible. A P2 framework gate may be accepted without full P3 gameplay only
if the actual integration boundary and remaining game-specific blockers are
explicit and validated; do not claim a complete playable title or release.

### Corrective review evidence

- P2.1: the exact updated original `test_runtime_lifecycle.c` suite also passed on host GCC with ASan/UBSan after `77150f4`; this supplements the focused fault test.
- P2.3: removed implicit flat-cache/VROM aliasing. The exact changed bridge/state fragment and original public header were compiled with GCC `-std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie`; explicit mapped read, no provider, invalid range, null destination, zero size and uninitialized state passed. The expanded full firstboot regression is committed but still requires execution with the complete runtime. Actual title-specific providers and cache-only provenance remain open.
- Earlier video/save fixes are published candidates, not regression-approved. No private CI or SDK downloads used.

### Working constraints

Public branch `feat/rgds-port-convert` only. Reuse local donors/SDK/cache.
No private Actions builds, no new CI trigger markers without authorization,
no repeated SDK download, no ROM/payload/credential publication, no force
push, no kernel/Vulkan changes. Review/test each consolidated checkpoint
before publishing; verify remote SHA. Do not treat a commit hash alone as
evidence of tests. Reconcile existing local commits before any further push.


## Original roadmap (P0–P5)

The agreed milestones were P0 reproducible foundation; P1 structural ARM64 conversion; P2 shared runtime; P3 first complete MM port; P4 conversion/distribution; P5 generalization/maturity. P1 encompasses GBI, LP64, matrices, DMA, endian/alignment, platform API adaptation and automatic diagnostics. P2 provides actual GLES, audio, input/touch, dual screens, menu, performance and BananaOS compatibility. The target is source-oriented conversion, not a binary translator. Do not equate a source fixture with an accepted game.

## P1 — structural roadmap

The exact decimal subdivision beyond the already executed phases was not recorded in the original repository; this file formalizes the remaining work instead of claiming it was previously agreed verbatim.

| Stage | Scope | Acceptance |
| --- | --- | --- |
| P1.1 | scalar and hosted LP64 ABI | actual donor headers and two-SDK probes |
| P1.2 | fixed-point matrices and real producer/consumer paths | golden numerical/word tests; original negative controls |
| P1.3 | guest/native addresses, dynamic/static GBI, S2DEX | checked address transport, static relocation tests and actual renderer compile |
| P1.4 | DMA, VROM, endian/alignment, overlays | structural tests, linked storage auditor; real asset semantics remain integration obligations |
| P1.5 | platform API contracts and conversion selection | below |
| P1.6 | proposed remaining structural whole-source census, build graph and diagnostics | real TU compilation and unresolved dependency attribution, full static-marker/asset ABI census, no silent stubs |
| P1.7 | proposed structural integration gates for title preparation/link | actual reproducible link path, asset provenance and wire/host separation; do not certify the full game before later gates |

P1.4 structural CI: [47519237789](https://github.com/Luiz-Wendland/rgds64/actions/runs/47519237789), commit eaebe8a2. No physical/game/ROM-free release accepted.

## P1.5 detailed exit criteria

1. Native queue and monotonic time contracts. Use real donor headers, preserve pointer width and the original tick domain. Reject invalid ring state; do not silently implement blocking waits as concurrent N64 threads.
2. Timer/event/sleep contracts. Actual timer delivery, rearm/cancel, wrap, failure/overload accounting, host sleep without truncation and explicit owner pump; no false successful no-op. Explicitly classify blocking and lifetime constraints.
3. Scheduler and thread boundary. Native typed OSTask dispatch, completion after real execution, no opaque 64-byte memcpy or unsupported task silently succeeding. Document donor cooperative scheduling, startup, cancellation and wake obligations. No fake worker callbacks; audit actual thread consumers before title acceptance.
4. PI/AI/save API boundary. Preserve raw ROM bytes and checked DMA route, reject unsupported writes/routes, preserve native task and message ABI; discover actual save and audio backend obligations. Real device/PCM persistence belongs to P2/P3, not fake success.
5. Source capability and build-selection census. Distinguish supported structural transformations from unresolved hardware, guest threads, timers, audio/assets, save and platform dependencies. Bind source revisions and rules; report blocked call sites/build units. Keep all previous regressions, actual renderer and VROM map TU, host UBSan and both registered SDK links/audits mandatory. Require actual relevant native TUs where their complete dependency closure is available; report any blocked units rather than substituting probes.

The two SDKs are registered candidates, not an exclusive version whitelist. Physical compatibility, dual-screen interaction, gameplay, real 60 FPS with original logic cadence, ALSA output and actual save persistence remain later runtime gates. No global __3DS__, PICA200, Vulkan or kernel changes. No release before ROM-free ELF/ZIP audits and physical acceptance.

### P1.5 closure checklist (implementation candidate)

- Native queue, clock, timer/event, sleep and typed task boundaries: rules and tests implemented.
- Thread lifecycle: explicit native owner/backend contract; no silent no-op or arbitrary guest entry execution. Actual role classification and BLOCK call-site progress are runtime obligations.
- PI/AI, SRAM and MM FlashRAM: checked structural APIs with required native backend hooks. No storage/audio device acceptance.
- Source census and actual TU checks: implemented; unknown guards and mixed legacy compile failures reported, not hidden. Final game build selection and link remain blocked until those obligations are solved.
- Structural acceptance requires cumulative host and both registered SDK runs on the final candidate. No P2 implementation or change to the RGDS64 renderer is part of this phase.

### P1.6 acceptance (structural diagnostics)

P1.5 structurally accepted on 34aa24bc / CI 47521830302. P1.6 must identify every donor-selected source and declared generated asset, explicitly reject legacy backend selection, diagnose every present candidate C TU under both registered SDKs, record actual preprocessing dependencies, static-marker coverage and object-level undefined/duplicate symbol attribution. Missing/generated or blocked sources remain visible; no claim of successful whole-title compilation. Verify the graph and diagnostics with positive/negative controls and cumulative CI. P1.7 remains responsible for closing the reproducible native title preparation/link path. No renderer changes or P2 backend implementation here.

### P1.7 structural preparation and link gates

1. Reuse existing P1.6 receipts offline. Bind the candidate graph, donor revision, converted tree, diagnostic hash and SDK identity. Require explicit reviewable source selection; retain blocked units and missing generated sources.
2. Close real source selection and dependency providers, including native startup, generated headers/sources, linker metadata, required runtime hooks and exact firmware library closure. Record asset provenance and wire/native storage separately.
3. Produce reproducible AArch64 objects from locked sources and audited public inputs; retain hashes and static GBI record receipts. Never manufacture absent assets or fake runtime implementations.
4. Implement controlled non-PIE title link with complete selected object closure, seal static GBI records, audit native VROM sections, and check the same ELF against supported firmware rootfs. Reject incomplete link; actual runtime and release acceptance remain downstream.

First lot implements the offline consistency/selection/dependency report and synthetic negative controls. The explicit selection is unreviewed, and successful receipt parsing is not a link pass. The prior P1.6 cumulative acceptance remains independent. No new SDK download or CI run is required for the offline tests.

P1.6 accepted at cccbec9 / CI 47522988687 (attempt 2). P1.7.1 offline receipt preparation tested against all four real donor/SDK report sets. P1.7.3/4 native object/link primitives have a passing local AArch64 two-TU fixture and rejection controls; real donor selection, asset provenance, nonzero-marker combined link and title-specific final audit remain open. No new CI or SDK download was started.

P1.7.2 first source closure lot: exact OoT hosted math/assertion and icon VROM header fixes, MM native segment storage declaration. Positive and negative region probes passed on host; full donor compilation remains unverified. Do not mark this phase complete while actual title selection, generated assets and native link remain blocked.

P1.7.4 combined nonzero-marker AArch64 fixture passed on host with the exact existing static lowering/sealing implementation. Actual title link and VROM/asset provenance still blocked; no new SDK CI, no full-game claim.

P1.7.2 MM message type/payload split implemented (two exact donor rules), host positive/negative/UBSan controls passed. No generated text was copied or invented. Full candidate coverage after the split and actual title link remain pending.

P1.7.3 public declaration-only asset overlay: seven exact OoT XML profiles, 297 texture declarations, with pinned extractor/type metadata and local ARM64 positive/negative controls. No payloads and no game link. Actual donor/SDK coverage and remaining generated headers still pending.

P1.7.3 geometry declaration generator implemented for five exact OoT object descriptors; actual ARM64 synthetic compile and rejection tests passed. 333 additional declarations, no inferred display list lengths, collision data, or storage. Real donor compilation and remaining source/payload closure are still open.

P1.7.2 additional pinned MM math and OoT sequence-channel identity rules: local exact-region positive/negative UBSan tests passed; full donor compile counts not yet measured.

P1.7.3 object preparation strengthened with mandatory compiler-discovered dependency hash verification. Local ARM64 reproducibility and negative header provenance controls passed. Actual complete donor objects and generated asset storage remain open.

P1.7.2 selection accounting and known generated provider attribution tested against all four P1.6 receipts. Startup and backend hook obligations remain blocked. P1.7.2 and P1.7.3 remain open until real donor coverage, native object selection and actual generated-asset preparation are accepted. Host-only public validation is now available to check donor transformations without SDK downloads.

P1.7.2 source closure & ARM64 diagnostic lot (Buildroot GCC 14.3.0, BananaOS v0.5.3.6 SDK): 13 new exact-context rules (6 MM + 7 OoT) raised `OBJECT_DIAGNOSTIC_PASS` to 233/849 MM (616 blocked: 605 `missing-header`, 11 `pointer-width`) and 332/818 OoT (486 blocked: 475 `missing-header`, 11 `pointer-width`). Remaining `pointer-width` blockers (11 MM audio/microcode/fault; 11 OoT audio/microcode/N64 overlay), `asset-or-generated-header` dependencies (318 MM / 349 OoT), `GENERATED_SOURCE_BLOCKED` (900 MM / 975 OoT), missing `main` startup provider, and `p2_deferred_hooks` (12 MM / 8 OoT) remain open.

P1.7.3 structural asset preparation & incremental object pipeline lot: `source_assets.py` classifies all 10 asset categories across 4 separated stages (`declaration`, `storage_reservation`, `reconstructed_content`, `final_validation`) with `distributable_embeds_payload=False` and `FirstBootReconstructor` for user-supplied ROMs; `source_object_inputs.py`, `source_link.py`, `source_build.py`, and `rgds-port.py prepare-objects` implement incremental `ET_REL` object preparation reusing cached objects only on matching source, `-MD` dependency hashes, flags, compiler, SDK, and rules, separated from `build-probe/` diagnostics. Full title link (P1.7.4) and runtime backends (P2) remain open.

P1.7.4 structural link & closure lot: 20+ new exact-context LP64/audio rules resolved all 22 residual `pointer-width` errors (0 remaining; MM `OBJECT_DIAGNOSTIC_PASS` 244/849, 605 `missing-header`; OoT 343/818, 475 `missing-header`). `source_link.py`, `source_build.py`, and `rgds-port.py link-objects` enforce non-PIE `ET_EXEC`, `PT_LOAD <= 0x100000000` (32-bit GBI compatible), `link_from_preparation` diagnostic separation, and cross-workspace ELF reproducibility; `source_static.verify_sealed` and `source_assets.py` (`bind_vrom_storage`, `audit_first_boot_elf`) enforce `.rgds.asset.*` VROM bounds, static GBI seal verification, and `distributable_embeds_payload=False`. Local SDK `v0.5.3.6` `provenance.txt` restored with verified DSO SHA-256 digests (`archive_hashes_checked=true`, all 3 DSOs verified). Full donor executable link remains explicitly blocked on P2 runtime (`main` CRT/startup, 12 MM / 8 OoT `p2_deferred_hooks`, and first-boot/generated asset headers).

## P2 — historical implementation roadmap (ARM64/Linux: RG DS Plus & BananaOS)

Historical local reports; current acceptance and execution order are in the active plan above.

Target: shared, reusable C11 runtime across games (not MM-specific), targeting ARM64/Linux (RG DS Plus and BananaOS), dual-screen architecture, and 320×240 at 60 FPS for compatible N64 titles while preserving original logic cadence. No Vulkan, no kernel modifications, no unnecessary `rgds64` renderer changes, and no embedded proprietary ROMs/assets.

| Stage | Scope | Real Contracts & Dependencies |
| --- | --- | --- |
| P2.1 | Startup, lifecycle & runtime foundation | Versioned ABI (`v2.1.0`), native Linux `main` CRT (`rgds_crt.c`) -> donor `Main`, lifecycle state machine + DAG subsystem init/rollback + LIFO resource cleanup, fail-closed `PortRgds_*` dispatchers (8 shared + 4 MM FlashRAM), incremental `prepare-objects`/`prepare-runtime` & non-PIE `ET_EXEC` `[0x10000000, 0x80000000)` link integration |
| P2.2 | Memory, DMA, VROM, threads, timers & events | `PortRgds_CurrentThread`, `PortRgds_ThreadTransition` (reconciling `Main()` `osDestroyThread(&gGraphThread)` vs `Graph_ThreadEntry(0)` under cooperative `osRecvMesg`), `PortOverlayStatics_Init`, `Locale_Init` (OoT + MM gap), `PortGame_SystemHeapRegion`/`arena_shim` low-address arena, `CLOCK_MONOTONIC` timer pump |
| P2.3 | First-boot asset reconstruction | `source_assets.py` `FirstBootReconstructor` + `.rgds.asset.<segment>` sections resolving 605 MM / 475 OoT `missing-header` and 900 MM / 975 OoT `GENERATED_SOURCE_BLOCKED` from user-supplied ROMs without embedding payloads |
| P2.4 | RGDS64 / GLES / Panfrost integration | `PortRgds_RunGraphicsTask` (`OSTask` -> GBI -> `rgds64`), `osViSwapBuffer`, single-owner-thread `rgds64_attach_current` EGL/GLES3 context ownership |
| P2.5 | Audio & synchronization | `PortRgds_RunAudioTask`, `PortRgds_AudioSetRate`, `PortRgds_AudioQueuedFrames`, `PortRgds_AudioSubmit` (ALSA/SDL2), plus MM `PORT_MM_AUDIO` synthesis readiness |
| P2.6 | Controls, dual screens & touchscreen | `PadMgr` native input, dual-screen presentation/layout, and RG DS Plus touchscreen mapping |
| P2.7 | Saves, persistence & suspension | `PortRgds_SramTransfer` (shared 32 KiB) + 4 MM-only `PortRgds_Flash*` atomic persistence hooks, plus runtime suspend/resume persistence |
| P2.8 | Menu, settings & overlay | Native runtime menu, settings persistence, and non-intrusive overlay |
| P2.9 | Performance & frame pacing | 320×240 @ 60 FPS pacing while preserving original N64 logic cadence, full title `prepare-objects` -> `link-objects` (`[0x10000000, 0x80000000)`, static GBI seal, `audit_first_boot_elf`, `source_vrom.py`) |
| P2.10 | Cumulative validation | Cross-SDK verification (`0.5.3.6` and `0.6.0`; note `0.6.0` not present locally) and physical BananaOS / RG DS Plus hardware acceptance |

P2.1 acceptance: shared C11 runtime (`rgds-port/runtime/`), versioned ABI (`2.1.0`), native `main` CRT with donor-style `Main` entry, DAG init with cycle/partial-init rollback, LIFO resource cleanup, fail-closed `PortRgds_*` dispatchers (zero fake no-ops), strict `[0x10000000, 0x80000000)` `PT_LOAD` non-PIE `ET_EXEC` pipeline integration, host ASan/UBSan + ARM64 `qemu-aarch64` verification, and P1 regression preservation.

P2.2 acceptance (P2.2.1–P2.2.5): infrastructure reuse audit recorded in `REUSE.md` across local checkouts (`rgds64`, `oot-rgds-wt-unified`, `oot-rgds-native`, `sm64ex-bananaos-experimental`, `mm-3ds-reference`, `oot-3ds-reference`, `rgds-dual-screen-ports`). Implemented `RGDS_SUBSYS_CORE` (`rgds_memory.c`, `rgds_dma_vrom.c`, `rgds_events.c`, `rgds_scheduler.c`, `rgds_core_subsystem.c`): low-address `mmap` arenas strictly verified in `[0x10000000, 0x80000000)` with checked `rgds_addr_to_gbi_word` (no blind `u32` truncation), typed N64/ARM64/VROM addresses, 16-entry segment table, `PortDma_Init`/`PortOverlayStatics_Init`-aligned VROM & overlay statics management (explicitly rejecting `reconstructed == false` without fabricating assets), cooperative/priority N64 scheduler + `OSMesgQueue` blocking/deadlock detection binding `PortRgds_CurrentThread` and `PortRgds_ThreadTransition` (resolving `Main()` `osDestroyThread(&gGraphThread)` -> `Graph_ThreadEntry(0)`), and `CLOCK_MONOTONIC` 46.875 MHz cooperative timers with cancel/rearm/coalescing/suspend. Verified on host ASan/UBSan, ARM64 `qemu-aarch64`, `runtime-p2_1.py`, `runtime-p2_2.py`, and all 14 P1 regressions.

P2.3 acceptance (P2.3.1–P2.3.8): reuse audit updated in `REUSE.md` (`native_external_load.c`, `collision.ld`/`NOBITS`, `audio_extract.py`, OoT XML vs MM `.yar` family profiles). Implemented `RGDS_SUBSYS_ASSET_RECON` (`rgds_recon_gfx.c`, `rgds_recon_game.c`, `rgds_firstboot.c`) and Python ROM/first-boot tooling (`source_firstboot.py`, `source_vrom.py` explicit `allow_nobits=True` mode): `.z64`/`.n64`/`.v64` byte-order normalization + donor MD5/IPL3 CRC validation, graphics reconstruction (Textures/TLUT with CI dependency check, `Vtx`, `Mtx`, `DList` scanning to `G_ENDDL` with `[0x10000000, 0x80000000)` segmented relocs), structural LP64 reconstruction (44B->72B `CollisionHeader`, skeletons/limbs, anims, scenes/paths/cutscenes, messages, audio-prep without P2.5 playback), atomic cache publish/invalidation, `rgds_vrom_bind_reconstructor` + `mprotect(PROT_READ)` `NOBITS` sealing, progress callback, and MM/OoT donor diagnostics. Verified on host ASan/UBSan, ARM64 `qemu-aarch64`, `runtime-p2_1..p2_3.py`, and all 14 P1 regressions; live-ROM extraction comparison remains pending local user-supplied ROM (`no_local_rom_skipped`).

P2.4–P2.7 acceptance (runtime subsystems):
- P2.4 (`RGDS_SUBSYS_VIDEO`, `rgds_video.c`): single-owner-thread GLES3/EGL (`rg64_attach_current`/`rg64_present_color` compatible ops + headless/software-verified GBI/RDP state, shader/TMEM LRU caches, `PortRgds_RunGraphicsTask`), host ASan/UBSan + ARM64 `qemu-aarch64` PASS.
- P2.5 (`RGDS_SUBSYS_AUDIO`, `rgds_audio.c`): stereo s16 PCM ring (`MAX_QUEUED_FRAMES = 6400`, `START_FRAMES = 1024` prebuffer, `gPortAudioMargin = 256`), underrun/drop/resync accounting, `aspMain` Acmd interpreter, pluggable sink (no silent failure masking), and all 4 `PortRgds_Audio*`/`RunAudioTask` hooks, host ASan/UBSan + ARM64 `qemu-aarch64` PASS.
- P2.6 (`RGDS_SUBSYS_INPUT`, `rgds_presentation.c`): Dobra dual-screen presentation (`swap_failed` latch/recovery), per-game bottom callback, `320x240` touch transforms, RG DS Plus physical mapping + axial/radial deadzones + remapping + rumble, BananaOS hotkeys (no `F+X`/`F+Y`), host ASan/UBSan + ARM64 `qemu-aarch64` PASS.
- P2.7 (`RGDS_SUBSYS_SAVE`, `rgds_save.c`): atomic `temp`+`fsync`+`rename`+dir-`fsync` + `.bak` + CRC32, 32 KiB SRAM (`PortRgds_SramTransfer`), 128 KiB MM FlashRAM (`PortRgds_FlashOpen/Read/WriteAtomic/Erase` preserving `dst` on `FlashRead` failure), autosave gate, suspend/resume flush, fault-injection recovery, host ASan/UBSan + ARM64 `qemu-aarch64` PASS.
P2.8–P2.10 remain open.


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
