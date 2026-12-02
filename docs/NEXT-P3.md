# Next P2/P3: resource costs and shared native adapter boundary

Base for this round: Foundation `0dcc8df`. The last physically tested Foundation was `529302f`; the newer P2 candidate has not yet been certified on Mali. No main/dev or historical A/B modifications.

## Remaining P2 work in this round

- `RG64_TEXTURE_BATCH_SAFE=1`: ordinary texture upload/delete/sampling only flush a pending batch when either of its texture IDs depends on the mutated object. Both slots are conservatively checked even if the shader does not sample them. A repeated identical scissor no longer breaks a batch. Target/copy/clear/presentation boundaries are unchanged. No draw reordering. The paired texture-order fixture requires identical expected pixels and one instead of two draw calls around an unrelated upload.
- `RG64_OOT_TEXTURE_REUSE=1`: preserve the donor's existing content-key LRU and 128-slot capacity, but update same-sized evicted storage through glTexSubImage2D. No speculative content hashing, atlas, expanded cache or TMEM changes. Allocation is attempted before replacing an existing victim. The eviction fixture checks 129 unique keys and one repeat; expected 129 versus 128 texture creates, identical 516 uploaded bytes and correct RGBA16 output. A driver may still allocate internally on update.
- The opt-in renderer metrics now count ordinary texture create/update/delete calls, bytes uploaded, avoided texture barriers and repeated scissors, vertex upload wall time/bytes, and first reason for a batch state break (decal, state, material). These are operation counts and CPU/driver times, not GPU timer measurements. Adapter counters report creates, reused slots and bytes. Existing public stats/profile layouts are unchanged.
- Do not adopt ring buffers, persistent mapping, regional depth copies, NEON conversion, texture atlases or a larger cache until controlled measurements establish a relevant remaining bottleneck. No proof of physical performance gain yet.

## P3 integration

Selected components from RGDS64 branch `experimental/miyoo64-rgds64` at `3f47ea655ef7dd236542efde46b3f10899219701` were integrated, not the entire branch:

- `RGDS64::renderer`: GLES3 core plus `rg64_frame` (resident color/depth lifecycle, clipped scissor, GPU composition).
- `RGDS64::miyoo64`: packed 28-byte SoftVtx converter, 5551/8888 texture upload, stable texture slots, normalized-UV sampling and handheld frame wrapper. A1B5G5R5 is native little-endian, not N64 big-endian RGBA5551. Scratch storage belongs to caller. Sampler wrap enums are not raw donor CMS/CMT bits.
- `RGDS64::fast3d`: PC float-stream layout probe, translation of a restricted single-color-input combiner subset, queue and shared frame integration. It rejects fog, noise, multiple input colors and unsupported muxes. PC uses perspective shade; handheld uses affine shade. Texture-edge threshold/opacity uses the existing Foundation material fields rather than changing the old ABI. Quantized RGBA8 and integer combiner are not equivalent to every donor floating-point operation.
- Both adapters share one renderer, not a global GL context or multiple competing backends. The ROM-free dual-panel fixture renders separate handheld and PC targets and composes them into the same stacked drawable; physical panel output still requires testing. Whole-game backend selection remains the caller's responsibility. Never fall back to a donor backend in the middle of a shared target.

The pinned public donor `mr-finster/miyoo64@68202e05001b6acb6ba7a9ca5b88d3e769955161` was inspected. The four handheld GfxRenderingAPI headers have identical blob `c9cceaadee56d3c5fdd67360d0599f18f631d1b6`; SM64's PC header differs (`ed6f1c4c963e839dcf8c24cf739e532593b6f2b6`). Actual software vertex layouts were checked in SM64 `port/src/hh/gfx_soft.c`, MK64 `base-psp/src/port/sdl/gfx_soft.c`, F-Zero X `game/src/port/gfx/gfx_soft.c` and Star Fox 64 `port/src/port/sdl/gfx_soft.c`. All expose the same SoftVtx fields and upload format IDs, but their direct software hooks and game-specific ordering are not interchangeable. The PC donor `port/src/pc/gfx/gfx_cc.c`, `gfx_opengl.c` and `gfx_pc.c` establish float count, shader flags, startup IDs, texture-edge behavior and viewport/scissor/decal calls. No upstream renderer source is imported here; selected adapter code originates in the same RGDS64 repository. Upstream licenses must be reviewed before copying code beyond the existing project adapters.

