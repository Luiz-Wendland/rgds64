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
