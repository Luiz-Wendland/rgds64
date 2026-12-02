# OoT visual fidelity gate

This branch deliberately starts from the renderer used by the linked
native-clean 8081fec diagnostic. No interpolation, new HUD, ABI change,
renderer approximation change or firmware update is included.

Known evidence: OoT issue 2 confirms Kokiri and pause exit; RGDS64 issues 2
and 3 document both deterministic shadow/blending deviations in offline
captures and intermittent horizontal discontinuities/flicker in live
presentation. These are separate bugs until evidence joins them.

## A/B without game rebuild

Use the exact native-clean binary and save, 320x240, 20 Hz, no interpolation,
same camera, same area, same launcher. Record a physical video. Only change
one variable each run:

| Run | Variables |
| --- | --- |
| A | Current GBM, interval 0, pace 0, no extra diagnostics |
| B | SDL_BANANA_READBACK=1 (presence enables, unset to disable) |
| C | RGDS_NATIVE_SWAP_INTERVAL=1 |
| D | RGDS_NATIVE_PACE=1 (interval 0) |
| E | RGDS_NATIVE_FINISH_BEFORE_SWAP=1 (new renderer only) |

Use SDL_BANANA_TRACE=1 in a separate trace run; it may alter timing.
Check actual path in logs, not just the requested option. Readback is
diagnostic only; it may greatly reduce performance and change timings.
Do not infer confirmed DRM flips from host SDL swaps.

## Native paired captures (new renderer only)

On a private test installation, after verified renderer-only repackaging,
set RGDS_NATIVE_CAPTURE_DIR to a new owner-only 0700 directory and
RGDS_NATIVE_CAPTURE_AT to up to eight comma-separated submitted
presentation numbers. Alternatively create an empty regular request file
inside that directory when the defect appears. RGDS_NATIVE_VISUAL_TRACE=1
logs up to 16384 presentations and swaps with VI sequence, actual selected
target, generation and completed task. Captures are 320x240 GPU target
plus composed top-panel region immediately before SDL swap, in GL row
order converted to PPM top-down. No scanout read. The request is consumed
on a nonblack non-platform-menu presentation. At most eight pairs,
capture failures do not relax renderer validation. Normal path has no
extra readbacks. Physical video is necessary to validate displayed pixels;
a clean captured frame alone cannot disprove intermittent corruption.

If source and composition are both clean when the panel is wrong, isolate
SDL/GBM/KMS buffer ownership, timeout/failed flips and fences first.
If only composition is wrong, inspect viewport/scale/target state.
If source is already wrong, compare the same display list and input
framebuffer to the Miyoo software reference. Isolate one draw or state
transition, create a ROM-free fixture, then correct and compare the
remaining corpus. Track deterministic decal/depth, coverage and blender
modes separately from horizontal bands. Do not weaken format/alias checks
or approve unresolved assets to suppress visual errors.

### Probe one live graphics task without dumping guest memory

The native integrated renderer produces a GPU/top-panel PPM pair, not an
OOTCAP1. The live depth and color may only exist on the GPU. Neither the
ARM32 software recorder nor the retired worker's FI RAM snapshot can
recreate that state. Do not request a RAM dump or treat either path as
a recording of this integrated session.

On an isolated diagnostic build with this change, a separate
`RGDS_NATIVE_VISUAL_TRACE=1` run identifies the `completed_task` that
produced the visibly wrong GPU image. If the sequence repeats in the
same scene, set `RGDS_NATIVE_PROBE=123:153,202` on that test launcher:
the number before the colon is the 1-based graphics task (not the
presentation count); X,Y is a top-left pixel in the 320x240 target.
Use the actual task number and coordinate from the failing session.
Inspect `[native-probe]` begin/end and `Probe:` lines in the private
session log. Only one task is probed, up to 512 events; no assets or
RAM are written. A truncated trace, read error or different task
cannot validate the scene. Readbacks change submission timing: use
this to identify depth/blend/fog state, not to measure performance or
verify that timing-dependent flicker is gone. Keep the same verified
renderer and toggles for each repeated route; similar routes are not
an identical offline replay. Do not share raw logs.

