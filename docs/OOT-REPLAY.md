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

The current GPU binary prints draw/upload/readback and approximation counters, not stage timings. The collector records process duration when time is installed. The software replay reports gx_render duration; it is not directly comparable to total GPU process time, especially across different hosts. Do not calculate gameplay FPS from either.

After first real-capture results, add one instrumented build if warranted: monotonic capture-load, EGL-init, interpreter+CPU submission, final flush, GPU completion (fence wait or supported disjoint timer query), readback and output write timings. A flush is not GPU completion. A readback may include synchronization; keep diagnostic synchronization out of the normal gameplay path. Record warm/cold shader behavior and CPU/GPU clocks/thermal state. Only same-device comparable measurements support speedup claims.

## Native integration gates

The current oot-rgds-test build uses ARM32 (including -marm, -mfloat-abi=hard, MIPS o32 size definitions, static platform dependencies and the ELF text segment at 0x80400000). Its game address window, fixed-width display lists, native-pointer assumptions, generated overlay/link/swap metadata, NEON assembly, and serialized save states require an explicit AArch64 audit. The offscreen AArch64 interpreter proves only the replay path. Do not change the existing executable or assume ARM32 save-state compatibility with a new architecture. Begin with compile-time structure/layout checks and a small ROM-free native platform/interpreter harness; preserve the current software build and user saves. An ARM32/AArch64 bridge is transitional only if profiling and ABI constraints justify it; use fixed-width command records and batched shared memory, never native pointers or GL handles.

Presentation currently uses CPU-written DRM dumb buffers in port/rgds/display.c. Before replacing it, inspect the BananaOS SDL KMSDRM/GBM path and verify the existing zero-copy support in the target firmware (including panel selection, orientation, shared scanout/import formats and DRM ownership). The current RGDS64 renderer owns a surfaceless EGL context and pbuffer; a future integration must support a single owner presentation context, resident targets and GPU blit/swap without per-frame CPU readback. Verify launcher permissions for card0, card1 and renderD128 under the actual launcher; keep one DRM owner, restore the menu on exit and preserve audio/input. Only then test an isolated playable build.

No real-capture results or gameplay claims are recorded by this document. First acceptance evidence is a private 320x240 corpus report, including failures and visual review.
