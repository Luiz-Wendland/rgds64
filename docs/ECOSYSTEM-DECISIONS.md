# RG DS ports — ecosystem decision ledger

Audit snapshot: 2026-12-02. This is a **development coordination and evidence
ledger**, not a release declaration. Read this before starting work on a
renderer, presentation backend, or game recipe. Supersede decisions by adding
the new evidence, not by restarting an abandoned architecture under a new name.

## 1. Evidence and coverage

Sources: connected repository inventory, branch refs, selected recursive Git
trees, content hashes, compare results, renderer/platform/runtime code and
contracts, issue discussions, published log excerpts, PRs, workflow results
and the MK64 failed-job log. Exact revisions matter. This is an architecture
and evidence audit, not a line-by-line verification of every upstream file.
For example the Shipwright dev tree alone contains 25,115 blobs. No new
physical test or private full-game rebuild was performed. Some externally
linked Gist logs were inaccessible; their published issue summaries are
identified as such. No ROMs, asset caches, saves, or private build contents
were inspected or copied into this document.

Use these states:

- **Development baseline**: selected line to work on; not necessarily playable,
  stable, or release-ready.
- **Frozen control**: keep source, immutable SHA, build receipt and evidence.
  Do not add new features here.
- **Candidate**: a specific implementation or hypothesis awaiting its stated
  gate. No global enabling or auto-promotion.
- **Retired strategy**: stop routine development along this path. Keep source
  and useful tests; reopening requires new evidence and a recorded decision.
- **Unknown**: missing access or evidence; not a rejection.

Evidence classes: source contract, host/ROM-free fixture, ARM64/SDK/QEMU
CPU/loader gate, private full-game build, physical boot/gameplay observation,
controlled hardware A/B. These are different classes. An accepted swap is
not a physical flip or a unique frame, and QEMU/llvmpipe is not Mali timing.

## 2. Portfolio and ownership