No private captures, saves, game binaries or ROM-derived data in commits
or CI artifacts. Device evidence remains local. Do not ship this branch
as a release or re-pin the game automatically.

## First renderer candidate: imported Z14 depth

Source-confirmed difference: donor gx_pipe_px compares against the stored
big-endian Z14 word (decompressing for decal comparisons); the native
renderer previously initialized every new depth image to far even if the
CPU buffer contained near geometry. RG64_OOT_RESTORE_DEPTH=1 now imports
nonuniform CPU-owned depth into the existing sampled D24 texture using
the donor gx_zdecomp. No new reads from GPU or writes into guest RAM are
needed for import. The all-far fast clear remains. An initialized dirty
color alias explicitly skips import, since RAM cannot be assumed current.
The opt-in is not a general solution for aliases, hidden DZ/coverage,
compressed Z comparison or the original screen bands. Default rendering
is unchanged. A two-pass ROM-free reference fixture exercises real donor
pixel depth comparison, nonuniform row order, invalidation, the probe
cache and the legacy mismatch on the same input. See oot-depth-init tests.

## Second renderer candidate: opaque FORCE_BL modes

Pinned zeldaret gbi.h defines G_RM_OPA_SURF as FORCE_BL with
(P=IN,A=0,M=IN,B=1), not source-alpha blending. The software donor's
blend_cycle returns the input RGB and writes opaque alpha. Its two-cycle
PASS and FOG_SHADE_A first-cycle variants have the same final opaque
operation. The legacy GPU path wrongly mixes these with the destination
if combiner alpha is below 255, and may skip the first fog cycle.
RG64_OOT_OPAQUE_BLEND=1 recognizes only those exact selector patterns,
disables GLES destination blending, preserves the supported fog math and
forces output alpha after the existing alpha/coverage tests. True
translucency and unknown modes retain their old behavior. Test both
paths against the real donor pixel pipeline, comparing RGBA5551 words.
This is not complete RDP blending, coverage, dithering, or hardware
certification. Test depth import and opaque blend separately first.


## External reference study (pinned source snapshots)

Do not restart the native port or replace its interpreter. Compare
implementations at the semantic boundary, not by copying desktop flags.
The donor software renderer is the immediate reference; Angrylion and
paraLLEl-RDP are independent hardware-accuracy references. Donor
equivalence and hardware equivalence are different targets.

