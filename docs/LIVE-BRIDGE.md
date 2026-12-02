# Experimental live ARM32 -> ARM64 graphics bridge

This is a first gameplay integration path, **not a new capture benchmark**.
The existing native ARM32 game keeps its game objects, ROM asset layout,
input, audio, VI, DRM presentation and SRAM. A separate native ARM64 process
owns the GLES context on Mali and executes the actual display lists.

The single graphics worker launches the helper with an inherited local
SEQPACKET socket and anonymous 16 MiB memfd. Requests contain only a fixed
width sequence number, display-list address and guest range end. For the
first bring-up, each task mirrors readable mapped guest memory (including
linked static assets above 4 MiB); holes are cleared. The ARM64 worker maps
the mirror at 0x80000000, retains its own RDP state and texture caches,
interprets the live task, and exports all registered 320x240 RGBA16 color
targets to the shared file. The ARM32 client validates every destination
against writable guest mappings before copying **only** those color ranges.
The existing VI chooses the framebuffer; no second display owner.

This intentionally prioritizes the earliest real GPU gameplay attempt over
zero-copy optimization. Full snapshot traffic and GPU color readbacks are
temporary costs. The helper is headless (surfaceless EGL); the already
validated GBM path will take over presentation after live VI/target identity
and CPU access synchronization are proven. No claims about game FPS.

Limitations: trusted game only, not a sandbox. No shared native pointers;
the guest address range is bounded. The parent must keep display-list
inputs alive according to its scheduler. Depth initialization remains an
approximation, no CPU depth export yet, and unsupported framebuffer-to-TMEM
reads, S2DEX backgrounds, non-320x240 target formats or overlapping aliases
fail explicitly. Do not silently fall back mid-task after a GPU failure:
the GPU's persistent RDP state differs from the unused software renderer.
The prototype must be launched from a separate working directory with
isolated saves; no savestate compatibility claim.

Native CI exercises the actual socket/memfd client/worker boundary with two
live command lists and verifies RGBA16 color writeback and retained RDP
state, without a ROM. This is not a full game boot test. The BananaOS package
includes rgds64-oot-bridge and rgds64-oot-bridge-test. Never run a second DRM
owner from SSH. A bridge smoke can be run under the official Ports profile:

    unset LIBGL_ALWAYS_SOFTWARE
    ./rgds64-oot-bridge-test "$PWD/rgds64-oot-bridge"

Actual ARM32 game integration is maintained in the isolated oot-rgds-test
GPU bridge branch; use matching protocol version and pinned sources.

## Zero-copy resident path (primary development target)

The copy/writeback bridge above is now a diagnostic reference only. The new
`rgds64-oot-zc` worker uses protocol v1 in `rg64_oot_zc_wire.h`, separate
from the copy bridge protocol. The ARM32 parent maps the real N64 RAM
(4 MiB) at 0x80000000 using a sealed memfd; the ARM64 worker maps the same
physical pages at the same guest addresses. No full per-task RAM snapshot,
no framebuffer copy-back in ordinary task completion. Readable ARM32 ELF
statics outside the shared heap are mirrored once, with changed writable
pages refreshed before tasks. This is an explicitly measured exception,
not a claim that every byte of the runtime is shared. The static mirror
assumes stable mappings and the game's existing input-lifetime contract.

Persistent GPU color/depth registries use guest address identity across
actual tasks. RDP state and TMEM persist; no capture reset. A bounded socket
request submits a display list, an atomic VI mailbox selects the image to
present. The ARM64 worker owns the only SDL/GBM context and swaps without a
normal frame readback. The game keeps independent VI timing and evdev.
The validated BananaOS SDL offscreen stack must be used; KMSDRM is not the
primary path. CPU-generated color uploads, framebuffer-to-TMEM sync and
explicit CPU color reads are exceptions. CPU depth reads use an opt-in
sampleable depth texture and one RGBA pixel readback with approximate
N64 Z18 compression. CPU writes require sync/invalidation. Unsupported
size/format/alias/S2DEX/depth-to-TMEM cases fail with a stage, not a silent
fallback; this is still an initial gameplay experiment.

The native CI test submits live commands from a shared 4 MiB mapping and
from an ARM32-style static range, checks persistent partial fills, no
normal presentation readback, explicit readback, invalidation, changed
static-page accounting, VI mailbox and a sampled depth query. Xvfb uses
the same path with real SDL swaps. The target package also includes
`oot-zc-test-armhf` (static ARM32) so the device can validate mixed ABI IPC
with the ARM64 worker. Native CI is not physical GBM validation.

The actual ARM32 runtime hooks are maintained in the isolated
`oot-rgds-test/experimental/gpu-zero-copy` branch. Use its documented
launch wrapper; do not launch a competing renderer alongside banana-ui or
the installed Zelda. Full CPU-access/asset lifetime audit, pause-menu
render targets and physical panel confirmation are still required.

