# Next P2: physical review and bounded GPU experiments

## Recheck P0/P1 (Foundation 529302f)

- [Foundation CI 46918310137](https://github.com/Luiz-Wendland/rgds64/actions/runs/46918310137): native x86-64, native AArch64 and release-derived BananaOS 0.5.3.6 passed; 51 tests in native AArch64. Shader fixture measured 82 to 1 vertex compilation calls, 82 fragment compiles and links in both builds. Full fixture RGBA matched SHA-256 b14d7e2e21b8276ab620c9d71a40a679bc40b0cc62c4af40b29e74b84ed9abe5. No physical shader time claim.
- [OoT issue #3 retest](https://github.com/Luiz-Wendland/oot-rgds-test/issues/3#issuecomment-7351762824): Normal glitches recurred; Resident and Receiver-DZ looked good in the observed sections. All sessions logged Fim. Resident submitted 19,614 decals and refreshed 3,056 depth snapshots; Receiver-DZ submitted 17,279 and refreshed 2,844. Different durations; not a performance comparison. Keep **Resident** as the practical visual reference. Receiver-DZ remains experimental: it adds MRT writes and R8 copies without a demonstrated visual benefit here.
- [OoT issue #4 retest](https://github.com/Luiz-Wendland/oot-rgds-test/issues/4#issuecomment-7351763341): fog is still incorrect in both modes. No failing draw, selector or fog factor identified. Do not change Z to fix fog.
- [Older RGDS64 issue #3](https://github.com/Luiz-Wendland/rgds64/issues/3): the separate ARMHF/worker run reported 10,532 depth readbacks and zero cache hits (not current Foundation performance). This motivates a bounded query-cache experiment, not a numerical speedup claim.

## P2-A: direct read-only depth sampling

Opt-in `RG64_DECAL_DIRECT=1` with the existing Resident mode (or Receiver-DZ). On a read-only decal batch, detach the sampled depth texture from the active FBO, draw to its existing color attachment, sample the actual Z (and DZ metadata if enabled), then restore the original attachment. No draw reordering, extra context, CPU readback, or explicit GPU wait. Non-decal draws, clears, copies, uploads, target transitions, presentation and old snapshot path are unchanged. Invalid FBO/GL operation fails rather than silently rendering incorrect pixels.

The goal is to eliminate the explicit snapshot blits, not promise that the GPU avoids memory traffic. GLES feedback rules prohibit sampling an attached image even with writes disabled ([OpenGL ES 3.2 specification §9.3](https://registry.khronos.org/OpenGL/specs/es/3.2/es_spec_3.2.pdf)). Arm's [Understanding Render Passes](https://documentation-service.arm.com/static/6560a5942c8b3557fee70a16) explains why attachment changes may end a render pass on Mali. This path may cost more than snapshots if batches are small; the physical comparison is mandatory. No extension assumptions. The fixture compares all RGBA bytes for legacy Resident and Receiver-DZ with and without direct sampling, exercises depth writes, clear, CPU upload, depth copy and snapshot counts.

At 320x240, the 3,056 Resident refreshes in issue #3 represent 234,700,800 logical depth pixels copied (704,102,400 bytes at 24 bits/pixel, not actual bandwidth or read+write traffic). The new counters distinguish direct batches, CPU attachment wall time and estimated snapshot payload from readback and auxiliary copy calls. Direct mode should report zero decal snapshot blits; explicit logical depth copies can still occur.

## P2-B: depth queries

The adapter deduplicates repeated coordinates within the same unresolved batch, preserving result order. `RG64_OOT_DEPTH_TILE_CACHE=1` additionally preserves cache entries in tiles outside conservative depth-write bounds. The existing tile bookkeeping provides the bounds; each written region invalidates intersecting tile stamps, and full initialization/import resets all stamps. No cached value survives a write to its tile or a target reinitialization. False invalidations are permitted; stale samples are not. The old whole-image generation comparison remains the default. Extra bounded per-adapter metadata is about 39 KiB (plus saved intermediate state). No delays or approximated query answers. The synthetic test requires zero extra readbacks for a disjoint draw, and a fresh read after a touching draw and CPU import.

`[oot-depth-queries]` reports cross-generation hits, far hits, duplicate coordinates, actual probe calls and sample counts. Compare per task/controlled workload, not cumulative totals of different session lengths.

## P1 fog investigation, independent of depth

The pinned donor `cacuracaptors/oot-miyoomini@2a7f379`, `port/gfx/gfx_tri.c:blend_cycle` and `gx_pipe_px`, explicitly executes the first cycle then the second selector/blender. Existing `RG64_OOT_OPAQUE_BLEND=1` covers FOG_SHADE_A + OPA_SURF2 (see `tests/oot-opaque-blend.c`), whereas without it the current mapping can omit fog for this known mode. This is a real synthetic gap, not yet the confirmed issue #4 cause. The existing ucode/clipping fixtures cover specific fog transitions but cannot establish the scene's mode.

Enable `RG64_OOT_FOG_TRACE=1` only for a labeled reproduction. At shutdown, at most 32 distinct fog-relevant mode records plus overflow count report raw other-mode L, cycles, geometry flag, applied fog, GL blend/opaque/affine mapping, submitted alpha min/max, fog multiplier/offset ranges and fog color min/max. Task ranges are correlation aids, not physical frame times. No readbacks or per-primitive logs. Keep a short scene and compare with the existing opaque-blend option separately (not combined with a performance run). A missing or overflowing group is inconclusive. These are submitted triangles, not fragment coverage or final visibility.

## Device comparisons (same build, one variable at a time)

1. Resident control: RG64_ZC_DECAL_TOLERANCE=resident, unset RG64_RECEIVER_DZ, RG64_DECAL_DIRECT and RG64_OOT_DEPTH_TILE_CACHE.
2. Resident Direct: same + RG64_DECAL_DIRECT=1.
3. Tile cache: same control + RG64_OOT_DEPTH_TILE_CACHE=1.
4. Combined only after individual acceptance. Receiver-DZ is a separate fidelity experiment.

Use RG64_RENDERER_METRICS=1 for bounded counters, then timing separately with identical profiling settings. Use fixed 320x240, 20 Hz simulation, both panels, same route and save, same cache/thermal state. Unset SDL_BANANA_READBACK rather than setting it to 0. Record task counts, shader builds, readbacks, snapshot blits, direct batches, p50/p95/p99 and physical panel video; if direct sampling is slower, retain snapshots. Do not enable fog tracing in performance tests. Do not install over the validated Foundation or historical A/B package. No claim that P0/P1/P2 are globally complete.
