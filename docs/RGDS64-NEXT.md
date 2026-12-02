# RGDS64-next: native OoT fidelity experiment

This branch is a ROM-free, opt-in experiment. It does not replace the renderer,
change the two-display BananaOS backend, require Vulkan, change the base
20 Hz game cadence, or change existing public material/vertex struct layouts.

## Why not import an entire upstream renderer?

- [Angrylion](https://github.com/ata4/angrylion-rdp-plus/blob/master/src/core/n64video/rdp/zbuffer.c#L1556-L1564)
  gives the semantic baseline: a decal has to be near a receiver from both
  directions, and cannot pass on untouched far Z. CPU rasterization is not
  the proposed gameplay backend.
- [paraLLEl-RDP](https://github.com/Themaister/parallel-rdp/blob/master/parallel-rdp/shaders/depth_test.h)
  independently implements the same rule with stored Z/DZ and coverage;
  use it as a reference, not a Vulkan dependency.
- [GLideN64](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/Graphics/OpenGLContext/GLSL/glsl_CombinerProgramBuilderCommon.cpp#L1237-L1274)
  shows a GPU depth shader and derivative-based slope. Its image/attachment
  strategy is not a platform requirement for the RG DS. Its
  [Hyrule trail case](https://github.com/gonetz/GLideN64/issues/1754)
  is a useful matching symptom, not proof of the cause in our port.

## Candidates

- Default: existing GLES depth comparison, with the fixes to Zelda's fog
  state/clipping already in the parent revision.
- `RG64_ZC_DECAL_TOLERANCE=1`: previous one-sided bias for diagnostic comparison.
- `RG64_ZC_DECAL_TOLERANCE=resident`: only read-only OoT DEC triangles
  sample a separate GPU depth snapshot and accept a bounded window on both
  sides. No framebuffer feedback, CPU readback, or depth writes for this
  path. Consecutive decals can batch and reuse the snapshot until depth
  changes; there is a GPU depth blit when it becomes stale. Ordinary draws,
  fog, texture sampling, and output presentation are unchanged.

The new shader uses incoming depth slope as a proxy. It does **not** implement
RDP packed Z, receiver DZ, hidden coverage or exact fixed-point quantization.
It can under-/over-accept particular receivers. On a tiled GPU the blit can
also be expensive; do not enable the candidate by default on that basis.

## Acceptance for a real Zelda build

Run the Zelda port's pinned build recipe against compatible local/private
assets and a separately pinned RGDS64-next source/library. Do not swap a DSO
into a staged package without regenerating its manifest. On an isolated
installation/saves, execute the same path/camera from the same save, resolution
320×240 and base 20 Hz. Compare default, old one-sided and resident options
(in separate processes). Confirm `[zc-raster]` reports mode 5 for resident.
On exit, `[oot-resident-decal]` counts submitted decal triangles and GPU
snapshot blits. The counts show reuse, not GPU time.
Compare a Hyrule dirt path (near/far and camera orbit), Link/tree shadows,
Kakariko fog plus HUD/menu transition, and foreground occlusion. Reject
regressions on either display and record frame times and build IDs. Host
llvmpipe validates semantics; QEMU CPU tests validate ARM64, not Mali.

If the shadow/path still fail with the new test, capture an exact affected
draw/pixel first. Next depth candidate should carry receiver DZ independently
of color, vs. tuning global offset. For fog-only failures, compare Blender
selectors, coverage/alpha and vertex fog in that draw rather than changing Z.