## Live gameplay follow-up (issue #2)

The `22f6321` worker and ARM32 game reached the menu on the device.
The next explicit blocker was S2DEX backgrounds, after 509 tasks. ALSA
initialization also failed on the game side. Those runs are real game
execution, but not confirmed gameplay or independently measured scanout.

This batch adds a dedicated integer point-sampled background shader:
COPY and 1CYC geometry, negative/clipped frame origins, wrap, flip,
RGBA16, CI4/CI8 with the donor's TLUT interpretation and the donor's
I8/IA8 grayscale approximation. Background inputs are content-checked
and cached; GPU-resident RGBA16 sources are sampled directly. Exact
self-copy uses a GPU scratch image. No ordinary framebuffer readback
or CPU destination raster. Unsupported dimensions/formats and partial
aliases remain explicit failures. Synthetic tests compare every pixel
against the original software loop and exercise real display lists
through the zero-copy IPC. This does not implement all S2DEX sprites
or exact microcode/RDP coverage.

The port can emit explicit resident full-screen copy commands for
pause/transition (tags 0x5a434001 through 0x5a434003). Exact-address
color/depth role transitions invalidate the inactive representation;
simultaneous color/depth aliasing and partial overlap remain unsupported.
Internal framebuffer-to-TMEM conversion is limited to one export per
image generation per task, without discarding the parent's explicit
synchronization obligation. OoT's coverage filter can be bypassed only
in its experimental pause path: this is a visual approximation.

`RG64_ZC_PROFILE=1` enables bounded host wall-time histograms for
client static refresh, task round trip, IPC, worker interpretation,
flush, selective sync/depth, presentation and SDL swap. Logs contain
sample counts, mean and approximate p50/p95/p99/max. These are NOT GPU
timer queries or confirmed display flips. Image generations skip
unchanged mailbox notifications, and report coalesced/unchanged
notifications separately from successful swaps. Explicit diagnostic
present requests are not suppressed. Repeated depth samples are cached
only for the same depth generation.

Optional page-isolated mutable game sections may be mapped onto their
guest offsets in the same memfd before gameplay starts. The client
verifies mapping permissions and memfd identity; matching shared ranges
are excluded from the per-task scan and writeback. The old private
static mirror is still the default until the real game layout is
validated. One startup migration copy is required for such sections;
it is reported as shared-static size, not counted as ordinary
per-task copying. Remaining private ELF pages are still scanned, and
the scan/copy byte counters are reported independently.

Do not conflate source implementation, ROM-free CI, and a validated
menu-to-gameplay transition. The next device run must use a matching
new ARM32 game build and worker; do not repeat the old 40-run matrix.

## Live follow-up 2: unsupported fill and flicker (issue #2)

The physical run of `b257e06` exercised 324 S2DEX backgrounds (one
upload), opened the native ALSA route, then failed after 2,079 tasks at
`unsupported fill target`. The log did not identify the rejected
width/format. The pinned game source shows a concrete unsupported
operation in `Player_DrawPauseImpl`: 64x112 color and depth inside the
main framebuffer allocation, with depth clear before SETZIMG. This is
a source-confirmed compatibility gap, not proof of the failed command.

The live adapter now supports explicit portrait tags 0x5a434004..007:
declare depth and color addresses, end the preview, export the RGBA5551
texture. Private 64x112 GPU color/depth/scratch objects isolate this
lifetime from main VI color/depth even at overlapping guest addresses.
The preview uses its own viewport normalization, scissor, fill and
depth attachment. Its export is a bounded 14 KiB exceptional GPU
readback to the real shared heap, not a normal presentation readback.
The game replaces its legacy preview copy/coverage/AA pass with this
explicit export; exact coverage and visual fidelity remain unverified.
Software donor pause/preview tags 0x54585434..39 are suppressed in
live mode so they cannot write stale software pixels over GPU-owned
memory. Other unknown formats, dimensions and aliases still fail with
the first target state/rectangle diagnostic rather than corrupt memory.

Protocol v2 publishes the latest completed client task with VI.
The worker presents only a completed full-size color generation for
mailbox requests; unknown or invalidated targets defer without loading
RAM. Explicit diagnostic presents retain their old semantics. This is
a candidate fix for stale/unrendered VI selections, not a complete
swapchain ownership/fence implementation and not proof of the reported
flicker cause. `RG64_ZC_TRACE=1` streams a bounded sequence of task,
VI request/defer/swap, and target-bind events; the last 256 worker
events are retained on failure. Traces contain local addresses and
must not be posted publicly in raw form. Requested vs delivered task
epochs and `vi_newer_than_request` expose latest-value replacement.
Use trace off for separate performance comparison.