| Source | Evidence | Adaptation |
| --- | --- | --- |
| [GLideN64 GLInfo](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/Graphics/OpenGLContext/opengl_GLInfo.cpp) and [shader builder](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/Graphics/OpenGLContext/GLSL/glsl_CombinerProgramBuilderCommon.cpp) | Distinct framebuffer-fetch, image/interlock and fallback depth paths, per-cycle blender selectors | Decode muxes; classify ordinary opaque, alpha, local programmable and feedback-dependent modes. Enable extensions only after real-context tests. |
| [GLideN64 GraphicsDrawer](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/GraphicsDrawer.cpp) | Depth mode selects GL compare and polygon offset; force blender is not enough to determine factors | First validate existing bounded donor decal candidate, then actual compressed depth test if needed. |
| [GLideN64 framebuffer notes](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/FrameBufferEmulationIssues.txt) and [FBInfo](https://github.com/gonetz/GLideN64/blob/a04081ad6a966a9413bea63a55f502e0dc98bb18/src/FrameBufferInfo.cpp) | OoT pause reuses the depth buffer as color and CPU modifies alpha; address-based read/write tracking | Make ownership explicit per range/format/stride/generation; trace every role transition and add pause/partial-update tests. |
| [libultraship OpenGL backend](https://github.com/HarbourMasters/libultraship/blob/759b13401cd6903daa67a00a753066f791622e78/src/fast/backends/gfx_opengl.cpp) | Decal slope-scaled bias, explicit FBO copies and CPU depth queries | Use only as a practical HLE reference. Native code already has a bounded decal candidate; avoid transplanting a desktop bias constant. |
| [Shipwright framebuffer effects](https://github.com/HarbourMasters/Shipwright/blob/5b388a253f3e234e380d18f5db2a2b366b63f26e/soh/soh/framebuffer_effects.c) | Separate pause, blur, reusable and native-resolution framebuffers; once-per-game-frame copy | Retain direct GPU copies for recognized full-screen effects, make their lifetime explicit; preserve native RGBA16 CPU export when required. |
| [RT64 framebuffer manager](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_framebuffer_manager.h) | Address ranges, TMEM copies, reinterpretation and write timestamps | Small native ownership table, not an RT64 transplant. Never silently accept arbitrary partial aliases. |
| [paraLLEl-RDP depth](https://github.com/Themaister/parallel-rdp/blob/1cecd042b2619bc505c12bfdc713808386f2b54d/parallel-rdp/shaders/depth_test.h), [blender](https://github.com/Themaister/parallel-rdp/blob/1cecd042b2619bc505c12bfdc713808386f2b54d/parallel-rdp/shaders/blender.h) | Coverage, hidden DZ, depth mode and memory color are coupled; Vulkan compute differential conformance | Use as independent specification and test design. Do not claim D24+GL_LEQUAL or a constant bias is hardware-exact. |

References are for behavioral research; no external renderer code was
imported. Review licenses before any future source import.

## Ordered GLES fidelity implementation

1. Establish physical presentation independently of OoT. Run the moving
   ROM-free pattern below, first with the exact stock BananaOS 0.5.3.6
   SDL/GBM path. Compare one variable at a time, video plus host trace.
   If the pattern tears, do not change game assets to fix it. The tagged
   SDL patches at 1ebc80c8b545098f23c3bee97f58fe71415469c3 drop the pending
   count after timeout and advance GBM buffer ownership. Do not release
   a buffer merely because a wait timed out; inspect per-CRTC completion,
   actual framebuffer identity, error and teardown semantics before a
   firmware patch. No firmware change in this branch.
2. Re-run paired game capture with the verified diagnostic package at
   320x240/20Hz. Do not use scanout as the renderer reference.
3. CPU-owned depth import and exact opaque selectors: independently
   compare opt-ins against reference fixtures, then real scenes.
4. Decals: run existing --selftest-decal and A/B RG64_ZC_DECAL_TOLERANCE=1.
   Include flat/sloped near and far rejected cases, paths and Link shadow.
   A compressed Z14 compare and per-pixel DZ are later work if the bias
   remains insufficient.
5. Blender: implement local no-memory selectors (including fog/constant
   colors and alpha coverage selection), then exact memory-dependent
   equations only for captured modes. Fixed-function GL blend for
   representable modes; coherent framebuffer fetch if advertised and
   proven by overlapping primitive tests; otherwise separate texture
   copies with flushes and per-primitive correctness. A batch-wide copy
   is not correct if later overlapping primitives need earlier writes.
   Noncoherent extensions need their documented barriers. Never sample
   an attached render target through an ordinary texture sampler.
6. Color/depth ownership: compare actual range/format/stride/generation
   transitions across pause, blur, JPEG, inventory, and TMEM loads.
   Export only GPU-owned bytes actually required by CPU reads; validate
   full-overwrite versus partial-write invalidation. Add read-after-write,
   partial overlap rejection and color-depth-color tests before expanding
   accepted aliases. Avoid interpreting stale RAM as a new GPU image.
7. Match reference RGBA5551 quantization, alpha test, three-point filter,
   TMEM/TLUT invalidation and rectangle edges on captured modes. Add
   coverage and VI filtering only with specific failing tests; no FXAA
   or postprocessing to conceal faults.
8. Freeze a private corpus of title, Kokiri, Hyrule field, Kakariko,
   interiors, inventory, water, fog, shadow and scene changes. Record
   renderer revision, ROM/cart identity, resolution, mode, GPU driver,
   exact first failing draw and per-region differences. Keep captures
   private. Prioritize deterministic correctness, then optimize. No
   60Hz interpolation or new HUD before this gate.

## ROM-free physical motion diagnostic

Use the BananaOS SDK-built rgds64-oot-window (not a desktop ARM64
binary). Launch through an isolated port with the same SDL/DRM panel
environment as the game and exclusive display ownership. Do not launch
a second KMS client over the active launcher. Preserve panel restoration.

    unset SDL_BANANA_READBACK
    ./rgds64-oot-window --smoke --motion --size 320 240 --frames 600 --hz 20 --interval 0 --present texture

The stripe should remain vertically continuous and the two eight-bit
phase markers should match. Film with a camera: rolling shutter can
produce apparent discontinuities, so compare repeated video runs and
the physical view. A host swap is not a confirmed physical flip.
For additional isolated runs change only one of:
SDL_BANANA_READBACK=1, --interval 1, --finish, --present blit,
or --hz 60 (60 is a diagnostic pattern, not a gameplay claim).
--trace-swaps prints bounded host swap timings and the phase ID;
SDL_BANANA_TRACE=1 adds firmware tracing but changes timing.
The context prints GLES version and extension flags. These flags
alone do not prove that framebuffer fetch, interlock or PLS works.
No image readback in the moving pattern. CI can validate the drawing
and swap path under Xvfb/llvmpipe, not physical DRM or Panfrost.

The BananaOS diagnostic package contains only public code and synthetic
fixtures, including depth and opaque-blend tests. Run tools/device-check.sh
for the headless checks before physical presentation. Use separate test
installation and do not replace the working game until hardware evidence
supports the fix. Exact private game package provenance must still be
verified before renderer substitution.

## Native performance and stability discipline

The two-panel target is mandatory. Do not replace the stacked presentation
with a single-panel architecture. BananaDS demonstrates a better long-term
presentation contract: one atomic commit for both CRTCs, separate rendering
and presentation, bounded frame queue, release after both completion events.
Its source at [frontend_kms.cpp](https://github.com/JorreFog/SuperDrastic/blob/e54aaa8e2693352ad9f33a0d3d75ea4b887f1957/bananads/src/frontend_kms.cpp)
is a behavioral reference, not code to transplant: it writes software
frames into dumb buffers, whereas RGDS64 uses GPU-rendered GBM images.
For any future atomic GBM backend use stable buffer identity, per-CRTC
completion masks, test-only capability checks, bounded queues, and recovery
on timeout/failed commit without prematurely releasing displayed buffers.
Keep the existing firmware and dual-panel launcher for the present A/B
tests. Atomic commits do not imply that two independent panel refreshes
are physically phase locked.

Following BananaDS's [PERF.md](https://github.com/JorreFog/SuperDrastic/blob/e54aaa8e2693352ad9f33a0d3d75ea4b887f1957/bananads/docs/PERF.md),
make changes independently, compare captured images and audio, measure
the same workload before and after, and enable only proven improvements.
Use RGDS_NATIVE_PROFILE=1 for bounded native owner histograms at exit:
task, color_sync, invalidate, depth, compose, swap, host_game_interval
(menu excluded, reset across UI changes). The renderer reports shader
builds/evictions, draws, copies, readbacks, bytes and host driver times.
No extra GL readbacks or GPU waits are introduced by profiling. These
are CPU/driver wall times, not GPU execution or physical flip timings.
For stable 20 Hz the game interval target is 50 ms; report tail latency,
counts and audio underruns, not only average FPS. Profile independently
of captures, trace logging and wait-idle experiments.

Optimize confirmed stalls first: redundant synchronization/readbacks
under explicit ownership; shader and texture cache churn; batching
that preserves primitive ordering; repeated state updates; idle
companion content. Then A/B compiler IPO/LTO for the renderer only,
with identical output and ABI audit. CPU affinity, priority, clock
floor and audio rate experiments are lower priority. No unsafe
fast-math, skipped required depth/color updates, disabled validation,
or shader simplifications that hide defects. Preserve both panels,
original game rate, normal SRAM and the previous verified package.

## Depth-domain differential (experimental/oot-fidelity-depth)

Start with the 320×240 original-rate mode and keep the two-panel setup.
[GLideN64 #1754](https://github.com/gonetz/GLideN64/issues/1754#issuecomment-373393726)
documents the same disappearing dirt path on modern OpenGL. The shader
experiment in [PR #1763](https://github.com/gonetz/GLideN64/pull/1763) also
shows why a fixed global offset is insufficient for shadows. The
[libultraship decal fix](https://github.com/HarbourMasters/libultraship/commit/927ff7a2c865f59afac66d598ac19564eb05f824)
keeps decal-specific behavior separate across OpenGL, Metal and D3D11.
Keep those distinctions; do not copy bias constants, add a per-draw
framebuffer readback, or enable a driver extension based on another GPU.
The [Adreno](https://github.com/gonetz/GLideN64/commit/35554dabf06d85f4378b1266d4c37e674e7c4d92)
and [Intel](https://github.com/gonetz/GLideN64/commit/7a6289b270b95fa436692840e617cc12c82838fe)
GLideN64 corrections are further evidence that destination-depth shader
paths must be verified on the actual driver.

A distinct bug in this port: the donor converts viewport Z to integer
Z18 using 1023×256, while the GLES triangle was normalized directly to
the full Z18 range (262143). The two differ by about 128 Z18 units at
half depth. The new test uses the donor pixel pipeline to compare a
triangle over a restored depth image with both nearer and farther
samples. The old GLES path wrongly hides the decal on the farther
samples; mapping triangle depth to the same domain as import, clear,
and queries fixes it without changing the depth-write policy. The
bounded decal tolerance remains a separate experiment. This correction
does not implement full N64 Z/DZ/coverage, and is not a claim that
Kokiri/Hyrule shadows, dirt paths, or fog are fixed on Mali-G52.

Use trusted local OOTCAP1 files only. To isolate initial depth in replay:

    rgds64-oot-replay --captured-depth far private.cap far.ppm
    rgds64-oot-replay --captured-depth keep private.cap keep.ppm

Both branches use the same sampled-depth attachment. Keep requires every
page of the captured starting depth buffer; it will not silently use the
zero-filled holes of a sparse capture. Compare against the same capture
replayed with Miyoo software and probe a known wrong pixel in both. Cases
where the live GPU already owned depth or a previous frame's color is
required cannot be made deterministic by a RAM snapshot alone. The six
old public report images are evidence of discrepancies, not a
replacement for the original private captures.

For a specific bad pixel, use identical capture bytes and the same replay
binary/driver for both arms. Keep the initial depth seed fixed; change only
the decal option. This produces per-draw probes, RDP state counts and the
final image in the same invocation. For example, from a private directory:

    umask 077
    sha256sum ./rgds64-oot-replay private.cap > inputs.before.sha256
    ./rgds64-oot-replay --captured-depth keep --inspect --probe 153,202 private.cap baseline.ppm > baseline.log 2>&1
    ./rgds64-oot-replay --captured-depth keep --inspect --probe 153,202 --experiment decal-tolerance private.cap decal.ppm > decal.log 2>&1
    sha256sum -c inputs.before.sha256

Confirm the same renderer and output target, that the probe and inspection
were not truncated, and compare the draw/TMEM/render state where the pixel
first diverges. Pick the coordinate from the actual failing frame, not
from this example. Use `far` in both arms only as an explicit separate
comparison, not a fallback for missing pages. A favorable pixel is not
sufficient: inspect nearby occluders and a region that should not change.
Do not publish either image, capture or the raw logs. This is an offline
diagnostic; it does not prove persistence between live GPU tasks.

### Fog across the lateral guardband

The pinned [OoT F3DZEX2 disassembly](https://github.com/Mr-Wiseguy/f3dex2/blob/bd31393fd02b89e024b043c8c50c9a5a10143fb6/f3dex2.s#L1162-L1218)
interpolates the stored RGBA for a new clipping vertex, turns off fog
writeback for that vertex and retains existing vertices by index. A modern
reference, [libultraship Fast3D](https://github.com/HarbourMasters/libultraship/blob/759b13401cd6903daa67a00a753066f791622e78/src/fast/interpreter.cpp#L1765-L1786),
also assigns fog to shade alpha when vertices are transformed, not at each
draw. Our prepared renderer was applying the draw-time fog range to all
vertices as soon as a triangle crossed the lateral guardband. This could
change the fog on the visible part of the triangle as the camera moved.

For positive-W lateral clipping, preserve cached alpha and interpolate it
on edges in clip space. Leave the pinned donor's RGB interpolation and
behind-camera fallback unchanged. The ROM-free interpreter test switches
fog range after vertex loads and checks the original cached alpha (32/160)
and a clipped edge (96 with equal W, about 74.67 with unequal W). Previously
the old visible vertices became 224. This addresses a discontinuity in the
code; it is not evidence about which specific Zelda scene triggered it,
and does not change shadow/decal depth or normal presentation.

### Fog range across microcode changes

[GLideN64 #640](https://github.com/gonetz/GLideN64/issues/640) documented Zelda
applying the wrong fog to Link outside the Temple of Time.
[GLideN64's fix](https://github.com/gonetz/GLideN64/commit/7aa360c9007d5b5f8c020d68341585e1f5b24b03)
and [libultraship's fix](https://github.com/HarbourMasters/libultraship/commit/cb246e5e94f04656067b548fbadd15b370c0dec0)
both clear the two fog coefficients on the microcode command. Zelda
issues the S2DEX2/F3DZEX switch when drawing some room backgrounds and the
pause map. The pinned donor counted the command but carried its old range over.

The prepared interpreter now clears only the RSP coefficients when it
dispatches the command. Fog color is RDP state and stays intact. The synthetic
display-list regression fails before the change (a newly loaded vertex retains
fog alpha 160 rather than zero), then checks a fresh fog command and non-fog
vertex alpha. This does not establish which fog path is wrong in the reported
RG DS gameplay or validate the draw sequence of a real room.

### Shadow visibility is not the same as an opaque road decal

The stock [actor shadow](https://github.com/zeldaret/oot/blob/62a67e2fecc66386f054973d9557dc327da90e30/src/code/z_actor.c#L79)
uses [SETUPDL_44](https://github.com/zeldaret/oot/blob/62a67e2fecc66386f054973d9557dc327da90e30/src/code/z_rcp.c#L511):
read-only decal depth, with per-vertex fog in the first blender pass
and source-alpha composition over the floor in the second. Treating it
as an opaque decal can hide a blend regression. Removing depth can
paint through foreground geometry.

The ROM-free depth fixture now also uses those selector and render mode
bits with constant source alpha in place of the shadow texture. Across
two frames at −8/+8 Z18 units relative to the stored floor, the donor's
16-unit flat tolerance preserves the same fogged shadow in both frames;
unbiased GLES loses it in the +8 frame. The existing opt-in tolerance
matches both RGB results and still rejects the nearer occluder, without
writing depth. The fixture imports CPU-owned depth explicitly and does
not cover actual shadow alpha textures, coverage, depth already resident
from preceding GPU tasks, or flicker on Mali. It does not enable the
tolerance in gameplay.

`oot-depth-resident-shadow` repeats that comparison with the initial
CPU-depth import disabled. The floor and nearer occluder are rendered
into resident GLES depth in one task. The same shadow is rendered in a
second task without copying depth back or seeding it from RAM. GLES
still loses the shadow in the +8 sample without the existing opt-in;
the opt-in preserves it, leaves the foreground occlusion intact, and
retains the expected depth on both sides. This isolates the depth-edge
effect from import/ownership bugs without asserting it is the only
source of flicker in gameplay.

`oot-depth-resident-slope` adds a floor slope of 16 Z18 units/pixel.
The candidate preserves both −24/+24 decal samples where the donor agrees
and rejects the +96 sample. It also leaves a +40 *ordinary* depth-tested
draw hidden with or without the candidate, even though +40 lies inside
the decal's 48-unit allowance. The closer left-hand occluder and stored
depth remain unchanged. This is a synthetic dispatch/occlusion gate, not
a captured dirt path or a measurement on the Mali GPU.

`oot-depth-resident-path` exercises a distinct renderer path: an opaque,
point-sampled two-color texture layer over the same sloped GPU floor.
It compares each visible texel against the software donor. The +24 layer
disappears in unbiased GLES, and the candidate restores both sampled
colors without painting through the foreground. The out-of-tolerance
decal and ordinary-depth control remain hidden. Texture decode, coverage,
the original Hyrule Field mesh and Mali are outside this fixture.
