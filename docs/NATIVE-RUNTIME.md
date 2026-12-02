# Native runtime integration boundary

## Current implementation

The OOT interpreter and GPU adapter are built as `rgds64-oot-adapter`, a
reusable static library. The replay executable is a consumer of that library,
not the owner of the renderer implementation. The generated donor sources
remain pinned and isolated from the donor checkout.

RGDS64 now supports two EGL ownership models:

- `rg64_create`: owned surfaceless/pbuffer EGL for replay and diagnostics.
- `rg64_attach_current`: attach to a caller-owned fresh GLES3 EGL drawable.
  The platform must keep that context current, give RGDS64 exclusive GL
  state ownership, and destroy RGDS64 before destroying the context. The
  renderer destroys its own GL resources but does not unbind, destroy or
  terminate borrowed EGL. A GLX context is not supported.

`rg64_present_color` flushes the ordered batch and GPU-blits a resident
color target to a destination rectangle in the default framebuffer. It
clears letterbox bars and restores the active target and scissor. It does
not perform readback, force a completion wait, or swap. The caller owns
swap and pacing. This is a GPU-side copy, not a promise of zero-copy
physical scanout. The tests use a borrowed pbuffer and validate pixels,
resource lifetime, and zero readbacks before the explicit test read.

The OOT adapter exposes `oot_gpu_complete_task`, which returns its selected
GPU color ID and corresponding guest address without reading pixels. The
ordinary replay wrapper still performs its explicit diagnostic readback.

## Intended platform flow

