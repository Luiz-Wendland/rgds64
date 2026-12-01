# Development

## First milestone

The initial GLES3/EGL pbuffer backend draws textured clip-space triangles with depth and basic alpha blending. This is an executable foundation, not an RDP implementation. The synthetic smoke test checks texture sampling, depth rejection and clear pixels. Host CI uses Mesa software rendering only; that is not a performance measurement.

Build: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`.

## Next integration

1. Import and audit the relevant Fast3D shader/combiner implementation from the SM64 PC renderer and shipwright-rgds, preserving upstream notices. The initial smoke shader is original minimal code, not a port of an N64 combiner.
2. Add an OOT adapter at gx_draw_tri, gx_texrect, gx_fillrect and gx_rdp_cmd in oot-rgds-test (reference fea05984f4ba56a80c3554409e8fe21583e864d1). Preserve the interpreter and software reference. Use OOTCAP1 for differential replay with local-only captures.
3. Keep color and depth targets GPU-resident; handle SETCIMG/SETZIMG, framebuffer aliases, selective CPU reads and texture feedback explicitly.
4. Add a fixed-width ARM32/AArch64 shared-memory command protocol only after replay works. No raw pointers or GL handles cross processes. Validate bounds and ownership; use batched wakeups and backpressure.
5. Integrate EGL/GBM/KMS presentation using the actual BananaOS driver and a single DRM owner. Probe the device first. No readback in ordinary presentation.
6. Implement the Miyoo64 GfxRenderingAPI adapter (reference 68202e05001b6acb6ba7a9ca5b88d3e769955161). Its identical headers do not imply identical vertex formats or semantics. Audit direct gfx_soft_* calls and per-game layouts. Start with SM64 and MK64, then MM and the other games.
7. Add retained geometry and GPU transforms with correct fallback for vertex modifications, lighting and CPU consumers.

No hardware compatibility, FPS, or complete RDP support has been validated. Keep main stable. No ROM-derived assets or captures in git.
