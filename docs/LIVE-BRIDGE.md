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