| Workload | This integration | Remaining gate |
|---|---|---|
| OoT | Existing adapter, P0-P2 candidates | Fog reproduction, physical timing |
| SM64 handheld | Packed and texture/frame ABI, ROM-free draw | Direct software hooks, viewport, shader/decal/texture semantics |
| MK64 handheld | Same audited input layout/format | Game-specific sprite/2D paths, direct calls, actual port build |
| SM64 PC | Shader layout and subset queue | All startup and runtime shaders, viewport/decal/texture behavior |
| F-Zero X, Star Fox 64 | Header and packed layout audit | Game-specific 2D, deferred paths, and runtime integration |

`tools/check-adapter-contract.py` compiles callback type assertions against the actual pinned donor headers. `tools/fast3d-inventory.py` classifies the actual SM64 static startup shader list; it deliberately does not claim runtime shader completeness. Static libraries, public headers and ROM-free diagnostics are included in native and BananaOS artifacts. The existing SM64 native recipe remains unchanged. No full SM64/MK64 game executable or private assets are included.

## Validation gate

One CI run should compile and test native x86-64/AArch64, then build against the BananaOS 0.5.3.6 SDK and audit target ELF/loading. A draft PR or manual workflow dispatch on Foundation can trigger validation if the app's branch update does not enqueue a push workflow. The SDK runs CPU-only RDP and Fast3D arithmetic fixtures under QEMU; EGL/GLES device behavior is not emulated. Do not treat the new code as tested until the run is actually green. Preserve the previous package and isolate each optimization in physical A/B tests. Fog diagnosis remains separate.


## Shared donor callback candidate

The same `adapters/miyoo64/donor.c` is compiled with each pinned SM64 and MK64 handheld header. The real donor `gfx_cc.c` is linked into the ROM-free test only (the MK64 license explicitly notes that this upstream file has no license; no donor-linked binaries or copied donor code are redistributed). `RG64_MIYOO_SOURCE` enables those builds in native and BananaOS CI. The runtime owns the renderer, native pointers never become N64 addresses, and the vtable uses a single thread-local session because the donor ABI has no userdata. The shared adapter owns stable texture slots, bounded logical texture storage and reusable scratch, shader feature records, depth/scissor/viewport state and an isolated resident frame. It maps the baked mirror convention to repeat, clips the intersection of the projected viewport and scissor, and accepts a small shade/texture/modulation subset. No swap, readback or game policy in the adapter. Unsupported shader flags, direct hooks, bad vertex lengths, invalid state or memory limits record the first failing operation and inhibit presentation. Do not hot-switch a partially drawn frame.

This is a callback-level integration, not a completed game migration. In the pinned SM64 frontend `port/src/hh/gfx/gfx_pc.c`, gfx_emit_vertex projects into pixels and increments byte count; gfx_scegu_draw_triangles_2d has a bool flip argument, and direct hooks include fog, hilite, trilerp, and target/sky handling. In the pinned MK64 frontend `base-psp/src/port/gfx/gfx_pc.c`, the sprite call's second argument is byte count, and direct fog/texadd/texlerp/own-edge/phase paths differ. Both use the same header but not the same complete protocol. Do not cast or silently ignore these direct calls. The existing native GLES SM64 recipe and working MK64 software baseline are unchanged. The manifest now records per-title vertex ABI, presentation, test and acceptance requirements. The next physical gate is actual whole-game A/B, not a mock claim. F-Zero X is a useful third workload for deferred geometry/visibility and track LOD; Star Fox 64 remains separate.
