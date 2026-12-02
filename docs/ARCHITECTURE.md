# Architecture

## Boundaries

```text
Native game runtime (prefer AArch64)
  -> display-list interpreter / game frontend
  -> game or Fast3D adapter
  -> shared RGDS64 renderer
  -> GLES3 / EGL
  -> platform presentation (planned)
```

Implemented: public C API in include/rgds64.h; GLES backend and combiner in renderer/; optional OOTCAP1 interpreter adapter in adapters/oot/; synthetic tests in tests/. The Foundation integrates the Miyoo64 packed-vertex/texture boundary and a separate PC Fast3D subset, both using the shared resident frame lifecycle. Full donor GfxRenderingAPI coverage and switching a complete game to these adapters remain pending.

The core consumes clip-space triangles, decoded textures, material and target state. Adapters own game-specific display-list interpretation, native addresses, vertex conversion and RDP semantics. The platform layer will own EGL context and presentation lifecycle. No game-specific policy belongs in the core unless it expresses a reusable graphics operation.

## CPU and GPU responsibilities

Keep game simulation and the optimized native interpreter on CPU. Move rasterization, texture sampling, combiner and render-target operations to GPU. Initial vertices are CPU-transformed; GPU transforms and retained geometry are later optimizations with explicit eligibility and fallback.

Batch only consecutive compatible draws; preserve ordering and state semantics. Keep targets resident. Explicitly handle texture feedback and CPU consumers; no ordinary per-frame glReadPixels. Avoid synchronous GL queries, redundant uploads, unnecessary state changes and per-command IPC. Measure before changing algorithms.

## Portability

AArch64/Cortex-A55 is the primary target; x86-64 is a development and correctness platform. Use standard GLES3 operations, not Mali-only extensions unless gated and measured. The BananaOS toolchain and sysroot define the deployment ABI. A successful Ubuntu ARM64 build is not proof of BananaOS compatibility.

Prefer a single native process. If a legacy ARM32 runtime must be retained temporarily, use fixed-width shared-memory commands with validated offsets, resource IDs, ownership, batched notifications and backpressure. Never pass raw pointers or GL handles across processes.

## Fidelity and diagnostics

N64 combiner, depth compression, coverage, blending, TMEM and framebuffer alias semantics are not interchangeable with ordinary GLES state. Unsupported operations must be reported, not silently ignored. Preserve software reference and use differential replay. Separate correctness, compatibility and performance evidence.

## Donor boundaries

OOT Miyoo is the first interpreter donor; Miyoo64 is the general adapter reference. Identical GfxRenderingAPI headers do not imply identical vertex layouts or behavior. Audit per-game direct software backend calls. Shipwright and other ports are references, not dependencies of the shared core. Preserve applicable upstream notices.

## Resource lifetime and GL submission

The OOT adapter now separates logical N64 image mappings from physical GL storage. The resident replay retains decoded CPU textures by donor content key, GPU textures and bounded color/depth storage; each restored task invalidates transient tile memoization and initializes its logical image contents again. Continuous game framebuffer ownership and read dependencies remain separate integration work. The core owns its GL context exclusively: program, texture binding, per-program uniforms, depth and blend state are cached through tracked helpers. Vertex data is appended to a reusable 32768-vertex stream, orphaning storage on wrap or growth instead of overwriting in-flight ranges. No draw reordering or synchronization assumptions beyond standard GL buffer semantics are introduced. These optimizations require device regression and timing validation.

The core also supports a borrowed current GLES3 EGL context and a GPU blit to its default drawable. OOT task completion exposes a resident color target without readback, and the interpreter/adapter is a reusable static library. See [native runtime integration](NATIVE-RUNTIME.md) for the ownership contract, platform flow and remaining gates. Physical SDL/KMS presentation and live VI/framebuffer ownership are not yet validated.

Window presentation can use either the original GPU blit or a dedicated texture shader and sampler; the latter avoids default framebuffer blit-format restrictions. The SDL owner refreshes a replaced EGL surface if the original context remains current, and binds the default framebuffer before swapping. See [native runtime integration](NATIVE-RUNTIME.md) for the capture-free smoke and first-failure logging protocol.

## Foundation P2/P3

See [NEXT-P2.md](NEXT-P2.md) for physical review and depth experiments, and [NEXT-P3.md](NEXT-P3.md) for the texture/batching candidates, adapter contracts and integration gates. The existing SM64 native GLES recipe is not replaced.
