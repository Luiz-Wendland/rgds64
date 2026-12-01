# OOT replay validation

## Baseline and scope

Use the hardware-tested RGDS64 diagnostic binary from [run 46756486384](https://github.com/Luiz-Wendland/rgds64/actions/runs/46756486384), commit c82032eb5613fdafaf0bde39b3523e3eba724a8d, and an existing software oot_replay from the local OOT runtime. No new renderer build is needed. Use 320x240 only: the GPU adapter and its target dimensions are currently fixed to that size. The software reference command is --resolucao 320 --repeat 1 without --fast. A separate optimized software benchmark is needed later.

Use only trusted locally generated OOTCAP1 captures. The interpreter maps captured memory at fixed addresses; neither replay is a sandbox. The software donor and pinned GPU donor declare the same GxCapState fields, but capture state size, nested structures and behavioral compatibility must still be verified by execution. Use a small corpus: simple interior, Kokiri Forest, Hyrule Field, Kakariko Village, dungeon, water/fog/transparency, dialogue/HUD, pause menu and pre-rendered backgrounds, as available. Keep all captures, generated images, and detailed logs outside the repository. Never attach ROM-derived files to issues or CI.

## Run with existing executables

The POSIX shell collector requires sha256sum, grep and ordinary shell utilities; timeout and time are optional. Pass absolute or relative executable paths. The output directory must not exist. If both binaries run on the RG DS Plus:

```sh
sh tools/replay-corpus.sh /tmp/oot-corpus /path/to/oot_replay /path/to/rgds64-oot-replay /path/to/captures/*.cap
```

The BananaOS image lacks a standard ARM32 dynamic loader, so an existing Miyoo software replay may not run there. The collector accepts '-' to skip one backend. On the PC, run the software reference; on the device, copy the script and the same trusted captures privately and run the existing GPU binary. Preserve the same explicit capture ordering on both machines:

```sh
# PC (existing PC software replay):
sh tools/replay-corpus.sh /tmp/oot-software /path/to/oot_replay - /path/to/captures/scene1.cap /path/to/captures/scene2.cap
# RG DS Plus (existing validated GPU replay):
sh /tmp/replay-corpus.sh /tmp/oot-gpu - /path/to/rgds64-oot-replay /path/to/captures/scene1.cap /path/to/captures/scene2.cap
```

Copy the GPU output directory back to the PC via the existing private SSH connection. Compare using Python 3 and Pillow on the PC (no Python dependency on BananaOS):

```sh
python3 tools/compare-replays.py /tmp/oot-software --gpu-corpus /path/to/copied/oot-gpu
# Or, when both ran on the same device and the corpus is copied back:
python3 tools/compare-replays.py /path/to/copied/oot-corpus
```

The collector records binary hashes, capture SHA-256, OS, cache setting, per-case logs and exit status. A failure is retained rather than stopping subsequent cases. Status 125 indicates a missing output or missing successful diagnostic marker, not a driver error code. Where timeout is available, each process is bounded to 60 seconds. The comparison rejects different capture hashes, bad software commands, missing logs/images or dimensions other than 320x240. It produces comparison.json and per-case comparison.png (software | GPU | absolute RGB error amplified 4x). Only panels for cases marked compared in the current JSON report are current. Read the renderer field: software Mesa output is useful for debugging but not hardware evidence.

## Interpret results

RGB MAE/RMSE, maximum channel error, exact pixel fraction, five-high-bit equal pixel fraction and fractions with maximum channel difference above 8 or 32 are descriptive metrics, not automatic pass/fail thresholds. Software expands RGBA5551 to RGB8; GPU writes RGB8. The five-bit view helps isolate some quantization differences without suppressing the raw metrics. Neither compares alpha or depth. Images are top-down in both dump paths. The GPU may choose the last actual color target after a depth operation; verify target identity before attributing large differences to rasterization. Keep unsupported cases in the report, especially S2DEX and framebuffer-to-TMEM feedback. Review geometry, textures, HUD/text, depth, blending, fog and coverage visually; classify capture incompatibility separately from rendering defects. Establish scene-specific tolerances only after examining representative outputs.

## Timing

The hardware-tested c82032e binary prints draw/upload/readback and approximation counters, not stage timings. A subsequent diagnostic build adds opt-in cold stage timing (see below). The collector records process duration when time is installed. The software replay reports gx_render duration; it is not directly comparable to total GPU process time, especially across different hosts. Do not calculate gameplay FPS from either.

After the first real-capture results, the next diagnostic build adds monotonic capture-load, EGL-init, interpreter+CPU submission, final flush, GPU completion wait, readback and output write timings. A supported disjoint timer query and warm repeat are future work. A flush is not GPU completion. A readback may include synchronization; keep diagnostic synchronization out of the normal gameplay path. Record warm/cold shader behavior and CPU/GPU clocks/thermal state. Only same-device comparable measurements support speedup claims.

## Native integration gates

The current oot-rgds-test build uses ARM32 (including -marm, -mfloat-abi=hard, MIPS o32 size definitions, static platform dependencies and the ELF text segment at 0x80400000). Its game address window, fixed-width display lists, native-pointer assumptions, generated overlay/link/swap metadata, NEON assembly, and serialized save states require an explicit AArch64 audit. The offscreen AArch64 interpreter proves only the replay path. Do not change the existing executable or assume ARM32 save-state compatibility with a new architecture. Begin with compile-time structure/layout checks and a small ROM-free native platform/interpreter harness; preserve the current software build and user saves. An ARM32/AArch64 bridge is transitional only if profiling and ABI constraints justify it; use fixed-width command records and batched shared memory, never native pointers or GL handles.

Presentation currently uses CPU-written DRM dumb buffers in port/rgds/display.c. Before replacing it, inspect the BananaOS SDL KMSDRM/GBM path and verify the existing zero-copy support in the target firmware (including panel selection, orientation, shared scanout/import formats and DRM ownership). The current RGDS64 renderer owns a surfaceless EGL context and pbuffer; a future integration must support a single owner presentation context, resident targets and GPU blit/swap without per-frame CPU readback. Verify launcher permissions for card0, card1 and renderD128 under the actual launcher; keep one DRM owner, restore the menu on exit and preserve audio/input. Only then test an isolated playable build.

## Real-capture checkpoint

[Issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2) records six real gameplay captures successfully rendered with c82032e on Mali-G52 at 320x240. The reference images were produced alongside the captures by ARM32 --gfx-ref under QEMU on PC, not by the separate software replay collector. Treat those images as a paired visual reference, not a same-device timing baseline. The shadow and fog differences are hypotheses for investigation, not confirmed defects in specific code paths. Keep subsequent raw captures and derived images/logs local. No game is integrated or certified playable.

## Opt-in diagnostic modes (next binary)

Normal invocation remains unchanged. After native CI and a release-derived device build, run these modes separately on trusted local captures:

```sh
./rgds64-oot-replay --probe 160,200 interior.cap probed.ppm > probe.log 2>&1
./rgds64-oot-replay --timing interior.cap timed.ppm > timing.log 2>&1
```

Coordinates are top-left 320x240 pixels; the example coordinate is illustrative, select the actual differing pixel from the local panel. Probe logs conservative candidate primitives, target addresses, raw geometry/other-mode/combiner state, mapped GL depth/blend flags, vertex depth range, fog color, and before/after RGBA. Explicit depth clears are logged separately. The final color target is printed for both normal and probed replay. Candidate bounding boxes are not coverage tests; unchanged color does not establish depth rejection. The probe flushes and reads a pixel before and after each candidate (up to 512 events, with a truncation marker). Do not benchmark with the probe enabled. Compare probed and ordinary PPMs for identical output before trusting the trace. Use the donor software replay's --probe X,Y at the same coordinate if available, including its reported depth tolerance, and correlate commands locally. Do not publish command addresses or trace logs.

Timing reports one cold replay using monotonic wall time: capture loading, EGL creation, interpreter setup, interpretation plus CPU submission (including any implicit driver work), final flush/target bind, blocking GL completion wait, readback, and PPM output. GL work may overlap earlier stages; the blocking wait is only remaining host wait, not isolated GPU execution time. Neither the probe nor timing mode is a gameplay benchmark. Warm repeated replay is now available as a separate mode (see below); it is a diagnostic workload, not continuous gameplay.

## Validated cold instrumentation (35476c3)

[Native CI 46761776141](https://github.com/Luiz-Wendland/rgds64/actions/runs/46761776141) and [BananaOS build 46762014303](https://github.com/Luiz-Wendland/rgds64/actions/runs/46762014303) passed. [Issue #2's device report](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7328201568) records six normal replays, six timing runs and three probes on Mali-G52. All normal GPU PPMs matched the preceding build byte-for-byte; timing and probe output also matched. The shader disk cache was disabled. Cold interpretation/submission was 530–961 ms, remaining GPU wait 1.42–2.30 ms, readback 3.06–6.48 ms. Neither total GPU time nor gameplay FPS is established.

The interior shadow pixel (153,202) remained unchanged during the final decal candidate. The two Kakariko pixels (191,90) and (197,84) changed during a blended combiner fill. Neither identifies a confirmed root cause. Compare the corresponding software probe, including pre-fill color, blender selectors, and depth tolerance, before selecting a correction.

## Persistent-context repeated replay (next binary)

After native CI and one BananaOS package, run the same local captures, one process per case:

```sh
EGL_PLATFORM=surfaceless MESA_SHADER_CACHE_DISABLE=true ./rgds64-oot-replay --repeat 10 local.cap repeated.ppm > repeat.log 2>&1
```

Unset LIBGL_ALWAYS_SOFTWARE for hardware runs. The command accepts 2–100 repetitions. It keeps EGL, the bounded compiled-program cache and the renderer's vertex buffer alive, but resets capture RAM, donor state, decoded CPU textures and all adapter GPU textures/targets between iterations. The first iteration is cold within this context; later iterations are warm for programs/driver, not for texture resources. Each iteration performs a synchronized full RGBA readback and checks byte equality and output-target identity against the first iteration. A mismatch exits nonzero without writing the final output. Use a fresh output path, and compare the final PPM with a normal replay of the same capture. This guard is evidence only for the tested capture, not a proof of complete donor reset semantics.

Use the per-iteration **Repeat wall ms** lines, not the cumulative core counters in the legacy GPU preview line. They report reset, interpretation/submission, final flush/target bind, remaining GPU wait, readback, shader hits/misses, draws, vertex upload bytes and readbacks. Reset and image comparison are separate from interpretation/submission; PPM writing happens only after the last successful iteration. Cached shaders do not isolate exact shader compilation time: driver initialization, scheduling, resource allocation and implicit synchronization may still differ. If shader misses persist in warm iterations, examine cache capacity and key distribution before increasing it. If warm submission remains high, instrument texture decoding/uploads, draw/driver overhead and shader builds separately. Do not multiply replay samples into gameplay FPS or enable a persistent disk cache during the baseline comparison. Record temperatures and clocks if available.

Synthetic CI checks that a repeated fixture matches the ordinary output, has an initial shader miss and warm cache hits without misses, and preserves per-iteration draws/readbacks. Real-capture warm replay and timing are not yet validated by this change.

## Batched collection

The repeat-only change at 436b5b2 passed [native CI 46762711214](https://github.com/Luiz-Wendland/rgds64/actions/runs/46762711214). Do not build or deploy it separately if the expanded diagnostic package is available. Use [the full diagnostic suite](DIAGNOSTIC-SUITE.md) for the next hardware session: it combines the existing replay modes, detailed host profiles, state/opcode inspection, controlled A/B experiments, multiple pixel probes and telemetry into one collection, with per-mode status and a private machine-readable report. Run each mode separately inside the same collection to avoid probe-induced synchronization contaminating the uninstrumented timing. Native CI is required for the expanded suite before device deployment.