The platform creates a dedicated GLES3 EGL context/window (e.g. SDL2
KMSDRM, after verifying BananaOS's actual backend), then attaches RGDS64.
It must supply actual drawable dimensions, use a non-multisampled default
framebuffer, and call `rg64_resize_drawable` for drawable changes. It owns
the EGL/DRM lifecycle, panel choice, orientation, input, audio and swap.

For a task rendered using the existing replay semantics:

```c
uint32_t color_id, address;
if (gx_render(display_list, NULL) != 0 ||
    !oot_gpu_complete_task(&color_id, &address))
    return ERROR;
/* The platform must confirm that address is the intended VI image. */
if (!rg64_present_color(renderer, color_id, dst_x, dst_y, dst_w, dst_h, 0))
    return ERROR;
/* platform_swap(); */
```

The ID remains valid until task reset/destruction. `oot_gpu_stop` owns and
destroys the renderer object; for a borrowed context it leaves platform EGL
intact. Do not call renderer functions from the audio/input threads.
Do not interleave unrelated GL calls with the tracked GL state.

## Remaining integration gates (not implemented)

1. Identify the actual native runtime source, pinned revision and build path;
   audit ARM32 assumptions in fixed-address loading, relocations, guest
   structures, pointer conversions, generated assets and saves. AArch64
   replay success does not prove that the game runtime can boot.
2. Link the adapter in place of duplicate donor interpreter/graphics
   objects, retain the software reference separately, and map the actual
   runtime task/VI lifecycle. The last color target chosen by replay is
   provisional; a live runtime must use its real VI-selected framebuffer.
3. Replace task-reset framebuffer semantics with correct live image
   ownership and explicit CPU reads/writes/aliases. Do not re-upload or
   clear a live image merely because a new display list begins. Texture
   cache identity/lifetime must cover changes to runtime texture options.
   Framebuffer-to-TMEM, S2DEX and depth initialization limitations remain.
4. Build a dedicated, isolated platform harness against the actual
   BananaOS SDL/EGL environment. Test launch permissions, both panels,
   orientation, frame pacing and menu recovery. The pbuffer test does not
   validate physical presentation, KMS/GBM compatibility or SDL scanout.
5. Bring up gameplay in a new experimental executable with its own
   configuration and save directory. Preserve the installed software
   port. Measure simulation speed, presentation and audio together.

No game boot, physical presentation or gameplay FPS is claimed by this
boundary. The next hardware build should combine the already implemented
resource and submission optimizations with these synthetic platform tests.

## Continuous capture and SDL2 harness (implementation batch)

The shared OOTCAP1 reader preloads bounded sparse pages. `--sequence FRAMES CAPTURE...` restores the same fixed private guest RAM for each scene (MADV_DONTNEED, with a full zero fallback), validates each cold reference and a warm sweep, then cycles up to 16 captures for a bounded number of measured frames with resident caches, targets and GPU blits. No per-frame readback or explicit completion wait occurs in the measured loop. A final drain is timed separately; per-scene RGBA and target identity are checked again after the loop. It is a replay throughput workload, not simulation or actual gameplay. The benchmark reports restore, submission, blit, swap and total host timing plus readback and resource counters. Scene transitions still reinitialize logical captured color/depth content; real live framebuffer ownership remains open.

The optional `rgds64-oot-window` harness uses the same sequence, a fresh SDL2 GLES3 EGL drawable, caller-owned swap, optional frame pacing, Escape/controller Back/quit, explicit display and region selection, and 4:3 letterboxing. The native build enables it and tests it in Xvfb; the BananaOS cross-build uses pinned SDL2 2.32.10 headers and the actual shipped AArch64 SDL2 DSO. No SDL build from source. The bundled version and patches were checked against BananaLinux v0.5.3.6 and Buildroot 2026.02.3. The physical panel is not validated by Xvfb or QEMU.

### Safe launch and evidence

First run the headless device checks and a mixed capture sequence via SSH:

```sh
EGL_PLATFORM=surfaceless MESA_SHADER_CACHE_DISABLE=true ./rgds64-oot-replay --sequence 120 a.cap b.cap c.cap
```

Use only trusted local captures; the synthetic fixture can be generated with `--fixture`. Keep output/logs local. For the physical harness, start only through a launch method that has released the menu's DRM ownership. Do not kill the menu, change firmware, or open the window from an arbitrary SSH shell. Preserve the existing port. A desktop test is `./rgds64-oot-window --frames 120 --hz 60 a.cap b.cap`. On BananaOS, the KMSDRM single-panel path can be requested with `SDL_VIDEODRIVER=kmsdrm SDL_KMSDRM_FIRST=DSI-2` and `--fullscreen --display 0` if that connector and launcher are verified. For the patched dual-panel path use `SDL_VIDEODRIVER=offscreen SDL_BANANA_PANELS=stack SDL_BANANA_TRACE=1`, the actual combined drawable dimensions, and an explicit `--region X Y W H` for the game area. Unset a forced `EGL_PLATFORM=surfaceless` before a windowed run. Do not assume equal panel dimensions. The GBM patch can fall back to readback; renderer readback counters do not measure SDL-internal readback. Inspect trace and actual display behavior before claiming zero-copy. The harness leaves non-game regions black and does not implement a second-screen UI or audio. Normal exit destroys the renderer while EGL is current, then releases SDL and the window. A finite frame limit is always enforced.

See [ARM64 runtime audit](ARM64-RUNTIME-AUDIT.md) for the next game integration gates. No installed game executable has been replaced.

## Physical window recovery batch

The [official Ports launcher test](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329334815)
confirmed the display handoff and menu recovery, and 800 MHz GPU / 1992 MHz CPU
under the normal performance profile. Mixed headless replay averaged 26.04 ms
including drain for 600 frames, vs 33.98 ms from the menu/SSH session. Both CPU
and GPU policies changed; this is not gameplay FPS. The two SDL KMSDRM window
attempts opened a 1024x768 GLES context but returned before a validated sequence.
The CRTC restoration warning did not identify the initial failure.

This batch keeps the successful headless blit path unchanged and adds a
separate GPU-only texture pass for the borrowed window (default), selectable
with `--present texture|blit`. The texture path samples the resident color
image with a dedicated shader/VAO and nearest/linear sampler, without a CPU
readback or a vertex upload. Both paths preserve the game target and scissor.
The window explicitly binds the default framebuffer before SDL swap. The
borrowed EGL drawable can be replaced while the original context/display stay
current; its actual size is queried before/after swap. Context loss/replacement
still fails rather than silently continuing.

SDL 2.32.10 KMSDRM can recreate its EGL surface on swap and reports some swap
failures only through its video log; see
[upstream KMSDRM swap code](https://github.com/libsdl-org/SDL/blob/release-2.32.10/src/video/kmsdrm/SDL_kmsdrmopengles.c).
The application now captures these errors and logs the first failing stage
before teardown. These are plausible robustness fixes, not a proven root
cause of the earlier physical failure.

### Minimal controlled launch (one package, no game files)

Use the official Ports launcher, with the same temporary isolated entry as
the successful launcher test. Do not directly compete with banana-ui for DRM.
Start with the capture-free visible pattern, which keeps four quadrants on
screen for a bounded number of swaps. The top-left/top-right are red/green;
the bottom-left/bottom-right blue/yellow. The intended single-panel command:

```sh
unset EGL_PLATFORM SDL_BANANA_PANELS
export SDL_VIDEODRIVER=kmsdrm
export SDL_KMSDRM_FIRST="${BANANA_TOP:-DSI-2}"
./rgds64-oot-window --fullscreen --display 0 --hz 60 --frames 600 --smoke
```

The normal `run-port` environment already sets the connector; preserve any
verified launcher overrides. Log stdout/stderr and exit status. Do not
overwrite existing Ports entries. If the smoke passes, run one synthetic
capture through the same window, then the existing six real captures.
Only if needed compare the original `--present blit` path. The first-failure
stage and GL/SDL error are more useful than rerunning the full corpus.
A success log proves the application completed swaps, not that a physical
panel was visible; confirm the colored pattern and menu recovery on-device.
Keep the installed game, saves, firmware and governors untouched.

Native tests cover texture and blit presentation, source scissor/letterbox,
replacement EGL surface under the same context, capture-free and capture
window runs via Xvfb, and invalid-region error reporting. Physical KMSDRM
validation is outstanding. This window-only batch is not a new gameplay
optimization; no repeated headless benchmark is required unless a regression
appears.

## Validated BananaOS GBM alternative

The [hardware report](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329599601) used the same `68eaaee` artifact and official Ports launcher without rebuilding. SDL's patched `offscreen` driver with `SDL_BANANA_PANELS=stack` established EGL on GBM at 1024x1536; the test used the top 1024x768 region. The paced colored smoke and synthetic capture completed 600 frames each, and six real captures completed 600 unpaced frames in 16.711 s. Exact pre/post RGBA validation passed. The menu recovered in 296 ms. Direct visual confirmation of the panel was not recorded, and renderer readback counters do not establish zero SDL-internal copies. Use this GBM path for the next isolated live ARM64 runtime test; the KMSDRM first-swap error is separate and unresolved. The results are not game FPS.

## In-process canonical runtime (experimental portability branch)

The RGDS64::oot_native CMake target and include/rg64_oot_native.h expose
the existing live RDP/TMEM interpreter directly to a same-process owner
thread. It consumes trusted caller-mapped guest memory; it does not fork,
map a memfd, mirror static pages or copy IPC messages. The platform remains
responsible for the EGL context, SDL swap, VI timing and input/audio.
A missing completed VI image is deferred, not synthesized from stale RAM.
Explicit CPU color sync/invalidation and batched depth queries use the same
resident ownership rules as the worker.

The direct test exercises real synthetic display lists, partial CPU writes,
depth queries, a wrong-thread rejection, and VI generation deduplication.
This is a standalone ROM-free consumer, NOT a linked or booted Zelda.

Do not link this archive beside the original game's gx_* interpreter objects:
the donor uses global state. Replace the duplicate interpreter or namespace
its private symbols and establish one owner thread first. In particular,
the worker's private MAP_FIXED scratch remap cannot be used inside a live
game process. Preserve the current v4 worker as a reference and fallback.
Native interpolation needs a write-isolated task snapshot or an explicit
read-only guest resolver plus scratch-owned writes and independent RDP state.
Only after actual ARM64 game boot is confirmed should the direct backend be
wired into its runtime.