| Project | Role | Decision |
| --- | --- | --- |
| [RGDS64](https://github.com/Luiz-Wendland/rgds64) | N64 GPU renderer, native adapters, per-game recipes, shared native platform modules | Keep one renderer development lane, plus separate game recipes and controls; do not force a shared renderer on every game. |
| [Dobra](https://github.com/Luiz-Wendland/dobra-rgds) | Generic dual-panel layout, composition, touch mapping, content retention, presentation diagnostics | Keep independent. Optional adapters only. Never make the core depend on RGDS64 or on game logic. |
| [oot-rgds-test](https://github.com/Luiz-Wendland/oot-rgds-test) | OoT runtime, local assets/ABI, interpolation inputs, game behavior | Active native-clean descendant; keep ARM32 software as immutable working/control path. |
| [shipwright-rgds](https://github.com/Luiz-Wendland/shipwright-rgds) | Independent Shipwright/LUS engine port and profiling reference | Freeze competing OoT development for now; retain existing functional package, independent source, notices, and measured/reference techniques. No whole-engine merge. |
| SM64 recipe (inside RGDS64) | Native PC Fast3D/GLES port | Keep the existing native renderer. Shared platform and menu improvements are allowed after targeted comparison. |
| MK64 recipe (inside RGDS64) | Native ARM64 game, software rasterizer, GLES display | Prioritize stability and original HUD/game behavior. Keep software renderer; Next integration is a separate candidate, not prerequisite. |
| [zelda3-rgds](https://github.com/Luiz-Wendland/zelda3-rgds) | Released, separate dual-screen SNES reimplementation | Preserve working package and game-specific UI. Optional Dobra experiment only when a measurable problem warrants it. |
| [eReaderDS](https://github.com/Luiz-Wendland/eReaderDS) | Upstream-derived multi-firmware ebook reader | Independent app and reference for side layout, backlight handoff and input. Do not force Dobra/Next into LÖVE/Lua. |
| [rgds-dual-screen-ports](https://github.com/Luiz-Wendland/rgds-dual-screen-ports) | Public evidence-based catalog | Keep catalog separate from code, experiments and private build artifacts. Do not list speculative ports as releases. |
| Private input/build repositories | User-owned input and isolated private builds | Keep private and per-game. Never copy ROM-derived executables/caches/saves into public repos or artifacts. Share source-only recipes and non-sensitive receipts, not data. |
| ClipCut, cybersecurity coursework, profile | Unrelated applications/learning/profile | Independent; do not consolidate them into the handheld projects. |

Older standalone SM64/TMC/MK64 repository names were not accessible via the
connected account at the audit snapshot. They are unknown, not assumed
deleted, archived, or superseded based only on an HTTP 404.

### Dependency boundaries

- BananaOS owns SDL/DRM/GBM, panel/backlight handoff and physical scanout.
  The official Ports launcher establishes display ownership and performance
  policy. A GPU fence is not a release notification from DRM.
- Dobra core owns stacked layout/fit, input-coordinate conversion, borrowed
  layer composition and optional presentation scheduling. No game state, ROM,
  audio, N64 microcode, or physical buffer ownership.
- RGDS64 renderer owns GPU targets, texture/shader state, ordered draws and
  N64 semantics. Its native adapters own VI, guest addresses, interpolation,
  synchronization and renderer-specific resource lifetime.
- Shared native platform code (currently RGDS64 ports/common) owns SDL
  lifecycle, checked swap, controller/menu shell, PCM, launch guard and
  platform telemetry. Keep it usable independently of the N64 renderer.
  **Do not create another repository for it now.**
- Each port owns gameplay, original simulation rate, art, map/inventory,
  save semantics, controls and title-specific fallbacks.

Dobra may optionally adapt to RGDS64. When RGDS64's OoT integration links
Dobra, it must link only the independent core (as the current branch does),
with Dobra's Next/SDL adapter options disabled. No circular FetchContent,
second SDL window/context owner, extra process, or duplicated source copy.
Use one top-level dependency lock and pinned, compatible revisions.

## 3. Selected lines and branch register

These are audit dispositions, not automatic branch renames or merges.
Short SHAs identify the snapshot; use the full Git object ID in build
manifests. Keep current installed known-good packages separately.

### RGDS64 renderer/OoT

| Branch | Tip | Disposition |
| --- | --- | --- |
| main | ea8212f (pre-ledger) | Coordination entry point, not a renderer build target. |
| dev | 4a051de | Frozen historical replay/bridge predecessor. |
| experimental/rgds64-next | 4b5181c | Frozen original Normal/Next A/B reference. |
| experimental/rgds64-next-foundation | 463129a | Selected renderer development baseline; PR #8 still experimental. |
| experimental/oot-foundation-fi | d02b7a6 | Frozen FI-only comparison/control; ancestor of Dobra-FI. |
| experimental/oot-dobra-fi | 01ffc3c | Active OoT integration candidate; keep independent toggles for Dobra and FI. |
| experimental/native-runtime | 88e4387 | Historical ancestor; no parallel new runtime. |
| experimental/oot-fidelity-depth | 2b0c395 | Historical ancestor; transfer tests only if missing. |
| fix/oot-native-fidelity | 6e01090 | Historical ancestor; no second fidelity lane. |
| experimental/oot-native-clean | 52c5bf7 | Divergent prior bring-up; frozen, review unique fixes individually if needed. |
| experimental/oot-native-60 | 44576e1 | Divergent FI donor/reference; no second active 60 Hz line. |

Verified ancestry: Foundation is 50 commits ahead of Next (0 behind) and
87 ahead of dev (0 behind). OoT Dobra-FI is 9 ahead of Foundation (0 behind)
and 4 ahead of Foundation-FI (0 behind). It already incorporates the latter
line. The older native-60 branch diverged (78 ahead/2 behind when compared
to Dobra-FI); native-clean diverged from Foundation (74 ahead/12 behind).
Do not wholesale-merge divergent histories because some code was useful.

### RGDS64 SM64/MK64 and evidence

| Branch | Tip | Disposition |
| --- | --- | --- |
| experimental/sm64-native-enhancements | 12d4990 | Selected SM64 integration candidate (native Fast3D/GLES). |
| experimental/native-portability | f2dc3ca | Frozen ancestor, hardware overlay reference. |
| experimental/sm64-60fps-arm64 | 741792d | Frozen 60-swap/s hardware reference. |
| experimental/miyoo64-arm64 | c9e3200 | Frozen initial recipe/reference. |
| experimental/sm64-rgds-menu | e407db5 | Frozen prior menu line; recover missing behavior selectively. |
| experimental/sm64-enhancements | b874086 | Frozen prior enhancements; not blanket-merge material. |
| experimental/miyoo64-rgds64 | 3f47ea6 | Adapter research reference; selected parts already brought into Foundation P3. |
| fix/mk64-stability-baseline | 8a735da | Selected MK64 stability/HUD candidate; dedicated CI is red. |
| experimental/mk64-arm64-gate | 52760cb | Frozen prior gate + one unique benchmark commit to evaluate separately. |
| evidence/diagnostic-4 | 7a7d35c | Immutable evidence. |
| evidence/issue-2-384f4c6 | 091ef77 | Immutable evidence. |
| evidence/issue-2 | 5ce53a5 | Immutable evidence including comparison.json and GPU logs. |
| evidence/oot-fi-software-gles | 1709a2c | Immutable FI comparison images; not a performance result. |
| evidence/sm64-red-overlay-f2dc3ca | 3e08267 | Immutable panel captures. |
| evidence/zc-2ff8cc5 | 7369a44 | Immutable scanout captures; not synchronized GPU snapshots. |

SM64 enhancements and Foundation diverged by 54 and 74 commits
respectively. SM64 enhancements is 44 ahead of native-portability, but
diverges from the earlier SM64 menu/60/enhancement branches. MK64 gate and
stability branch diverged: gate is 1 ahead/7 behind. The gate's unique
delta adds external benchmark scripts/tests and a small recipe adjustment;
evaluate that commit separately after stabilizing MK64. The older MK64
tree also has a partial SM64 recipe; it is not the canonical SM64 build.
Do not merge any complete game branch into Foundation.

### oot-rgds-test

| Branch | Tip | Disposition |
| --- | --- | --- |
| main | 3f46ea6 | Frozen ARM32 NEON software/ARM64 audio reference. |
| experimental/rgds64-dobra-fi | e478c2b | Active ARM64 runtime candidate; renderer 01ffc3c, Dobra 28776b7. |
| experimental/rgds64-native-fi | a3c95a2 | Frozen FI-only control. |
| experimental/rgds64-next | e2a16d1 | Frozen historical Next A/B control. |
| experimental/native-clean | 458bd09 | Frozen minimal ARM64 baseline lineage. |
| fix/native-clean-fidelity | 189ee57 | Frozen ancestor. |
| experimental/oot-fidelity-depth | 80b31ac | Frozen ancestor. |
| experimental/gpu-zero-copy | 5b1f20f | Retired mixed-process graphics strategy; keep traces/fixtures. |
| experimental/arm64-local | 1ab91a4 | Frozen divergent diagnostic line. |
| experimental/arm64-rgds64 | 6c54a72 | Frozen divergent diagnostic line. |
| experimental/arm64-runtime | dcbc896 | Frozen divergent diagnostic line. |
| experimental/arm64-shared-platform | 025fab9 | Frozen divergent diagnostic line. |
| fix/arm64-diagnostic-resume | f8d5a2f | Frozen divergent ABI diagnostic line. |

The active line is 12 ahead of native-clean, 5 ahead of Next and 2 ahead
of native-FI (all 0 behind). Old diagnostic branches split from donor
2a7f379; the active line has 19 commits since that ancestor and older
lines have 41–110 unique commits (main has 23). Unique commits do not imply
missing required fixes: native-clean deliberately rebuilt from the donor
and selectively ported ABI changes. Review the specific missing behavior
rather than reintroducing a mixed graphics architecture.

### Dobra / Shipwright / independent applications

- Dobra main af65b43 is the shared-library/diagnostic baseline. The
  experimental/smoke-package branch 1093491 is 1 ahead/2 behind main;
  compare only the packaging script, CMake and validation docs. Do not
  overwrite the newer benchmark implementation or touch-stack correction.
- Shipwright main 269b16e remains the baseline. Dev a0bf49b is 20 commits
  ahead, but the latest observed successful device-oriented build workflow
  was f62de1b5 (run 46546133328). Do not equate a build with playable proof.
  PR #6 and #10 were explicitly closed and archived, not merged. Their
  historical VBO and promotion candidates remain frozen.
- Zelda3 main 2400d08: preserve release and test only optional changes.
- eReaderDS main 8b2b2fe; bookorbit eb045af, downloadable-dictionaries
  f0eedc5, duo-demo 3635228, mac 88818fa and portuguese-dictionary 4e70034
  remain independent upstream/app experiments; no handheld-renderer merge.
  Their individual app features were not exhaustively audited.
- Catalog main 1f85f44: retain its evidence threshold.

## 4. Decision records — what to stop repeating

| ID | Status | Decision and evidence | Reopen only if |
| --- | --- | --- | --- |
| D01 | Retired strategy | ARM32 game + external ARM64 graphics worker, sockets, static mirroring and general IPC. It achieved live gameplay, but has legacy synchronization/readback/ownership costs; native-clean reached gameplay in one process. Retain traces and ABI/regression tests, not the architecture. [RGDS64 #2](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7331472916), [#3](https://github.com/Luiz-Wendland/rgds64/issues/3), [OoT #2 follow-up](https://github.com/Luiz-Wendland/oot-rgds-test/issues/2#issuecomment-7341889218). | A specific required game cannot be ported to native ABI and a measured alternative is unavailable. |
| D02 | Retired default | Standalone KMSDRM upper-only route as the standard dual-screen solution. 68eaaee stopped at first swap, zero completed; same artifact worked on patched SDL offscreen/GBM stack. [Failure](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329565749), [GBM result](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329599601). | Firmware change and isolated success on the exact target; single-panel fallback may stay for compatible modes. |
| D03 | Selected visual reference | Foundation Resident for OoT. Normal reproduces floor glitches; Resident and Receiver-DZ looked better. [Retest](https://github.com/Luiz-Wendland/oot-rgds-test/issues/3#issuecomment-7351762824). Normal is control only. | Same-scene reference demonstrates another mode is more accurate without unacceptable cost. |
| D04 | Candidate, not default | Receiver-DZ, including strict variant. No clear visual advantage over Resident in that retest; extra metadata/copies are not free. Different session lengths do not establish speed. | Matched scene that distinguishes the modes and a cost measurement. |
| D05 | Open, independent | Fog is not fixed by Resident/DZ. [OoT #4 retest](https://github.com/Luiz-Wendland/oot-rgds-test/issues/4#issuecomment-7351763341). No identified failing draw. | Reproduce Kakariko/Hyrule with matching save/camera/lighting; inspect fog selectors/alpha/state first. Do not tune depth to guess at fog. |
| D06 | Retired production strategy; research retained | Per-triangle memory blend (full image scratch copies) and full projected RDP/coverage are not production performance defaults. Foundation describes these as opt-in diagnostics with unresolved semantics/cost. [Closure](https://github.com/Luiz-Wendland/rgds64/blob/463129a1b266c86e5459f9020904fc158ef35ff2/docs/NEXT-CLOSURE.md). No comparable raw hardware slowdown measurement was retrieved in this audit; do not assign a percentage or claim impossibility. | Independent accuracy and matched device timing meet the acceptance gate. |
| D07 | Retain; validated at fixture/replay level | Resident GPU resource lifetime, shader vertex-stage reuse, ordered batches. Historical warm resident interpretation+submission 6.89–11.90 ms versus old repeat 46.59–73.69 ms (different stages/waits; not gameplay uplift). Zero warm shader misses/decodes/target creations in that corpus. [Replay](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329205866). Fixture vertex compile calls 82→1; canonical one-cycle keys 82→2 fragment calls including basic program. [Foundation P2/closure](https://github.com/Luiz-Wendland/rgds64/blob/463129a1b266c86e5459f9020904fc158ef35ff2/docs/NEXT-CLOSURE.md). | Physical performance validation still required. |
| D08 | Candidate | Direct decal depth sampling, regional snapshot copies, tile cache, texture dependency mask/reuse, batch canonicalization, RDP9, donor blend selectors and color quantization. Keep individually toggleable. Logical copied bytes and synthetic equivalence do not prove Mali improvement. | One change, same capture and runtime scene, exact/toleranced image gate and measured work reduction. |
| D09 | Selected strategy; not certified | OoT geometry interpolation at 20/30/60 presentation Hz with original 20 Hz simulation, canonical task once, read-only intermediate pose replay, generation checks and drop-on-budget. Foundation FI → Dobra-FI is one line. No doubling/tripling game ticks; no frame-generation claim for repeated images. | Existing current branch already has fixtures; require matched full-game and device proof before enabling by default. |
| D10 | Retired default | Replace working SM64 Fast3D/GLES just to standardize on Next. [60 Hz report](https://github.com/Luiz-Wendland/rgds64/issues/4#issuecomment-7333449587) and [detailed latest capture](https://github.com/Luiz-Wendland/rgds64/issues/4#issuecomment-7342955751) show good host cadence. | Demonstrate a concrete fidelity/performance/maintenance need that existing renderer cannot satisfy. |
| D11 | Candidate, not default | MK64 GPU renderer replacement. Existing software runtime is the correctness baseline. P3 callbacks compile against donor headers but are not full-game backend compatibility. | Stable race matrix first; isolated whole-game A/B including direct software hooks, visual correctness, audio and saves. |
| D12 | Frozen | Shipwright competing renderer/VBO work: baseline glBufferData remains control. PR #6/#10 explicitly archived unpromoted. [#6](https://github.com/Luiz-Wendland/shipwright-rgds/pull/6#issuecomment-7290682973), [#10](https://github.com/Luiz-Wendland/shipwright-rgds/pull/10#issuecomment-7290684162). | A specific feature or measured bottleneck warrants isolated work; no simultaneous second OoT rewrite. |
| D13 | Retired production strategy | Global disable of depth, fast-math, arbitrary resolution reduction, force overclock/governors, or reordering incompatible draws to gain FPS. Disabling depth brought one historical shadow pixel closer to software, but is not a global correction. [Depth probe](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7328556855). | Explicitly scoped, correctness-tested change, not a global speedhack. |
| D14 | Retired claims | Calling replay FPS gameplay FPS, swaps physical flips, missing GPU busy counters zero, or a successful compile a playable release. | Never: use the measurement's actual definition. |
| D15 | Retired packaging policy | Raw ROM-derived assets, private build contents, or native memory save-state blobs in public packages. Portable raw ARM32/ARM64 save-state compatibility is not established. | Use independent per-title semantic serialization with compatibility/atomicity tests; preserve ordinary saves. |

## 5. What to consolidate — code-level overlap, not blanket merges

Compared file contents/hashes in Foundation 463129a, OoT Dobra-FI 01ffc3c,
SM64 12d4990 and MK64 8a735da. Same filenames with divergent blobs are
not necessarily interchangeable. The shared panel script has the same blob
e00ab942 in all four. Three distinct menu implementations and three distinct
GLES renderer blobs exist; two GL panel compositors exist.

| Component | Current overlap | Selected ownership and migration rule |
| --- | --- | --- |
| Panel/backlight launch | ports/common/rgds-panels.sh identical in all four; per-port launch scripts | Preserve one shared source in the common platform. Firmware owns handoff. No second launcher framework or arbitrary SSH DRM owner. |
| Layout | Foundation rgds_layout.c: panels + rectangle fit; Dobra dobra_frame.c: fit + stacked layout + touch | Dobra is the destination for common geometry/touch, but existing RGDS layout supports a full/single top panel and Dobra currently requires top_h < h. First add equivalent pure geometry/fallback tests and compatibility wrappers. Never remove fallback to force dual panels. |
| Presentation clock | rgds_present_clock.c Foundation/MK64 identical (475f8e1b), SM64 diverged (e2038f39) with bound_lateness. Dobra Pacer uses nanosecond rounded periods and explicit slot skipping. | Unify clock policy only after rational cadence, 20/30/60, pause/resume, bounded debt and overflow tests. One pacing owner per game loop; not a second sleep on top of FI or blocking vsync. Keep native FI scheduling and simulation clocks distinct. |
| Display and owner | Foundation rgds_display/rgds_owner; Dobra Next bridge borrows existing RgdsDisplay; SM64/MK64 have other SDL lifecycle code | Keep a native platform adapter as owner and checked swap; adapt callbacks into Dobra. Dobra must not create another owner, change GL state behind Next's tracked cache, or claim scanout buffers. |
| GL panel compositors | SM64 rgds_gles_panels.h supports FBO scaling, postfx callback, cached companion and skip-clear candidate. MK64 version supports its own FBO/menu/scale path. Dobra generic GLES consumes complete GL_TEXTURE_2D, mutates state and does not implement all these functions. | Reuse Dobra generic layout and composition interface; preserve per-backend draw callbacks, effects, actual lower target, orientation and state restoration. Migrate feature by feature, with old compositor as A/B. No mechanical replacement or assumption of SDL_Texture sharing across renderers. |
| Menu/input | rgds_menu.c/h and rgds_menu_draw variants; SM64/MK64 skin/font/input pieces | Consolidate menu input/selection/persistence and draw abstraction after ABI/behavior comparison. Identical font/input blobs can be reused with notices; title-specific options, art, controls and maps stay in title. A menu must not change simulation timing. |
| PCM | Foundation and SM64 rgds_pcm.h have different layouts; SM64 adds attempts/failures and 64-bit totals, has hardware clean-audio counters | Review SM64 recovery and counters as a candidate common implementation. Preserve OoT 44.1 kHz/MK64-specific mixer and SM64 32 kHz contracts. Don't replace working routes merely for uniformity. Audible sound and pause/resume still need tests. |
| Performance logs | SM64 schema 2 (rgds_perf, banana-perf-report.py); Next renderer metrics/analyze-zc-session.py; Dobra synthetic benchmark CSV | Standardize metadata, event names and output definitions, not identical instrumentation or a merged tool with incomparable workloads. Keep renderer-specific counters, adapter/driver counters and actual tick rate separate. Preserve NA/N/D. |
| SDK/build | release-derived banana-sdk.sh and per-title recipes; Shipwright Bootlin/static dependency workflow | One reference firmware/SDK manifest and source-only recipe convention. Reuse audit of ELF loader/DT_NEEDED/symbol versions; don't replace Shipwright-specific C++ dependencies or mix target and host DSOs. Cache toolchain/downloads, not mismatched ROM-derived input. |
| Save/state | SM64 common state envelope exists; title restore implementation has independent gates | Share metadata, atomic writes and request envelope only. No shared raw memory image or claim that an envelope fixture enables save states. |
| Zelda3/eReader | Zelda3 creates lazy second SDL window with software renderer and own input/art; eReader uses side mode, Lua evdev gestures and multi-firmware SDL selection | Keep working routes. Optional standalone Dobra prototype only if a real need appears; not a global migration requirement. Side-mode layout is not the current stacked-only Dobra profile. |

Concrete sources:
[Foundation layout](https://github.com/Luiz-Wendland/rgds64/blob/463129a1b266c86e5459f9020904fc158ef35ff2/ports/common/rgds_layout.c),
[SM64 panel contract](https://github.com/Luiz-Wendland/rgds64/blob/12d499020b785501f16d77f340badd93f382dc2b/ports/common/rgds_gles_panels.h),
[SM64 clock](https://github.com/Luiz-Wendland/rgds64/blob/12d499020b785501f16d77f340badd93f382dc2b/ports/common/rgds_present_clock.c),
[MK64 panel contract](https://github.com/Luiz-Wendland/rgds64/blob/8a735da62c5c39bc9c63ad82e59c0ab91e4a102e/ports/common/rgds_gles_panels.h),
[Dobra integration](https://github.com/Luiz-Wendland/dobra-rgds/blob/af65b43132775855fc19c828029c46892c656e38/docs/INTEGRATION.md),
[Zelda3 lower renderer](https://github.com/Luiz-Wendland/zelda3-rgds/blob/2400d086412e062d6963b5cace9bd14265c5c6bd/source/src/platform/linux/second_screen_sdl.c#L1053-L1114),
[eReader launch](https://github.com/Luiz-Wendland/eReaderDS/blob/8b2b2fe66754d20bc7c61ebc138909cdbc70d8ca/port/launch.sh),
[eReader touch](https://github.com/Luiz-Wendland/eReaderDS/blob/8b2b2fe66754d20bc7c61ebc138909cdbc70d8ca/app/touch.lua).

## 6. Current gates and evidence by project

### OoT + Foundation + Dobra

- Hardware original Next A/B, Zelda e2a16d1 / renderer 4b5181c:
  previous glitches did not recur in the observed Next session; fog remained
  open and a hang without conclusive cause was reported
  ([#3](https://github.com/Luiz-Wendland/oot-rgds-test/issues/3),
  [#4](https://github.com/Luiz-Wendland/oot-rgds-test/issues/4),
  [#5](https://github.com/Luiz-Wendland/oot-rgds-test/issues/5)).
- Foundation 529302f physical Normal/Resident/Receiver-DZ:
  all sessions logged Fim; Normal reproduced glitches, the two Resident
  options looked good; fog unresolved. Unequal session lengths: do not
  compare cumulative decal/depth counts as performance.
- Foundation 463129a [CI 46933087845](https://github.com/Luiz-Wendland/rgds64/actions/runs/46933087845)
  is completed/success. This exact head has CI, not new physical proof.
- Dobra-FI renderer 01ffc3c [CI 46935572592](https://github.com/Luiz-Wendland/rgds64/actions/runs/46935572592)
  and OoT e478c2b [ROM-free CI 46935590872](https://github.com/Luiz-Wendland/oot-rgds-test/actions/runs/46935590872)
  are completed/success. Matching private full-game build and device run
  for the pair not verified here. Keep the exact Dobra pin 28776b7 until a
  separate dependency update is proven; Dobra main af65b43 is not the same
  pinned library. Core-only linking is intentional.
- [local.c](https://github.com/Luiz-Wendland/rgds64/blob/01ffc3c6176ec604aeedc57f6a6e2e31a9a3f2fd/adapters/oot/local.c#L226-L368)
  uses callback tokens, prepares resident canonical/intermediate image,
  overlays existing cached menu/HUD and submits via the same owner. It
  retains overlay fallback. The old zero_copy.c still disables local legacy
  FI; the active native path is
  [native_runtime.c](https://github.com/Luiz-Wendland/oot-rgds-test/blob/e478c2b639552ba71a2f3a5fd9a81a52c914adef/port/rgds/native_runtime.c#L108-L151).
  Do not "fix" the wrong legacy implementation or introduce MAP_FIXED pose
  remapping. No full inventory/map UI in the current Dobra integration.
- Test order: preserve pinned Resident 20 Hz control; Dobra on/off at 20
  with FI off; then FI 30/60 separately with unchanged 20 Hz game ticks.
  If no matched device run can be done now, freeze feature expansion and
  execute ROM-free/QEMU regression on the exact tuple; do not invent FPS.
  Fog repro and hang localization are separate from the composition test.

### SM64

- 741792d: 12 sampled windows in level 16/area 1, 60.00 SDL swaps/s,
  interval p95 16.70–16.73 ms, Fast3D host work 1.37–2.67 ms, swap
  12.07–13.73 ms; not physical or distinct FPS.
- b186027 audio: one ALSA open, zero stalls/dropped frames; no frame timing.
  1c41be6 summary: two level 6/area 1 windows 60 swaps/s, 30 ticks/s;
  detailed level 16 sample 60 swaps/s, 29.51 ticks/s, p95 16.71 ms.
  Detailed run started at 53.125 C, no valid 60-second epoch, GPU N/D in
  all 80 windows. It cannot establish gain versus b186027.
  [Issue #4](https://github.com/Luiz-Wendland/rgds64/issues/4).
- 12d4990 [CI 46866576275](https://github.com/Luiz-Wendland/rgds64/actions/runs/46866576275)
  passed; do not assign older device logs to this SHA. Keep O2/Cortex-A55
  and proven renderer control. O3/LTO, streaming, covered clear skipping
  and new depth policy need individual A/B. Do not chase an already
  vsync-limited swap rate with uncontrolled builds. Measure efficiency,
  unthrottled frozen-scene throughput separately from gameplay.
- Use the existing
  [schema-2 protocol](https://github.com/Luiz-Wendland/rgds64/blob/12d499020b785501f16d77f340badd93f382dc2b/docs/PORT-PERF-AB.md):
  same route, below 50 C, warmup 5 s, uninterrupted 60 s, alternating
  A/B pairs; record mode, firmware, SHA, clocks and audio.
- Next PC Fast3D adapter remains a restricted candidate rejecting
  unsupported shader layouts. It is not evidence of full-game compatibility.

### MK64

- First hardware run #6 crashed after 24 s. D8CFD6E9 reached frame 1828
  and clean exit, still logged NULL display-list calls. Track-fix
  5422B75E ended cleanly, no unresolved calls/segfault in that log;
  two 750-iteration samples averaged 11.5 ms, maxima 15.8/14.4 ms.
  Seven initial audio underruns were recorded; none additional in the
  two later samples. These are iteration timings and specific sessions,
  not full-race/track certification or physical FPS.
  [Issue #6](https://github.com/Luiz-Wendland/rgds64/issues/6).
- Critical current blocker: 8a735da renderer CI 46863011654 is green,
  but [MK64 dedicated run 46863011617](https://github.com/Luiz-Wendland/rgds64/actions/runs/46863011617)
  failed at HUD/donor ABI/touch/GLES fixtures. ARM64 compile gate passed
  (149 C objects, 40 need generated assets, zero other compiler failures;
  no full-game link). Host link reports undefined reference to
  rgds_menu_hud in rgds_gles_compose_scaled. Source
  [run-stability.sh](https://github.com/Luiz-Wendland/rgds64/blob/8a735da62c5c39bc9c63ad82e59c0ab91e4a102e/ports/miyoo64/mk64/tests/run-stability.sh#L22-L23)
  links rgds_gles_panels.c into the panel fixture without rgds_menu_draw.c.
  The menu fixture links it. Correct the test target's actual dependencies
  (including any required skin dependencies) and rerun the dedicated CI;
  do not hide the failure or infer a game runtime crash from a link error.
- Next gate: same verified executable/cache pair, full 16-course coverage,
  original simulation 30 Hz, touch/HUD, audio, controls, clean exit and
  save persistence. PR #7 remains unpromoted. Do not start a Next GPU
  conversion before this stability gate.

### Dobra

- The physical stack-touch correction ffafd48 records a tracked marker
  on BananaOS 0.5.3.6; lower-only mode misplaced it. This validates the
  tested mapping, not every firmware/layout or physical synchronization.
- main af65b43 [CI 46938772311](https://github.com/Luiz-Wendland/dobra-rgds/actions/runs/46938772311)
  completed/success. The automatic benchmark offers upper-black/static/
  map20/dynamic scenarios at 20/30/60 with a fixed synthetic 320x240 upload
  workload, CPU durations, Next counters and report telemetry. No physical
  suite result yet reviewed. Do not impose a 10-minute test as a blocker
  when the operator cannot run it; quick/device evidence can be incremental.
- Next synthetic benchmark readbacks must be zero; real OoT can require
  legitimate depth/CPU consumers. Separate presentation readbacks from
  game-required depth queries and SDL/GBM-internal copies.
- No claim that two-panel synchronization, tearing, physical flips or a
  hung driver are resolved. The in-process bounded loop cannot interrupt
  a blocking driver swap. Existing tested touch/geometry is opt-in.
- Missing repository license in inspected main tree: resolve intended
  licensing/third-party notices before wider source reuse; do not silently
  assign a license to the owner's code.

### Shipwright, Zelda3, eReader and catalog

- Shipwright has vendored libultraship and optional VBO modes
  (baseline/map/ring/ring-unsync/persistent), GL feature requirements and
  its own telemetry. Keep baseline reference; source presence of a VBO
  mode does not mean archived safety corrections are integrated or tested
  on the device. PRs explicitly closed without promotion. Reuse insights
  and small licensed fixtures rather than transplant engine/ABI.
- Zelda3 release README documents actual paired panel captures, published
  build and working input/UI. Its source opens a separate bottom SDL window
  and software renderer after initial frames; lower UI updates every other
  frame (comment says 30 FPS) with title-specific assets/state. Do not
  replace this successful design before measuring a concrete issue and
  building an opt-in non-regression test.
- eReader's launcher uses SDL side mode for BananaOS, with version-dependent
  SDL selection, panel restoration and Lua evdev touch/pinch logic. This
  is useful firmware compatibility evidence, not a reason to move its
  input/device handling into Dobra or RGDS64.
- Catalog has eight game rows at the inspected revision and separately
  reports recompilation compatibility. Preserve the rule requiring released
  build or physical demonstration of distinct display content.

## 7. Execution order and rules for future agents

**Stop feature churn.** The next development work is consolidation and
evidence, not a new renderer, repository, port, or broad optimization batch.

1. Preserve current build tuples and independent controls. Each receipt
   records game/renderer/Dobra/donor SHAs, compiler and SDK, firmware,
   configuration, asset identity (private), executable hashes, scene and
   log/capture paths. Never stage mismatched binary/asset tuples. Public
   receipts must omit private inputs and secrets.
2. Fix MK64 dedicated CI dependency; rerun exact test, don't skip it.
   No concurrent new MK64 rendering path until the baseline is recovered.
3. Complete OoT's existing Dobra-FI integration, not another branch fork.
   Keep 20 Hz Resident, Dobra on/off and FI independent; first compare
   visuals, transitions, controls, sound and failure recovery. Open fog
   and hang work as separate evidence-driven tasks.
4. SM64: freeze feature work, measure the existing candidate against its
   known control using schema 2. If physical comparison unavailable,
   retain candidates without promoting them. Stop generating uncontrolled
   O2/O3/LTO rebuilds with the same unresolved benchmark gate.
5. Consolidate shared native platform: first pure layout/touch and exact
   panel script, then timing/metrics interface, then checked display owner,
   PCM/menu input and common UI shell as evidence warrants. Test the
   selected common component on each consuming port before removal of old
   wrappers. Keep game-owned art, semantics and renderers independent.
6. Dobra: adopt only the minimal verified dependency needed by OoT;
   use the standalone synthetic suite to characterize presentation when
   feasible. Integrate MK64/SM64 only through their existing callback paths
   and feature-complete fallbacks, not as a rewrite. Zelda3/eReader remain
   optional follow-ups.
7. Renderer Foundation: keep measured resource/shader gains and
   separate opt-in experiments. Finish fog reproduction, then rank
   actual bottlenecks from matched host/GPU/driver metrics. Only one
   variable at a time. Use existing fixtures before adding new APIs.
8. Promotion: reproducible full source/SDK gate, relevant ROM-free
   fixtures, private game build where needed, matched hardware evidence
   and reviewer acceptance. No delete, force-push, mass branch merge,
   release or replacement of installed files just because an audit exists.

Before any new task, identify the decision ID, active baseline, exact
hypothesis, existing related code, current evidence, single change and
acceptance test. If no test or new evidence can distinguish the hypothesis,
do not start another implementation. Document a failed experiment with
its exact option, revision, workload, outcome and reason; keep the control.

### Result receipt template

- Date / firmware / hardware:
- Game + renderer + Dobra + donor + SDK SHAs:
- Baseline / one changed variable:
- Build + CI links, source/fixture version:
- Workload / scene / route / simulation and presentation target:
- Thermal / power / display mode / diagnostic flags:
- Evidence class and raw local log/capture location:
- Actual measurements (units, definitions, unknown fields):
- Visual / audio / input / saves / exit observations:
- Outcome: keep / reject for this workload / inconclusive:
- Decision ID updated, remaining gate and exact next action:

This ledger is the single coordination reference. Update it on new
evidence; do not fork separate contradictory roadmaps into each game.

## 8. Consolidation checkpoint and development pause — 2026-12-02

This section supersedes older branch-tip and dependency-pin snapshots above;
historical evidence remains tied to the old revisions. Do not begin new
architecture work until the owner explicitly resumes development.

### Completed small consolidations

- **MK64** [9b19474](https://github.com/Luiz-Wendland/rgds64/commit/9b194747b851e06186103513bc0ac13f7d13beee)
  on fix/mk64-stability-baseline: both GLES fixtures now use the same
  panel_sources list, including rgds_menu_draw.c, resolving the source-level
  omission behind the undefined rgds_menu_hud reference. No game/runtime
  code changed. Verified the exact published diff and both link commands.
  Dedicated CI must still confirm the corrected link and all fixtures;
  do not mark MK64 stable on the basis of this commit.
- **Dobra** [8dc8194](https://github.com/Luiz-Wendland/dobra-rgds/commit/8dc8194643809ca30d0c62781a1e51421e5b89cc)
  on main: consolidated the standalone smoke packer, its build-ID linker
  option and validation instructions from experimental/smoke-package.
  The packer blob is byte-identical to that branch (c128e168); the newer
  benchmark and touch profile are preserved. No runtime API change.
  The smoke-package branch is now a frozen reference, not a second lane.
  [New CI](https://github.com/Luiz-Wendland/dobra-rgds/actions/runs/46941408813)
  was queued when checked. The actual ARM64 ZIP and physical behavior
  were not independently revalidated here.

### What must be shared, what must not be forced

| Component | Policy at pause |
| --- | --- |
| Panel/backlight script | One canonical source: ports/common/rgds-panels.sh at Foundation 463129a (identical blob across the four audited lines). Keep exact copies pinned until consumers share the source tree; do not invent new firmware handoff code. |
| Geometry/touch | Dobra is authoritative for the tested stack profile and touch mapping. Keep existing single-panel fallback and backend compatibility wrappers. |
| Composition | Dobra callback contract is the shared destination; retain per-renderer FBO/texture handling, filters, postfx and existing display owner. Do not merge generic GL state into Next's tracked GL state. |
| Renderer | Foundation is the single active RGDS64 renderer line. Do not merge the older renderer copies from SM64/MK64 branches into it. Their own game backends remain valid. |
| Menu/audio/controller | Unify reusable semantics and interfaces only after consumer tests. Identical files can share a canonical source; divergent menu state, PCM ABI and title-specific actions must not be replaced wholesale. |
| Clock | Preserve rational cadence and game-specific policies; no forced second pacer or global fixed timestep. Foundation/MK64 clock is identical; SM64 has extra lateness handling. |
| Metrics and build receipts | One naming/provenance contract from this ledger; keep workload-specific tools. Use immutable full SHAs and distinct swap/tick/GPU metrics. |
| Game UI, assets, saves, interpolation, renderer-specific correctness | Remain per-title; no global renderer, HUD, game tick, raw save format or asset conversion requirement. |

### Handoff pins observed

| Lane | Exact revision at checkpoint | Validation |
| --- | --- | --- |
| Foundation | 463129a1b266c86e5459f9020904fc158ef35ff2 | CI green; physical Resident reference is older 529302f. |
| OoT renderer integration | 8eed5235708ad9a896629ae24e6de92d8b836aae | [CI 46940364689](https://github.com/Luiz-Wendland/rgds64/actions/runs/46940364689) in progress when observed. |
| OoT native game | 88c139bf7cfbee853e1cafdd4696d2b333838672 | [CI 46940820308](https://github.com/Luiz-Wendland/oot-rgds-test/actions/runs/46940820308) in progress when observed. |
| OoT's pinned Dobra dependency | af65b43132775855fc19c828029c46892c656e38 | Previous Dobra CI green. The new standalone packaging change does not require re-pinning or rebuilding OoT. |
| Dobra main | 8dc8194643809ca30d0c62781a1e51421e5b89cc | New CI queued at observation; previous main and smoke-package CI green. |
| SM64 | 12d499020b785501f16d77f340badd93f382dc2b | CI green; matched hardware A/B still pending. |
| MK64 | 9b194747b851e06186103513bc0ac13f7d13beee | Fixture source/link dependency corrected; dedicated CI unconfirmed at checkpoint. |

The updated OoT pair already pins Dobra af65b43 and adds an interactive
lower menu and FI startup/cadence corrections. These are candidates,
not verified physical touch or stable 60 FPS. Preserve the independent
Dobra/FI switches and rebuild game and renderer together for the additive
touch ABI. The previous pair 01ffc3c/e478c2b remains a green ROM-free
control. Do not overwrite or re-pin this concurrent work during the pause.

### Resume conditions

Resume only with an explicit new task and a concrete unresolved gate.
No branch deletion, bulk merge, new repository, new renderer, extra
performance profile, mass rebuild or automatic hardware test is required
for this checkpoint. Existing jobs may complete normally. Preserve the
known-good packages, logs and controls. Record fresh evidence before
changing any of the decisions above.
