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
