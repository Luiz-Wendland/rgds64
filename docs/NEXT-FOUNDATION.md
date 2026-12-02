# Next Foundation: shader and receiver-DZ validation

This branch extends the pinned Next baseline `4b5181ca72fb981700c80e60114ca3310befc23f`. Neither main, dev, nor the original Next A/B branch is changed. These changes are candidates until CI and device results exist.

## P0: shader lifetime and measurement

The basic and material programs share one context-local compiled vertex shader. The LRU victim is replaced only after the new fragment shader and program link succeed. Public material, vertex, stats and profile layouts are unchanged. A replaced drawable with the same context does not recompile shaders. Destruction of borrowed renderers still requires the original context to be current; replacing/loss of that context is not supported. Independent simultaneous owned EGL displays have not been certified.

`RG64_RENDERER_METRICS=1` enables one aggregated exit record per renderer: compile calls by stage, links, failures, cache hits/misses, actual evictions, wall times around compile/status and link/status, depth blits, CPU depth readback calls/samples, and auxiliary DZ blits. Call counts include auxiliary programs, and wall times are CPU/driver work or implicit waits, not GPU duration. Depth-blit/readback timing excludes surrounding FBO setup. No extra readback or GPU wait is enabled.

The shader fixture wraps actual GLES calls to check stage counts, full RGBA, eviction, injected creation/link failures and retry. Its 80-key churn intentionally exercises the existing cache key, not 80 distinct shader sources. The expected result is 1 versus 82 vertex compilation calls for the pinned baseline, and 82 links/fragment compilations in both. These are acceptance criteria, not measured results until run.

## P1: three independent candidates

| Candidate | Environment |
|---|---|
| Normal | unset RG64_ZC_DECAL_TOLERANCE and RG64_RECEIVER_DZ |
| Legacy resident | RG64_ZC_DECAL_TOLERANCE=resident; unset RG64_RECEIVER_DZ |
| Receiver-DZ | RG64_ZC_DECAL_TOLERANCE=resident; RG64_RECEIVER_DZ=1 |

The extra variable enables the general renderer experiment at creation time. It is not a Zelda-specific core policy; it can be used by other adapters. Old GLSL strings remain byte-identical in modes 0/1. The historical A/B must still use its originally pinned binaries, not this branch.

The experiment records a rounded-up power-of-two estimate of screen-space Z18 slope with the depth-writing fragment in an auxiliary R8 attachment. Code 0 means unknown; codes 1..16 encode estimated powers 2^0..2^15. This is 76,800 bytes of logical storage per 320x240 sampled depth image, excluding allocation alignment and driver overhead. The attachment is present only on depth-writing draws; the same depth/discard tests control its writes. Alpha one on the auxiliary fragment output replaces its value with the current standard blend function. It is copied alongside Z and cleared on CPU depth uploads or the corresponding scissored/full depth clears. Snapshot invalidation follows the depth target.

The new DEC shader combines incoming and receiver estimates and quantizes the stored Z with the N64 exponent-dependent step. It retains a 1023 Z18 safety cap, rejects far-clear Z, and falls back to the legacy incoming-only window when metadata is unknown. It is not exact RDP: hardware DZ normalization, hidden bits, CPU-imported DZ, coverage, force-coplanar, exact rasterization and OPA/INTER/XLU comparison are not implemented. It adds MRT bandwidth and an R8 blit on snapshot refresh; no CPU readback is added. The GPU cost is unknown.

Tests exercise a sloped receiver with a flat decal, a too-distant decal, depth/alpha rejection, a logical depth copy, partial clear, CPU import, flat receiver and blended writer, on both the legacy and candidate modes. The independent CPU oracle exhausts packed-Z roundtrips and includes DEC and signed two-cycle arithmetic vectors. It is not a full Angrylion differential rasterizer.

## Provenance and remaining semantics

