# Roadmap

## Goal and scope

A reusable native N64 graphics backend for low-power ARM64 Linux, with BananaOS on RG DS Plus as the reference platform. OOT is the first workload, not the scope of the project. Target 320x240, 60 presented FPS at normal game speed for OOT. This is an engineering target, not a compatibility promise.

Status labels: **Passed (synthetic)** means automated tests passed; **In progress** means implementation or validation is underway; **Planned** means not yet accepted. A phase is complete only when its exit criteria are met.

## 1. Renderer foundation — Passed (synthetic)

GLES3/EGL, combiner, tile addressing and three-point filtering, independent color/depth targets, ordered batching, resource lifetime and counters.

Exit: all synthetic tests pass on x86-64 and native AArch64. Achieved in [CI 46748593011](https://github.com/Luiz-Wendland/rgds64/actions/runs/46748593011). This does not establish full RDP fidelity.

## 2. ARM64 and BananaOS — Passed (synthetic, hardware)

Cross-compile against a pinned release-derived environment (official BananaOS runtime DSOs, matching Bootlin compiler and Mesa headers), audit ELF interpreter, library dependencies and symbol versions, run CPU-only fixture generation under QEMU, package diagnostics. Probe EGL/GLES on actual hardware when the package is ready.

Exit: SDK build succeeds, loader resolves dependencies without missing symbols, CPU fixture succeeds, and hardware diagnostics identify the Mali/Panfrost GLES context and pass pixel tests. QEMU cannot certify GPU behavior. Achieved for the release-derived package at c82032e in [CI 46756486384](https://github.com/Luiz-Wendland/rgds64/actions/runs/46756486384) and [hardware issue #1](https://github.com/Luiz-Wendland/rgds64/issues/1). This establishes offscreen diagnostics as root, not launcher permissions, scanout or gameplay.

## 3. Real OOT replay — In progress

Six real OOTCAP1 captures (Hyrule Field, interior and Kakariko) passed offscreen at 320x240 on Mali-G52 using c82032e, with no unsupported command reported. [Issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2) records comparisons against paired ARM32 software reference PNGs generated under QEMU; this is not independent software replay or gameplay. Per-channel absolute RGB error above 32 affected 0.04–3.89% of pixels. Kakariko and distant terrain show lighting/fog discrepancies; the interior captures show a visibly different Link shadow. No confirmed root cause yet.

Next: run the [batched diagnostic suite](docs/DIAGNOSTIC-SUITE.md) on the same six captures plus pause, dialogue, and pre-rendered backgrounds when available. Collect pixel probes, raw state/opcode histograms, controlled depth/alpha/fill experiments, cold and warm timings, host profiles and system telemetry together. Correlate the software and GPU traces before correcting the shadow or fog; add ROM-free regression fixtures for confirmed defects. Do not enable 640x480 until native-resolution fidelity is characterized. Preserve explicit unsupported-operation reporting.

Exit: representative gameplay captures replay without crashes or unhandled operations, with documented visual comparisons and explicit tolerances. No ROM-derived captures in git. No claim of exact RDP emulation.

## 4. General-purpose adapter — In progress

Initial packed-vertex conversion for SM64/MK64 passed native CI 46750549177; affine shade with perspective UV is implemented, pending CI. Implement the remaining Miyoo64 GfxRenderingAPI boundary, audit direct gfx_soft_* / gfx_scegu_* calls and per-game vertex layouts. Use SM64 and MK64 as independent validation workloads.

Exit: at least two distinct game frontends use the same core without game-specific renderer forks; synthetic adapter tests cover state, texture upload, vertex conversion and lifecycle.

## 5. Native runtime integration — In progress (ABI audit and presentation harness)

Prefer fully AArch64 runtime; audit fixed-width game layouts, native-pointer assumptions, relocation and generated asset metadata before switching the game build. Develop an isolated native platform/interpreter harness without ROM data, then integrate with real game data locally. Do not wait for pixel-exact fidelity to start the ABI audit. Integrate EGL/GBM/KMS or SDL2 KMSDRM presentation with a single DRM owner, input, audio, pacing and safe resource ownership. Keep software reference intact. A fixed-width ARM32 bridge is only a fallback if justified by profiling and ABI constraints.

Exit: first playable OOT build boots, loads local game data, renders representative scenes, accepts input and saves, with normal game speed and no per-frame CPU readback for presentation.

## 6. Performance — Planned

Cold replay stage instrumentation passed on hardware. Persistent-context repeat passed native CI 46762711214. The batched diagnostic implementation adds opt-in host wall-time profiling, shader and texture cache counters, allocation/upload/draw timings, and temperature/frequency snapshots. It still requires native CI and device validation. Profile actual Cortex-A55/Mali hardware before optimizing. Measure CPU thread time, GPU time where supported, draw calls, uploads, waits, frame pacing and actual presented frames. Optimize interpreter dispatch, texture cache, state changes, geometry and interpolation as evidence warrants. Consider AArch64 NEON, retained geometry and GPU transforms only with correctness tests.

Exit for OOT target: 60 presented FPS at 320x240, normal simulation/audio speed, no sustained slowdown across representative light and heavy scenes. Report frame-time percentiles, missed frames, clocks and thermal conditions; do not substitute synthetic replay FPS or draw counts for gameplay FPS.

## 7. Expansion and maturity — Planned

Expand compatibility, stabilize the shared API, document integration and package builds. Dual-screen presentation is game-specific, not a prerequisite for the first renderer.

Priority order (subject to dependency and profiling evidence):

1. Ocarina of Time — reference workload.
2. Super Mario 64 — generalization.
3. Mario Kart 64 — independent runtime.
4. Majora's Mask — Zelda-family reuse.
5. Diddy Kong Racing.
6. F-Zero X.
7. Star Fox 64.
8. The New Tetris.
9. Remaining Miyoo64 ports, evaluated individually.

Exit: each advertised game has reproducible build instructions, a device test and documented limitations. Do not advertise untested games as supported.

## Current checkpoint

BananaOS offscreen hardware diagnostics and the first six real captures passed. Phase 3 remains in progress: diagnose fog/shadow differences, establish visual acceptance, and expand UI coverage. Pixel probe and cold stage timing passed native CI and BananaOS hardware validation at 35476c3 ([issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7328201568)); no output regression in six captures. Cold interpretation/submission was 530–961 ms, with 1.42–2.30 ms remaining GL wait and 3.06–6.48 ms readback. Persistent-context repeat passed native CI at 436b5b2 ([CI 46762711214](https://github.com/Luiz-Wendland/rgds64/actions/runs/46762711214)); hardware validation is still outstanding. Combine that validation with the expanded diagnostic suite instead of deploying the older repeat-only build. Run native CI for the new batch before a single release-derived build, then collect all available diagnostics in one SSH session. Experimental images are never normal renderer output. Keep probes and instrumentation separate from ordinary timing. Compare software and GPU traces before making shadow/fog corrections. Begin the AArch64 ABI/platform audit in parallel; preserve the ARM32 software baseline. Defer new game adapter integration until the OOT GPU runtime path is established. Do not turn the project into a full emulator, a collection of unrelated forks or a rewrite of Shipwright. Update this file when acceptance evidence changes; avoid speculative completion percentages.

## Optimization batch after hardware report 384f4c6

The [batched hardware report](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7328556855) showed 47–74 ms warm interpretation/submission, zero warm shader misses, and 79–127 texture creations per pass. The resident-resource implementation and GLES state/vertex streaming changes address the measured resource and submission overhead. Native CI and a single subsequent BananaOS build are required before claiming improvements. Compare legacy repeat versus resident repeat, per-case RGB equality, CPU decodes, texture allocations and driver timing. Do not change game or firmware on the device. The decal depth experiment supports a bounded tolerance investigation; it is not proof that disabling depth is correct. Begin native runtime/presentation integration in parallel with optimization; avoid additional hardware-only diagnostic batches unless required by a regression or unresolved blocker.

### Runtime boundary progress

Implemented reusable OOT interpreter/adapter library, borrowed EGL context ownership, GPU-only default-drawable presentation and readback-free task completion. These are foundations for phase 5, not a playable game. Synthetic borrowed-context/letterbox/ownership tests are added; native CI and hardware verification remain pending. See [native runtime integration](docs/NATIVE-RUNTIME.md) for the remaining ABI, VI, framebuffer and physical presentation gates.

The decal-tolerance candidate implements the donor-inspired bounded depth offset for read-only decals and adds synthetic flat/sloped near-versus-far tests. It remains opt-in under the A/B suite until compared on hardware; no global depth bypass is accepted. Kakariko's fog/blend root cause remains open pending upstream color/reference investigation.

### Continuous presentation batch

Added a shared bounded sparse capture loader, a mixed-corpus resident sequence with independent cold references, warmup, zero renderer readbacks during measured frames and final drain, and an optional SDL2 borrowed-EGL window harness with 4:3 region presentation and deadline pacing. The package uses the official BananaOS SDL2 DSO and pinned 2.32.10 headers. Native CI will test the full batch once; the final push commit is marked `[banana-build]` so the release-derived cross build is gated on native success. See [native runtime integration](docs/NATIVE-RUNTIME.md) and [ARM64 audit](docs/ARM64-RUNTIME-AUDIT.md). Physical presentation and live game ownership remain unvalidated; the next hardware session should cover the previously implemented resource/state optimizations, candidate decal correction and readback-free sequence in one package. Only launch the window from an isolated display-owning context. No gameplay/FPS claim.

### Ports performance and physical presentation checkpoint

The official Ports launch at 0b6244e confirmed CPU 1992 MHz and GPU 800 MHz
during the sampled 600-frame replay, reducing average mixed offscreen frame
time from 33.98 to 26.04 ms. The launcher restored the menu after both failed
KMSDRM window attempts; the initial cause was not established. The next
batch adds capture-free visible smoke, selectable GPU texture/blit presentation,
same-context EGL surface refresh, default-framebuffer swap handoff, and
first-failure reporting. Validate the window with the minimal pattern first,
then one synthetic and real capture sequence. Do not repeat the entire 69-mode
corpus for each physical-window attempt. Continue ARM64 live runtime work
after the display boundary is verified; no claim of game boot or FPS.

### BananaOS GBM presentation checkpoint

The [hardware report](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329599601) records a successful run of the existing `68eaaee` artifact through the official Ports launcher using BananaOS's patched SDL `offscreen` / `SDL_BANANA_PANELS=stack` GBM path. The synthetic paced run completed 600 frames in 10.006 s; six mixed real captures completed 600 unpaced frames in 16.711 s (27.85 ms/frame including drain), with exact pre/post RGBA validation and no measured in-loop renderer readbacks. The previous headless Ports result was 26.04 ms/frame. Direct visual confirmation of the physical panel and SDL-internal copy behavior are still outstanding. KMSDRM fails at the first swap; do not treat the workaround as a fix for KMSDRM. This clears a presentation workload checkpoint, not the playable-runtime or 60 FPS acceptance gate. Prioritize isolated ARM64 game integration, visual fidelity and mixed-scene performance; keep the installed game untouched.

### Primary route: ARM32 game + resident ARM64 GPU bridge

Keep the original game ABI while moving the real display-list interpreter
and rasterizer to ARM64. The copy bridge is only a reference. Share actual
N64 RAM by memfd, retain GPU target identity across tasks, use VI-selected
SDL/GBM presentation without routine readbacks, and make CPU access
exceptions explicit. The AArch64 whole-game ABI experiment remains separate.
The next milestone is the first real boot/gameplay in an isolated Ports
entry, not another capture replay score.

- Live follow-up: S2DEX background rendering, explicit resident pause copies, generation-based depth/VI caching, optional shared game statics, and stage timings are implemented in the next batch. Physical gameplay, exact coverage and player preview compatibility remain open. Keep the public renderer and game-side ROM-free build gates separate from the private full game build.

- Live follow-up 2: explicit isolated 64x112 player preview, protocol v2 completed-generation VI guard and bounded trace, known-far depth tiles, consistent static snapshots. Exact fatal fill state and visible flicker cause remain to be confirmed on hardware; portrait coverage/export is exceptional and not full RDP emulation.

- Live follow-up 3: affine shade/quarter-pixel correction, mixed-ABI depth batches, lower-panel telemetry, paired synchronized captures, independent presentation A/B modes, and local trace analysis. Real device glitch cause, audio quality, portrait/transition coverage and performance delta still require scene-matched validation.

## Next Foundation: P0–P4 acceptance gates

See [NEXT-CLOSURE.md](docs/NEXT-CLOSURE.md). P0 shader reuse is validated in native/SDK CI; P1 and P2 have separate opt-in candidates and still require scene-matched Mali evidence. P3a shared contract and P3c Fast3D subset are implemented; P3b uses one candidate callback adapter against both SM64/MK64 donor headers, not whole-game backend switches. P3d declares title-specific build/layout/test/acceptance metadata. F-Zero X is a future third workload. No phase-completion claim until its stated exit gate is met.

Foundation follow-up: lifecycle rollback and EGL drawable safety, opt-in RGB5551/dither, canonical ordered batching, expanded QEMU ABI/CPU contract and isolated Mesa cache diagnostic are under validation. Physical P1/P2 gates remain independent; see [NEXT-CLOSURE.md](docs/NEXT-CLOSURE.md).

Follow-up closure candidates: context-loss invalidation/recreation, actual TMEM source range synchronization, direct export, ordered donor memory blending, known-DZ integer DEC, and independent coverage/Z reference vectors. Remaining full hardware coverage and general aliases explicitly unsupported; see NEXT-CLOSURE.md.
