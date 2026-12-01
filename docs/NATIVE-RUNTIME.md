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
