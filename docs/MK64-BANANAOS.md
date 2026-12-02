# Mario Kart 64 native ARM64 candidate

The port follows the pinned Miyoo64 source recipe (not ARM32 binary
translation). Use the release-derived BananaOS SDK matching the target
firmware. Keep the existing SM64 and OoT installations and game saves
untouched.

## Rendering and input

- Keep the original Kart interpreter and software rasterizer as the
  correctness reference. Reuse the SM64 SDL2 controller owner, EGL/GLES
  presentation, 4:3 fitting and companion-panel recovery. GPU presentation
  is not GPU replacement of the game's rasterizer.
- The 320×240 companion surface follows the
  [3DS port's MK7 layout](https://github.com/siahisaforker/mario-kart-64-3ds-wiiu):
  live ranked racers on the left, course outline and racer markers on the
  right, lap and time above. It reads the current game's bounded native map
  texture and marker origin, including mirror mode. Time Trial ghosts and
  Battle have different HUD policies. No second 3D render or framebuffer
  readback is required. Where the companion path is unavailable, keep the
  original map on the upper surface.
- The dark red OoT-style overlay shares the menu skin used by the SM64
  port. F+START opens it; L/R picks tabs, pad moves the selection, A acts,
  B or START closes. Escape works at a keyboard. In gameplay A accelerates,
  B brakes, L uses the item, R drifts, and left stick or D-pad steers.
- Original simulation cadence and native saves remain. No 60 Hz,
  fast-forward, extra touch controls or ARM64 raw-memory save-state
  compatibility is claimed. Native save data is private and separate.

## Private build workflow

1. Prepare from the revision pinned by `ports/miyoo64/mk64/port.json`:
   `python3 tools/miyoo64-port.py prepare mk64 /path/to/miyoo64 /path/to/private-work`.
2. Restore the pinned HarbourMasters Torch submodule
   `c9c21627b3a43969e4ecac2bbbe0dbc05a9f75d7` into the prepared
   `mario-kart-64/base-psp/tools/torch` directory. Build the **host**
   tool there with `make type=release -j2`; on low-memory machines use
   `-j1`. Do not build the host extractors for the handheld.
3. Place your Mario Kart 64 USA big-endian ROM at
   `mario-kart-64/base-psp/baserom.us.z64` in the private work directory.
   `tools/mk64-private.py PRIVATE_WORK BANANA_SDK PRIVATE_STAGE` checks
   that revision, extracts assets, cross-links the two asset variants,
   derives the 64-bit relocation recipe and stages the private entry.
4. First on-device run: copy the launcher and folder side by side into
   Ports without overwriting an entry. Provide your local USA ROM as
   `rom.z64` next to the executable. The first boot reconstructs
   `data/assets.bin`. Keep all ROMs, generated game data, caches, saves
   and private packages off GitHub.
5. Hardware acceptance: boot to title, start a solo race, compare upper
   image to the reference, check live lower map/ranks, steering and sound.
   Finish the race and return cleanly to Ports. CI and desktop compositing
   are not physical-screen or performance evidence.

## First-race evidence and private test package

The LP64 bring-up keeps original 32-bit on-disc audio fields separate from
native pointers. It decodes audio sequence tables and sound banks into native
structs, uses native pointer-sized animation commands in four courses, and
reads texture descriptors with the **same** struct definition used to compile
the course tables. Save-state restoration remains disabled in the overlay.

The exact ELF was exercised through the menus and into Luigi Raceway in QEMU
with the BananaOS ARM64 libraries. An isolated cache generated from the
matching private link was used, not a ROM extraction on the target. The
companion panel rendered 8 karts and live race time in that run; both panel
destinations and row orientation were also tested separately under host Mesa.
This does not benchmark the RG DS Plus or verify its physical panels/audio.

A private test bundle can include `mk64-arm64-exp/data/assets.bin`, a cache
locally generated from the owner's ROM. It is matched to one executable;
keep it private, never commit or publish it, and preserve both files together.
A cache-free first-start bundle still needs the complete derivation and
target verification of the ROM-to-assets recipes.

The test build uses the shared monotonic deadline clock from SM64 to cap
the game loop at the original 30 Hz. The old SDL2 desktop presenter did
not pace the loop. Pausing the port menu resets the clock so it does not
attempt to catch up after resuming. `MK64_NOPACE=1` is for headless tests.

### Issue #6 diagnostic rebuild

The first hardware test reached Luigi Raceway, then faulted after several
texture-arena resets. Those earlier resets completed and the last line alone
does not identify the crash site. The rebuild clears software texture bindings
and invalidates cached triangle state whenever the arena is recycled. This
prevents stale render state across recycle, not a confirmed fix for the report.

Fatal signals emit one `MK64-FAULT` line to stderr (captured in `data/run.log`)
without stdio, GL or cleanup calls inside the handler. It records PC/LR/SP,
address, signal, frame, course, game state, phase and the last arena-reset
frame. Phase numbers: 0 unclassified thread, 1 boot, 2 game, 3 graphics
events, 4 display list, 5 texture upload, 6 compositing, 7 swap, 8 audio,
9 state check, 10 arena reset. If the track disappears without a crash,
note whether the karts, HUD, and companion map stay on screen.
