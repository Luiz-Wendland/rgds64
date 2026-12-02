# Miyoo64 ports: one ARM64 build pipeline, one RGDS64 renderer

The input is an existing Miyoo64 source port, not its executable or the
Nintendo ROM as executable code. Reuse the donor's game logic and Fast3D
interpreter. The BananaOS toolchain produces the game executable directly
for AArch64; the renderer consumes the frontend's batches in the same process.
The game revision pins local data extraction. Nothing uploads a user's data.

## Common pipeline

1. Pin donor revision, frontend ABI, approved assets recipe and acceptance
   scenes in a game recipe. Apply per-game source patches in a clean local
   tree. Keep the GPU reference port usable separately.
2. Check ARM64 code and runtime dependencies without a ROM where possible.
   Audit fixed-address assumptions, serialization and portable source rules.
3. Audit frontend draw format, shader selectors, texture/sampler state,
   depth and framebuffer ownership. Link the same RGDS64 library per game,
   through a thin adapter. The frontend-specific boundary must not leak into
   the shared shader renderer.
4. Run a real frame comparison against the reference, with a defined
   fallback at backend selection time. Do not switch GL backends silently
   halfway through a frame. Require title, gameplay, audio, controls, saves
   and clean launcher return per game. Stage locally.

## First adapter on this branch

`adapters/fast3d` consumes the **PC Fast3D** clip-space float VBO and shader
IDs. It is separate from the existing Miyoo handheld packed 28-byte vertex
adapter. It validates lengths, preserves GL clip positions and normalized UV,
maps a single varying color and eligible combiner selects, and submits
supported batches to RGDS64. It does not yet handle the full state interface
or hook the actual SM64 game loop. Specifically, fog, noise, multiple varying colors and some combiner selectors are not
mapped. Texture-edge cutouts use the common opaque-cutout path with threshold
77 on the quantized 8-bit combiner output; compare edges against game frames
before claiming equivalence.
The submission helper requires the caller to gate out non-default sampler,
decal and viewport semantics; a static candidate is not a verified frame.

Without a ROM, the pinned SM64 startup table yielded 17 candidates out of 26.
The first blockers for the other nine: four fog, three noise and two
multiple color inputs. The table is not runtime coverage.
ROM-free Mesa checks rendered synthetic shade, texture and alpha cutout batches through
actual RGDS64 and checked pixels. No game boot or hardware validation.

```sh
cc -std=c11 -Iinclude adapters/fast3d/pc.c tools/fast3d-probe.c -lm -o /tmp/rgds64-fast3d-probe
python3 tools/fast3d-inventory.py sm64 /path/to/miyoo64 /tmp/rgds64-fast3d-probe
```

Next: keep the existing native GLES SM64 recipe as the reference, then build
the opt-in real-game backend around this adapter. Implement viewport,
scissor, depth, sampler and framebuffer state alongside the missing shader
features. Capture game-specific incompatibilities in the recipe instead
of cloning the renderer. Only qualify a second port once it consumes
the same backend and has passed a real workload.
