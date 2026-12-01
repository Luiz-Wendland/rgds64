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

Synthetic OOTCAP1 passes on hardware. Obtain trusted local gameplay captures and run the [320x240 comparison protocol](docs/OOT-REPLAY.md) using the existing binaries; record unsupported operations and approximation counters. Do not enable 640x480 until native-resolution fidelity is characterized. Prioritize framebuffer aliases, texture feedback, depth initialization, fog, blending, coverage and S2DEX as encountered.

Exit: representative gameplay captures replay without crashes or unhandled operations, with documented visual comparisons and explicit tolerances. No ROM-derived captures in git. No claim of exact RDP emulation.

## 4. General-purpose adapter — In progress

Initial packed-vertex conversion for SM64/MK64 passed native CI 46750549177; affine shade with perspective UV is implemented, pending CI. Implement the remaining Miyoo64 GfxRenderingAPI boundary, audit direct gfx_soft_* / gfx_scegu_* calls and per-game vertex layouts. Use SM64 and MK64 as independent validation workloads.

Exit: at least two distinct game frontends use the same core without game-specific renderer forks; synthetic adapter tests cover state, texture upload, vertex conversion and lifecycle.

## 5. Native runtime integration — Planned

Prefer fully AArch64 runtime. Integrate EGL/GBM/KMS or SDL2 KMSDRM presentation with a single DRM owner, input, audio, pacing and safe resource ownership. Keep software reference intact. A fixed-width ARM32 bridge is only a fallback if justified by profiling and ABI constraints.

Exit: first playable OOT build boots, loads local game data, renders representative scenes, accepts input and saves, with normal game speed and no per-frame CPU readback for presentation.

## 6. Performance — Planned

Profile actual Cortex-A55/Mali hardware before optimizing. Measure CPU thread time, GPU time where supported, draw calls, uploads, waits, frame pacing and actual presented frames. Optimize interpreter dispatch, texture cache, state changes, geometry and interpolation as evidence warrants. Consider AArch64 NEON, retained geometry and GPU transforms only with correctness tests.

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

BananaOS offscreen hardware diagnostics passed. The next gate is real-capture replay at 320x240; the comparison tools can reuse the validated binary without another device build. Adapter work can proceed independently without delaying correctness validation. Do not turn the project into a full emulator, a collection of unrelated forks or a rewrite of Shipwright. Update this file when acceptance evidence changes; avoid speculative completion percentages.