Depth: 16x16 tile masks identify only samples provably still at the
far clear value. A depth-writing triangle conservatively invalidates
its intersecting tiles, non-far clears invalidate affected tiles,
and full far clears restore known-far bits. Other samples use the
existing GPU readback/cache. No approximate shadow/decal bias is
enabled. Static refresh takes one CPU snapshot per changed page for
consistent baseline/mirror bytes and counts changed pages; this does
not remove the remaining scan or replace resource ownership barriers.
Shared static pages remain opt-in until tested on the real game.

Tests cover small-target clear/draw/depth/texture export, main-target
preservation, delayed VI publication and mixed far/non-far depth reads
over the real protocol. Run the normal CI gates once for the batch.
Next device checkpoint is a scene-labeled run from file selection
through movement, pause/inventory and transition; capture first visible
flicker and correlate monotonic timestamps, VI generation and swaps.
Do not report a root cause or gameplay FPS without that evidence.

## Live follow-up 3: gameplay, raster fidelity and performance diagnostics

Issue #3 documents real outdoor gameplay on the mixed ARMHF/AArch64
build, 3993 tasks/presents, normal exit, 10532 readbacks and 11861 depth
samples. The unsynchronized top DRM captures cannot establish physical
tearing. Do not equate host swap calls with CRTC flip completions or game
simulation FPS.

The donor's `tri_setup` computes affine RGBA gradients and quantizes
triangle screen vertices to quarter pixels. The adapter now does the
same, retaining perspective UVs. `RG64_ZC_LEGACY_RASTER=1` selects the
previous live behavior; `RG64_ZC_DECAL_TOLERANCE=1` is a separate
experimental decal bias, off by default. Neither is a claim of complete
RDP blender/coverage/fog fidelity or proof of the observed bands.

Protocol v3 adds up to 32 actual depth sample coordinates/words in the
control page, synchronized by one locked request. Known-far and cached
samples still bypass readback; all misses use one packed GPU draw/read.
The game batches point-light samples in the original callback. It does
not skip visibility checks or replace scene depth with a guess.
Old clients/workers must not be mixed. `RGDS_ZC_DEPTH_BATCH=0` is the
scalar comparison mode.

### Diagnostic presentation

`RG64_ZC_OVERLAY=1` draws an independent 512x384 HUD into the lower
panel in the SAME context and swap as the game. Samples at 1 Hz, with a
small CPU-generated bitmap upload, never reads the game image or
takes ownership of DRM. System CPU and per-process CPU are separate
metrics (process 100% = one logical core). GPU utilization uses the
read-only devfreq load if available, otherwise Panfrost client engine
max when exported by fdinfo; unavailable metrics are N/A. Frequency
is never used as a proxy for utilization. RSS values can overlap due
to shared mappings and must not be summed. HUD measures host swaps,
task time, depth/readbacks, process memory, static mirror and cadence.
Disable overlay and tracing when measuring an unbiased baseline.

Opt-in synchronized paired capture (private local tmpfs directory):

```sh
export RG64_ZC_CAPTURE_DIR="$(mktemp -d /tmp/rgds64-capture.XXXXXX)"
export RG64_ZC_CAPTURE_AT=400,800
# While running, from SSH, trigger one next nonblack presentation:
touch "$RG64_ZC_CAPTURE_DIR/request"
```

The worker writes the 320x240 GPU color target and top drawable before
swap with the same task/presentation/generation timestamp. Both reads
are synchronized and exceptional; at most eight pairs per run, no
automatic upload. Normal presentation still does no readback. A
capture cannot prove what the physical panel actually scanned out.

Separate one-variable presentation comparisons:
- Default GBM, `RG64_ZC_SWAP_INTERVAL=0`.
- `RG64_ZC_SWAP_INTERVAL=1` requests interval 1 and logs what SDL
  reports; this is not a confirmed physical page-flip fence.
- `RG64_ZC_FINISH_BEFORE_SWAP=1` forces GPU completion, diagnostic only.
- `SDL_BANANA_TRACE=1` enables the firmware's GBM diagnostics.
- `SDL_BANANA_READBACK=1` selects the firmware's CPU readback fallback
  for an isolated comparison ONLY; unset it to return to zero-copy.
  It can change timing substantially and is not the target architecture.

The public BananaLinux SDL patch waits on pending flip events and can
clear its pending count after a timeout; page-flip errors may only be
logged when tracing. This is a potential ownership/visibility issue
outside this renderer, not proven on the installed release. No
firmware or SDL library is replaced. Compare synchronized captures
against a physical recording before attributing the bands.

Local reporting:

```sh
python3 tools/analyze-zc-session.py zc-session.log \
  --baseline old-session.log --out private-analysis
```

Markdown, JSON, swap and delta CSVs preserve scene/task labels,
deduplicate history and avoid inferring intervals across bounded trace
gaps. Missing metrics are not zero. Capture filenames and raw guest
addresses are excluded from the summary. Keep session files private.
