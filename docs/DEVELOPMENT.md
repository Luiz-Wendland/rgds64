# Development

See [roadmap](../ROADMAP.md) for priorities and acceptance gates and [architecture](ARCHITECTURE.md) for component boundaries. This document describes implementation and known limitations.

## Build and test

Dependencies: C compiler, CMake, Ninja, pkg-config, EGL and GLES development libraries, Mesa software driver for host tests. Python 3 is required for optional OOT replay.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Host tests force surfaceless EGL and software Mesa. Native ARM64 and x86-64 tests and packaging passed in [CI 46748593011](https://github.com/Luiz-Wendland/rgds64/actions/runs/46748593011). BananaOS SDK validation is separate. Do not treat host tests as GPU benchmarks.

## N64 combiner milestone

`renderer/combiner.c` directly adapts the MIT selector decoder from
oot-rgds-test at fea05984f4ba56a80c3554409e8fe21583e864d1, port/gfx/gfx_tri.c
(idx_rgb, idx_a, comb_decode, uses_tex and cc_calc semantics), originally by
cacuracaptors. See third_party/oot-miyoo-LICENSE.txt.

The GPU generates specialized GLSL for the raw N64 combine words, with
quantized signed integer arithmetic, one/two-cycle selection, the donor's
second-cycle texture remapping, primitive/environment/shade/LOD inputs and
threshold rejection. A 64-entry bounded program cache avoids recompiling on
ordinary state reuse. The reference C evaluator is for differential tests,
not the rendering hot path. This reproduces the donor's simplified combiner:
noise is constant, unsupported selectors resolve to zero, and full RDP
coverage, blender and dither are not yet implemented. Tile sampling and independent tile state were added in the following milestone. No claim of hardware or bit-exact RDP performance.

The first offscreen build passed GitHub Actions run 46743814732.
The combiner test subsequently passed on both native CI architectures.

## Tile sampling milestone

Ported the addressing and three-point sampling logic of gx_tex_sample,
shift_coord and wrap_coord from the same MIT Miyoo donor into GLES GLSL.
Each tile has separate raw S10.5 coordinate transformations, useful extent,
wrap/mirror/clamp and filter selection. Shader cache keys now include the two
sampling modes; shaders do not sample unused textures. The old normalized
UV path is still available. Added top-left scissor and depth-write-only
support. Synthetic 2x2 texture tests cover both interpolation triangles,
negative coordinates, shift/scroll, independent tile state and scissor.
These are decoded texture operations; TMEM upload, FBO aliasing, raw
RDP coverage and framebuffer blending remain open.

## GPU targets and ordered batching

Color images are RGBA8 textures and depth images are independent DEPTH24
renderbuffers. The same depth image can be attached to multiple color images
of equal size (needed by N64 SETCIMG/SETZIMG). One draw FBO is retargeted,
while separate temporary read/draw FBOs provide nearest GPU color blits.
No implicit readback on target switches, copies or normal draws.
Sampling the active color image is explicitly rejected: use a snapshot
copy first. The target registry owns those resources, and active deletion
is rejected. This is a GPU image API, not yet an emulation of RDRAM aliases,
N64 depth compression, or exact blender/coverage modes.

Added submit/submit_material and flush. Consecutive compatible draws merge
up to 1024 triangles without reordering. Vertices/material are copied before
return; state is compared field-by-field rather than via struct padding.
Target bind, scissor, clear, copy, readback and texture deletion drain
pending work. Destruction discards queued work. A failed queued draw latches
failure so subsequent work cannot silently continue. Counters report GL
draw calls, triangles, upload bytes, flush reasons, shader cache and targets.
The new test exercises shared depth, draw ordering, image copies, size
changes, feedback rejection, scissor and resource lifetime.

Reference: shipwright-rgds dev libultraship/src/fast/backends/gfx_opengl.cpp
(CreateFramebuffer, UpdateFramebufferParameters, CopyFramebuffer); this
small C backend uses the same standard GLES framebuffer operations but
separates color and depth ownership for N64 image-address semantics.

## OOTCAP1 GPU preview

The optional `rgds64-oot-replay` executable compiles the original Miyoo
RSP/RDP frontend from a local checkout. CI pins the public
cacuracaptors/oot-miyoomini commit 2a7f3799fc56d76db6587f0770b2585de25bf8a5;
no access to the private RGDS runtime is needed by CI. The build script
makes generated copies and verifies exact hook anchors. It does not edit
the donor checkout or import the game's code into this repository.

```sh
cmake -S . -B build -G Ninja -DRG64_OOT_SOURCE=/path/to/oot-miyoomini
cmake --build build
ctest --test-dir build --output-on-failure
EGL_PLATFORM=surfaceless build/rgds64-oot-replay local.cap local.ppm
```

Only use trusted captures. The inherited fixed-address display-list
interpreter is not a sandbox. The loader checks the magic, state size,
page count, alignment and page bounds; no captures are committed.
The synthetic CI fixture exercises actual F3DZEX2 commands and checks
rendered pixels. The donor's CPU raster loops are bypassed for triangles,
texture rectangles and fill rectangles. The adapter maps native color
addresses to persistent RGBA8 textures, initializes captured color once,
and maintains independent depth and decoded texture registries.

This is expressly a preview: 320x240 RGBA16 targets only, no S2DEX
backgrounds, partial framebuffer aliases or framebuffer-to-TMEM reads.
Those cases fail rather than silently mixing CPU rasterization with GLES.
Depth initially clears to far instead of importing arbitrary compressed
depth, and fog, blending, shade interpolation, RDP coverage and dither
are not exact yet. The adapter reports approximation counters. It does
not implement game integration, presentation, or measured device FPS.
Native AArch64 synthetic replay passed. The later release-derived BananaOS package also passed physical-device offscreen diagnostics (see below).

## Native ARM64 CI

The synthetic replay CI passed in run 46747196697. CI runs the same tests on native x86-64 and AArch64 Ubuntu runners, with software Mesa, and packages diagnostic executables and dependency metadata. Both jobs passed in run 46748593011. The device-check script deliberately removes LIBGL_ALWAYS_SOFTWARE and uses surfaceless EGL. Ubuntu-linked binaries are not yet certified for BananaOS: check the loader, glibc and EGL/GLES dependencies before attempting a device run. No physical device test or hardware acceleration claim follows from software Mesa CI.

## BananaOS compatibility CI

Native ARM64 CI initially failed in ARMv7 inline assembly in the donor software rasterizer; the replay target now undefines legacy NEON feature macros on AArch64 only. Packaging copies the actual donor license. A separate workflow builds the Mesa sysroot using BananaLinux 54123092f4cb8195d01b82ad12c880d35de059d0 and Buildroot 2026.02.3, then cross-compiles with Buildroot's generated toolchain file. ELF metadata and QEMU loader traces are collected; QEMU runs the CPU-only fixture generator, not the Mali GPU renderer. This is an unvalidated first SDK workflow and may require dependency or build configuration fixes. No hardware compatibility claim yet.

## Miyoo64 adapter foundation

Reference: mr-finster/miyoo64 at 68202e05001b6acb6ba7a9ca5b88d3e769955161. Audited SM64 handheld gfx_pc.c (278–287, 2513–2516, 2726–2795) and gfx_soft.c (37, 859–879), MK64 base-psp gfx_pc.c (273–282, 2567–2570, 2696–2752) and port/sdl/gfx_soft.c (37, 921–940). Both emit native 28-byte handheld vertices: normalized UV, RGBA8, top-left screen XY, normalized depth and reciprocal clip W. The API's float pointer is a packed byte buffer; length is bytes. PSP and desktop layouts differ.

The new converter uses caller-owned scratch, reconstructs clip coordinates against the full target, preserves affine interpolation for untextured draws and for triangles with nonpositive reciprocal W, and supports perspective UV with constant shade. Affine shade is now opt-in via rg64_state.affine_shade: the vertex shader multiplies RGBA by clip W and the fragment shader multiplies the interpolant by gl_FragCoord.w, reconstructing screen-linear shade without changing perspective UV. Both simple and N64 material paths use it; ordered batching includes the flag. OOT retains its original interpolation. Out-of-range depth is rejected instead of approximating donor depth clamping. No texture upload, shader ID, sampler, viewport/scissor or special backend state is translated yet. A dedicated synthetic test verifies conversion, malformed input and a rendered triangle; The initial converter passed native x86-64/AArch64 CI 46750549177; the extended interpolation tests are pending CI. No game frontend is connected.

The first BananaOS SDK run 46748593594 failed at EGL pkg-config lookup because the workflow built generic mesa3d instead of the external mesa3d-panfrost package (Mesa 25.0.7) selected by BananaLinux. The corrected workflow explicitly builds mesa3d-panfrost, verifies both EGL/GLES pkg-config files and rejects unresolved loader dependencies. New SDK builds supersede stale ones on the same branch. Cross-compilation and hardware validation remain pending.

## Release-derived BananaOS build (replaces SDK source build)

The second source-build attempt (46751418233) completed Mesa 25.0.7 compilation and target installation but failed the staging pkg-config file check. Rather than rebuilding Mesa again, use the official RG DS Plus v0.5.3.6 update archive, Bootlin AArch64 glibc stable 2025.08-1 (selected by Buildroot 2026.02.3), and the matching Mesa 25.0.7 headers. All three archives have pinned SHA-256 values in tools/banana-sdk.sh. The release and toolchain are precompiled; the Mesa archive is extracted for headers only. This is a narrow release-derived environment, not an official Buildroot SDK. CMake links directly to the shipped EGL/GLES DSOs and disables host RPATH; QEMU uses the extracted official rootfs. No actual GPU rendering is validated under QEMU.

The release workflow caches downloads and runs automatically only when its workflow or SDK preparation script changes. Use workflow_dispatch for deployment milestones after native CI passes. Ordinary renderer edits do not rebuild or download the SDK. The initial release-derived workflow was subsequently validated in run 46756486384 and on the physical device (see below). The one-cycle material interpolation fixture also corrects the selector bank (cycle 1, not cycle 0); both native test failures at 9997e71 were at this fixture, while the simple affine shade test passed.

## Physical-device milestone (c82032e)

[Issue #1](https://github.com/Luiz-Wendland/rgds64/issues/1) records the successful hardware run of the release-derived package from [CI 46756486384](https://github.com/Luiz-Wendland/rgds64/actions/runs/46756486384). All six binaries and seven invocations passed; device-check.sh exited 0 in 0.92 s. BananaOS 0.5.3.6, Linux 7.2.7-banana, AArch64, glibc 2.41, Mesa 25.0.7, EGL 1.5 and GLES 3.1 were reported; the renderer was Mali-G52 r1 via Panfrost, using surfaceless EGL and a pbuffer. The device run was as root (DRM nodes 0600 root:root). Read-only /root/.cache disabled the shader cache. The elapsed time includes initialization and is not a frame benchmark. No physical presentation, launcher access, representative gameplay capture or game integration was demonstrated. The earlier sections describe the historical CI attempts, not current deployment status.

The next milestone uses [the local replay comparison protocol](OOT-REPLAY.md) at 320x240. No change to renderer binaries is needed for the first comparison. Its limitations include different color quantization, last-color-target selection, unsupported framebuffer-to-TMEM reads/S2DEX, approximate depth/fog/blend/coverage, and missing GPU timing instrumentation. Do not publish ROM-derived captures or output images.

## Real OOT captures and opt-in diagnostics

The c82032e hardware binary replayed six real OOT captures successfully; see [issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2). Reference PNGs were generated alongside the captures using ARM32 --gfx-ref under QEMU, not an independent software replay. Fog/lighting and the Link shadow remain visually different. The next diagnostic build adds an opt-in bounded top-left pixel probe and a separate cold replay wall-time report, without changing the normal rasterization algorithm. The probe logs target identity, candidate draw state and before/after RGBA; it is not a depth read or exact coverage test. It forces synchronization and must not be used for performance measurements. New synthetic tests check readback coordinates, probe and timing invocation, and unchanged fixture output. Native CI and a new BananaOS diagnostic run are required before claiming these changes work on the device. See [OOT replay validation](OOT-REPLAY.md).

## Persistent-context repeated replay

The hardware-tested 35476c3 probe/timing build is documented in [issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7328201568). The next change adds `--repeat N` (2–100) with one EGL context, retained compiled programs/vertex buffer, cold CPU and GPU textures and targets, restored capture memory and interpreter state. It verifies full RGBA and final target identity for every iteration before writing the last PPM; a mismatch is an error. Per-iteration counters distinguish shader-cache behavior from cumulative renderer counters. See [the replay protocol](OOT-REPLAY.md). The synthetic repeated-fixture test is added but this build has not yet been certified on hardware. No shadow/fog rendering behavior is changed.

## Batched diagnostic suite

The repeat-only commit 436b5b2 passed [native CI 46762711214](https://github.com/Luiz-Wendland/rgds64/actions/runs/46762711214). The next diagnostic package adds host-side category timers, state and opcode summaries, three explicitly experimental renderer variants, a POSIX device collector, optional software-side probe collection, and a Python summary tool. A synthetic end-to-end CTest exercises the collector and report. See [the diagnostic suite protocol](DIAGNOSTIC-SUITE.md). All new modes are opt-in; no normal rasterization fix is claimed. New suite CI and hardware results are pending at the time of this change. Consolidate future diagnostic changes into batches, then dispatch the release-derived build once after native CI passes; use the artifact and collector from that exact commit.

### Renderer consolidation

The GLES3 core retains one compiled vertex shader for all material programs;
program links detach both stages and fragment objects are deleted immediately.
This reduces repeated front-end compilation on a material cache miss without
changing GLSL or introducing a cross-driver binary cache. A full 3072-vertex
submission with an empty pending batch also bypasses the CPU staging memcpy;
partial submissions retain the ordered coalescing path. The smoke fixture
checks capacity counters, pending-tail ordering and visible output. These are
shared RGDS64 core changes, not claims about the separate SM64 Fast3D backend.