- [Angrylion 9c8b9ed](https://github.com/ata4/angrylion-rdp-plus/blob/9c8b9ed3e7d7f00dff8bc872ccdd3fba1a3673fc/src/core/n64video/rdp/zbuffer.c), `z_compare`, `z_store`, tables: independent stored DZ, precision correction, coplanar and four Z modes. Consulted as semantic reference; no code imported. Root license path was not resolved, so do not reuse source without checking the applicable file notices.
- [paraLLEl-RDP 1cecd04](https://github.com/Themaister/parallel-rdp/tree/1cecd042b2619bc505c12bfdc713808386f2b54d/parallel-rdp/shaders), `depth_test.h`, `z_encode.h`, `combiner.h`: MIT. Reference for integer DZ, variable-precision packed Z and signed combiner intermediate. The GLES design and CPU fixtures are independent implementations, not a Vulkan port.
- [GLideN64 a04081a](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/Graphics/OpenGLContext/GLSL/glsl_CombinerProgramBuilderCommon.cpp#L1237-L1274), `ShaderN64DepthCompare`: independent GPU Z and DZ, derivative-based approximation. Its min-based comparison is not the same as Angrylion's comparator. No code imported or image-store requirement adopted. [Issue 1754](https://github.com/gonetz/GLideN64/issues/1754) describes a similar symptom, not proof of the same cause.
- [Angrylion combiner](https://github.com/ata4/angrylion-rdp-plus/blob/9c8b9ed3e7d7f00dff8bc872ccdd3fba1a3673fc/src/core/n64video/rdp/combiner.c) and paraLLEl show signed 9-bit intermediates before final clamp. Current RGDS64 `calc` / GLSL `cc` clamp between cycles, following the Miyoo donor. This is a confirmed semantic gap; retain the default until an independent pixel fixture and compatibility option establish a correction.
- `adapters/oot/oot_gpu.c:material` maps depth modes to boolean GLES state and recognizes only selected fog/blender selectors. The exact coverage and framebuffer-dependent blend path, TMEM aliasing and S2DEX audit remain open. Do not claim P1 complete.

## BananaOS / Mesa cache

`tools/banana-sdk.sh` pins the 0.5.3.6 release DSOs and Mesa 25.0.7 headers. That does not prove the running firmware's compiled cache support. Check GL_VERSION/GL_RENDERER, free disk space, actual launcher permissions and directory persistence on the target. [Mesa documentation](https://docs.mesa3d.org/envvars.html#mesa-shader-cache-dir) describes cache directory, size, disable and statistics variables. Do not assume the embedded build honors all of them.

Use a freshly created, private writable directory outside the global cache; run the same capture/scene in the same process twice, then in a fresh process using the same cache, then in a fresh process with the cache disabled. Set MESA_SHADER_CACHE_DIR, MESA_SHADER_CACHE_MAX_SIZE (e.g. 64M), MESA_SHADER_CACHE_SHOW_STATS=true and MESA_SHADER_CACHE_DISABLE=false/true only for the diagnostic. Verify cache files and stats, and compare RGDS64 compile/link wall times and frame distribution. Do not delete user caches or modify global settings. No custom program-binary cache, second context or compile thread is justified yet.

The pinned BananaLinux patch `buildroot/patches/sdl2/0002-banana-zero-copy-panels.patch` at 54123092 tests for presence of SDL_BANANA_READBACK, not its numeric value; unset it for normal runs. SDL internal fallback readbacks are not counted by RGDS64. Maintain the dual-panel offscreen/GBM path, not single-panel KMSDRM.

## Build and acceptance

Run native tests on x86-64 and AArch64 and the existing release-derived BananaOS workflow (SDK build and loader audit). Tests are synthetic; only physical panel observation can establish Mali behavior. Compare original renderer versus Foundation with the same decal options, and compare legacy resident versus receiver-DZ with the same Foundation binary. Keep 320x240, base 20 Hz, both panels, same save/camera/path and cache conditions. No installation or ROM-derived data is included.
