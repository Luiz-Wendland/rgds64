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
