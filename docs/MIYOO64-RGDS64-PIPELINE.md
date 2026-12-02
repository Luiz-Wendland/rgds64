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

## Common handheld profile: SM64, MK64, F-Zero X, Star Fox 64

The PC Fast3D route above and the handheld packed route are distinct adapters
into the same RGDS64 core. Do not feed the handheld batch to the PC float
decoder. The first four pinned handheld donors share a byte-identical
`GfxRenderingAPI` header, 28-byte packed triangle-vertex declarations,
byte-count submission and two converted upload formats (5551 and 8888).
The ARM64 compile-only profile checks those declarations directly against
the pinned donor and lists software/PSP calls outside the common interface.
It does not compile or run any full game.

```sh
python3 tools/miyoo64-family.py /path/to/miyoo64 /path/to/aarch64-linux-gcc
```

| Port | Shared | Still per game |
| --- | --- | --- |
| SM64 | Packed draw and texture boundaries, shared SDK | Keep the PC GLES baseline; connect an opt-in renderer and compare actual frames |
| MK64 | Same packed boundary and texture slots | Direct 2D/HUD, fog and texture math; private extraction; solo race before split screen |
| F-Zero X | Same packed boundary and timing/presentation target | Runtime ROM and direct framebuffer/texture-blend behavior; preserve race logic |
| Star Fox 64 | Same packed boundary and normalized sampler API | Local runtime image, HUD/reticle paths, texture blend and warp effects |

The shared frame code clips signed scissors safely, including animated/offscreen
rectangles. Normalized texture slots keep their sampler policy across resize;
existing raw N64 tile sampling is unchanged. The common ROM-free GPU fixture
checked packed draws, cut-off pixels and preserved repeat after a texture
resize using software Mesa. Its AArch64 executable linked with BananaOS
libraries, but has not run on the handheld.

## MK64 native code gate (ROM-free)

The pinned Mario Kart 64 donor now has a compile-only `PLAT=bananaos` recipe.
It uses the actual handheld makefile's game code and software-renderer flags,
targets AArch64 Cortex-A55, uses the donor SDL2 window path, and does not
select the Mini's SDL1, worker, clock or GPIO platform code. The patch aligns
the PI/DMA declarations with the port shim, keeps the minimap texture pointer
at native width, and leaves the ARMv7-only scalar `usat` path on ARM32.

```sh
python3 tools/miyoo64-port.py prepare mk64 /path/to/miyoo64 /tmp/mk64-private
python3 tools/miyoo64-romfree.py mk64 /tmp/mk64-private /path/to/banana-sdk /tmp/mk64-romfree.json
```

The sweep generated the 20 course link-only address headers from source, then
compiled 137 of 177 listed C units with the release-derived BananaOS SDK.
The other 40 stopped at missing generated asset includes; no unrelated
compile errors were detected in the ROM-free sweep. It includes the CPU
Fast3D frontend, software rasterizer, SDL2 video and audio. The platform
probe linked the real Kart window source to BananaOS SDL2 as ELF64 AArch64
with no RPATH/RUNPATH. Stubbed game callbacks keep this link probe private
and ROM-free. The probe was not executed; no complete game was linked.

### ARM64 asset wire format (verified with synthetic inputs)

The Kart recipe now supports AArch64 ELF64 `R_AARCH64_ABS64` and uses a v2
cache and recipe format. The extractor distinguishes region-relative targets
from fixed-link absolute addresses, masks all eight bytes of pointer slots
for CRC, and restores eight bytes at runtime. ELF32 writers still emit v1;
an i386 fixture produced byte-identical v1 assets compared to the donor.
The new ARM64 runtime does not accept v1 files.

```sh
sh ports/miyoo64/mk64/tests/asset-wire.sh \
  /tmp/mk64-private/mario-kart-64/base-psp /path/to/aarch64-linux-gcc
```

The test cross-links actual AArch64 ELF sections above 4 GiB, runs the
asset writer, recipe derivation and recipe emitter, then exercises the real
runtime parser and cache writer/loader on the host using the LP64 format.
It verifies both pointer modes, rejects an unsupported relocation type and
an ELF without retained relocations, and rejects truncation, overlap and a
cache with only the high bits of its region address altered. It does not
run ARM code or use real game assets.

The compile gate still refuses the regular `all` target. Next is private
verification of actual AArch64 assets and remaining packed display lists,
a review of 32-bit fields that still hold host addresses, and a complete
CPU-rendered game link. The synthetic round trip does not show that all
of Kart's ROM-derived data rebuilds at native width.

For RGDS64 integration, keep the SDL2 CPU path as the comparison baseline.
Exercise a single race viewport with HUD/2D, fog, texadd/texlerp and edge
rules explicitly mapped before enabling GPU playback; multi-viewport split
screen remains a separate gate. Keep F-Zero's framebuffer access and Star
Fox's HUD paths explicit rather than treating identical function tables as
proof of renderer compatibility.
