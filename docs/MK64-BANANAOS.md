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
  [EstebanPdN's MK64 3DS port](https://github.com/EstebanPdN/mario-kart-64-3ds/tree/0e66d71b03e93c9605c98be56680a5362e9a0b90):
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

### Stability gate

- A scripted Grand Prix run reproduced a NULL display-list call in the renderer
  at iteration 1914 on the issue #6 build. The renderer now skips a NULL call
  and stops a list whose tail branch has no target; the diagnostic logs its
  original address. This does not establish the cause of the hardware crash
  or of missing geometry. Do not treat a skipped list as visual correctness.
- Standard SDL keyboard events test F+START, audio pause/resume callbacks, no
  stuck Start/Back, two-confirmation exit, and persistence of the graphics
  toggle after restarting the menu harness. Host Mesa exercises 640×480
  single-panel and 1024×1536 stacked presentation. This does not establish
  audio quality, physical input, or suspend behavior.
- The private cache build rejects a missing, damaged or mismatched cache with
  a user-facing error instead of scanning the card for a ROM when no asset
  recipe exists. The log records the actual mismatch. Keep EEPROM and user
  config; update only the executable/cache pair and this launcher's script.
- To A/B on the device: create the empty marker
  `mk64-arm64-exp/data/test-single-panel` while closed to request only the
  top panel on next start. Remove the marker to return to automatic
  dual-panel mode. Check the startup marker and drawable line in the log.
- Physical acceptance: finish three races (Luigi Raceway, a restart, and
  another track); compare the in-game timer with wall time and mute, then
  test F+START, held-key release, headset, suspend/wake, and returning to
  Ports. Log whether the whole top panel, just the track, or the lower
  map changes. Reopen for records and configuration.
- This SDL shim reports only one connected controller. Battle, split-screen
  and physical multiplayer were not accepted or unlocked by this work.

### ARM64 track geometry

The device log for D8CFD6E9 reached frame 1828 and exited cleanly but still
reported NULL display-list calls. The shared track-section renderer fetched
four-byte slots from native eight-byte pointer tables. Odd slots could read
the zero upper word of the previous entry; other slots selected the wrong
geometry. On BananaOS, resolve the table without truncating its base and read
each native pointer at its full stride. The NULL guard remains defensive.
ARM32/N64 keep their existing path.

### Performance baseline: behavior-preserving cleanup

Build 5422B75E was the first device test reported without graphical glitches.
Its steady samples averaged 11.5 ms per iteration (15.8/14.4 ms maxima);
seven initial underruns did not recur in the two later windows. These are
from Issue #6, not a measurement of physical panel flips. Do not treat the
existing `pres` timing as the full GLES presentation path.

The renderer still uses the same course data, present cadence, input,
EEPROM and software rasterizer. The GLES uploader packs RGBA into one word
per texel with the same output. The lower panel reuses the snapshot already
taken by the top HUD in the same tick, and normal play does not reread
diagnostic environment variables every frame. Removed nonfunctional Save
State/Load State placeholders; native saves are unchanged.

To measure on a real RG DS Plus, create an empty
`mk64-arm64-exp/data/profile-video` marker while the game is closed. The
launcher enables `VIDEO 300 presents` samples in `run.log`, with separate
CPU-side wall times for the lower HUD, texture upload, composition, and the
SDL swap call (not GPU execution time or physical flips). Remove the marker
when done. Compare the same section of Luigi Raceway at 30 Hz; do not compare
QEMU timings with the device. Faster cold loads and startup audio remain
separate from steady-state frame cost.

## Experimental native-art HUD and stability branch

Design reference and credit: [EstebanPdN / Mario Kart 64 3DS](https://github.com/EstebanPdN/mario-kart-64-3ds/tree/0e66d71b03e93c9605c98be56680a5362e9a0b90).
The RGDS implementation rearranges stock CI8/TLUT, RGBA16 and I4 artwork
already resident in the private ROM-derived asset region. No 3DS source
files, ROMs, generated assets, screenshots, saves or replacement texture
packs are imported. The lower background, rank animation, position tint,
transitions and menu are independently implemented approximations, not
pixel-perfect parity with the 3DS project.

Graphics > HUD layout offers Dashboard (previous default), Clean, MK7,
MKDS, MKDS 2 and Classic. Existing two-field display settings are
accepted; the third field persists the layout. The optional
`data/test-native-hud` marker selects the MK7 preview when the saved
settings have no layout. Classic keeps the upper native HUD; Clean
moves supported item, place, timer, lap and standings widgets down.
MK7 moves place to the upper-right, MKDS moves lap to the upper-right,
MKDS 2 retains the stock item/place locations with lower lap and timer.
Finish screens, cutscenes, mandatory notices and unsupported/missing
data keep native HUD elements; Battle falls back to the older dashboard.
Touch on the lower SDL window selects tabs/rows in the shared port
overlay; exit still requires two presses. This is not the 3DS game's
complete touch-driven track browser or options interface.

### BananaOS compatibility and performance

Verified upstream source revision:
[BananaLinux 5412309](https://github.com/JorreFog/BananaLinux/tree/54123092f4cb8195d01b82ad12c880d35de059d0),
target SDK 0.5.3.6. Relevant upstream:
[architecture](https://github.com/JorreFog/BananaLinux/blob/54123092f4cb8195d01b82ad12c880d35de059d0/docs/ARCHITECTURE.md),
[SDL stacked panels and touch](https://github.com/JorreFog/BananaLinux/blob/54123092f4cb8195d01b82ad12c880d35de059d0/buildroot/patches/sdl2/0001-banana-panels.patch),
[GBM scanout](https://github.com/JorreFog/BananaLinux/blob/54123092f4cb8195d01b82ad12c880d35de059d0/buildroot/patches/sdl2/0002-banana-zero-copy-panels.patch).

- Request offscreen + SDL_BANANA_PANELS=stack. SDL_BANANA_READBACK is
  removed from the launch environment because *presence*, even "0",
  selects the slow legacy readback path. The firmware's GBM path is
  zero-copy scanout; MK64 still uploads its CPU-rendered 320x240 image.
  The patch's historical ~125 -> ~15 ms comparison is not an MK64 test.
- `data/profile-video` also enables SDL_BANANA_TRACE. Record GBM device,
  surface, EGL/config success or read-back fallback and any flip errors.
  A successful SDL swap call does not prove physical vblank or both
  panels' scanout. Single-panel diagnostic requests KMSDRM with the
  firmware's top connector, not an invisible bare offscreen window;
  it still requires a real device test.
- Respect the firmware's default ALSA routing (including headphones and
  speaker EQ), request S16 stereo 48 kHz and use the obtained compatible
  rate. Do not change the 26.8 kHz game session clock. The larger ring is
  capacity, not a request to fill 341 ms of latency. Release/acquire
  publication of FIFO cursors and widened resampling arithmetic avoid
  ARM64 ordering and signed-overflow hazards; actual startup underruns
  and pause/resume audio are still unverified.
- Ports already use the OS performance profile. Do not force governors,
  GPU clocks, backlight brightness, RT priorities or overclock. Preserve
  Cortex-A55 -O2 and the 30 Hz pacing. Original-art decoding is skipped
  in Dashboard mode; fixed portraits and header sprites are cached.
- A drawable resize or failed lower upload must not permanently disable
  stacked mode. If the lower menu cannot be submitted, draw it on top.
  Native HUD suppression resumes only after a successful lower submission;
  a lost presentation may still leave one frame without moved widgets.

### Acceptance matrix (physical RG DS Plus)

Every row below remains pending for this branch. The synthetic donor test
covers the actual dimensions/byte capacities of the 16 courses and four
arenas, including rejection of truncated I4 input. It does not load
their geometry. Test the exact same executable/cache pair with a private
save backup; use Grand Prix, then Time Trial and Mirror where unlocked.

| Cup | Course | Additional check | Physical |
| --- | --- | --- | --- |
| Mushroom | Luigi Raceway | Reference image and clean race | Pending |
| Mushroom | Moo Moo Farm | Animals, terrain, crowded start | Pending |
| Mushroom | Koopa Troopa Beach | Water, tunnel, route | Pending |
| Mushroom | Kalimari Desert | Train, finish-line offset | Pending |
| Flower | Toad's Turnpike | Traffic, 128x64 map | Pending |
| Flower | Frappe Snowland | Snow/terrain | Pending |
| Flower | Choco Mountain | Finish-line offset | Pending |
| Flower | Mario Raceway | Finish-line offset | Pending |
| Star | Wario Stadium | Large track, marker registration | Pending |
| Star | Sherbet Land | Ice and penguins | Pending |
| Star | Royal Raceway | Ramp and water | Pending |
| Star | Bowser's Castle | Thwomps and castle geometry | Pending |
| Special | D.K.'s Jungle Parkway | River and bridge | Pending |
| Special | Yoshi Valley | Hidden standings and paths | Pending |
| Special | Banshee Boardwalk | Transparency and dark scene | Pending |
| Special | Rainbow Road | Palette changes, large map | Pending |

For each, finish a full solo race and return to menus, verify stock
graphics/audio, all moved HUD fields, item roulette, rank changes, mirror
registration, restart and EEPROM persistence. Separately test all five
layouts, touchscreen, two-confirm exit, layout persistence, single-panel
fallback, speaker/headphone routing, pause/resume and suspend/wake. Capture
per-run log and build ID; do not commit derived art, private cache or
save contents. No new playable release or GLES rasterizer migration is
claimed until the checks pass.
