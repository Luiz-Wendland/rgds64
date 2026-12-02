# Miyoo64 extras audit for RG DS Plus

Scope: all 15 game directories at Miyoo64 commit
[`68202e0`][root] (also the upstream `main` head at the check).
This is an inventory of donor behavior, not a claim that its features work on
BananaOS. The original donor targets ARM32, Miyoo SDL 1.2 and its own
presentation and power paths. The RG DS Plus port keeps the AArch64
SDL2/GLES path and selects shared behavior above the device code.

## Common shell: what to bring over

| Donor feature | Source | RG DS Plus treatment |
| --- | --- | --- |
| Pause overlay in all fifteen titles: resume, nine manual slots, load, controls, exit and contextual confirmation | [Project controls][controls], [SM64 overlay][sm64menu] | Share navigation, confirmation, draw/layout and a capability list. Pin the menu to the lower panel on a verified stacked drawable; keep a single-screen fallback. Present a frozen game frame on the existing graphics context, never open a second DRM owner. Pause at a real update boundary; the trigger, confirm and cancel must not leak into gameplay. |
| Per-title control hints and remappable buttons | [Canonical remap][remap] | Share a logical action map and persistent per-game settings, including swap/reset UX. Build it on SDL2 semantic events; do not reuse SDL 1.2 key symbols or donor button IDs. Reserve the menu chord, directions used to navigate, and a way to cancel/reset. Remap only what each port exposes. Preserve gestures, ordering, alternate buttons and stick axes. A read-only controls page is useful until rebinding is verified. |
| Options pages and per-game tables | [Options contract][options], [OOT rows][ootopts], [MM rows][mmopts] | Share labels, allowed values, defaults, live versus restart semantics, and an atomic per-title config. Keep options out of save-state data and avoid dormant renderer/debug switches. A host test should preserve unrelated config keys, reject invalid choices, and prove the previous settings survive a failed save. |
| Save and load, slot summary, boot resume, exit/sleep autosave | [SM64 snapshot contract][states], [Sleep and Wake][sleep], [Durable file helpers][durable] | Share the *UI* and file-transaction principles. Require an opt-in title backend that can quiesce, serialize a versioned format, validate before replacing live state, and recreate platform resources. Keep normal in-game saves separate. Never copy a donor linker image onto AArch64 or reuse Onion's power/evdev signals. Prefer ordinary checkpoint saves to a menu action that cannot reliably restore. |
| Image and HUD policy | [OOT CRT/settings][ootset], [MK64 device settings][mk64dev], [F-Zero switches][fzxdev] | Candidate shared controls: preserve aspect, select clear render/filter presets, optional FPS/frametime HUD, and later an opt-in postprocess or a proven adaptive quality ladder. Keep render viewport, UI scale and panel routing separate. Per-game flags for fades, backgrounds, gun reticles, border crop and HUD sampling remain in adapters. Donor CPU filters and their resolution ladders are references, not GLES code. |
| Clean audio transitions; diagnostics | [OOT declick][ootset], [1.4.8 audio notes][change] | Share how to mute, drain/re-prime or ramp at pause/resume and after a valid in-game restore. Keep native mixer/game timing separate from output rate; reuse SDL2 PCM on BananaOS, not the Miyoo mixer, device volume commands or its rate assumptions. Show completed presentation rate and valid timing, not inferred GPU utilization. |
| QA hooks, deterministic input replay, pictures | [Options test practices][options], [MM debug settings][mmset], [DKR virtual clock][dkrclock] | Reuse the method: semantic input scripts, scene markers and frame hashes, plus an optional ROM-free menu fixture. A software replay and pixel hash can check regressions, not the physical panel, the lid or audible playback. Debug clocks stay in test builds or explicit diagnostics, not user menus. |
| Private asset prep and donor delivery | [Build and ROM policy][root] | Keep title, revision and region explicit and reproducible; never distribute generated donor game data or private executables as an overlay dependency. Keep portability across title recipes, not across random ROM revisions, ARM ABIs or save-state layouts. |

Do not port the Mini CPU PLL/governor controls, MI_GFX hardware blit, SDL
1.2 modal input loop, panel rotation hacks, battery or power-button ownership,
or hard-coded input device numbers. BananaOS owns system brightness, volume,
power, suspend and screen routing. Use [the donor's hardware blit test][hwblit]
only as an example of measuring correctness before enabling a new graphics
path. Do not expose its environment keys in the RG DS menu.

## Fast-forward: what actually exists

- **No shared player-facing fast-forward control** was found in any of the
  fifteen menus or public control lists. Several donors can run test loops
  without wall-clock pacing. In SM64, [`SM64_NOPACE`][sm64pace] renders every
  iteration without waiting and `SM64_RENDER_EVERY` only draws every nth
  iteration for capture generation. Mario Kart has [a profiling switch][mk64pace];
  [Star Fox][sfpace] combines an unpaced render switch with a virtual-clock test;
  [Diddy Kong Racing][dkrclock] supplies a deterministic virtual field counter.
  These are useful patterns for an automated test, not controls with supported
  speed/audio behavior. Banjo, Pilotwings, GoldenEye and The New Tetris also
  contain unpaced scheduler harnesses.
- **Harvest Moon 64 is the closest donor speed control.** [`HM64_HZ`][hmtime]
  configures steps per second at startup (default 20, accepted 1–60); 40
  targets about twice as many steps per real second. The same loop derives
  audio batching from the configured step interval. This is not a live
  hotkey, proof that every subsystem speeds up together, or a safe generic
  port. `HM64_NOPACE` is separately documented as a QEMU test setting.
- **Smoother or earlier pictures are different.** SM64's RG DS 30/60
  interpolation does not advance simulation twice. Ocarina and Majora's Mask
  draw intermediate poses without speeding the game. Diddy's [elapsed-field
  mode][dkrdev] can present at rates above 30 without a game-time multiplier.
  GoldenEye's [uncapped/fractional pacing][gedev] avoids waiting for a
  quantized retrace or stepping motion unevenly; game time stays real time.
  F-Zero's [cadence modes][fzx] affect frame delivery. None is evidence of a
  shared 2× button. GoldenEye's Turbo Mode is a game cheat; Smash's
  fast-forward search matches animation-script advancement. Star Fox and Mario
  Kart's boost actions and Zelda's modern-control sprint are game mechanics.

If adding fast-forward later, model it as a separate per-title
`set_speed` capability, disabled unless the actual simulation and audio paths
are ready. Start with a bounded, reversible hold action, never persisted as
the launch speed. Verify a known in-game duration against the monotonic clock
at 1×/2×, keep presentation cadence separate, and define the audio policy
(mute, time stretch, or understood pitch shift). Get back to 1× on release,
focus loss, disconnect, menu entry and suspend; clear old audio and pacing debt.
Check timers, input, collision, cutscenes and save round-trips; reject the
feature where advancing update rate breaks these. Do not advertise the option
for an unsupported port.

## Fifteen-game inventory

Every row also has the shared controls/pause/save-state shell in the donor.
The points below are special behavior to consider when an individual title
already boots natively with correct real-time audio.

| Game | Additional donor behavior | What could be shared, and what stays local |
| --- | --- | --- |
| [Super Mario 64][sm64] | Familiar slot menu, digital-stick movement and C-camera shortcuts; SM64 software scaling/blit tests. | First RG DS shell adapter. Preserve the existing SDL2 sticks, EEPROM save and 30/60 presentation; no Miyoo CPU renderer or memory snapshot import. Native controls remain the source of truth. |
| [Mario Kart 64][mk64dev] | Race HUD toggle, distinct 3D/HUD shape options, ghost/course save concerns; optional CPU renderer tuning and unpaced profiler. | Share control/quality menu scaffolding and cadence tests. Race HUD, ghosts, multiplayer layouts and the asset loader need title-specific validation. |
| [Diddy Kong Racing][dkrdev] | 30 hold vs elapsed-field draw mode, kart/hovercraft/plane control context, non-player pacing test. | Reuse named rate choices, clocks in tests, and binding labels; keep the simulation tied to its own field logic and preserve plane and camera controls. |
| [Ocarina of Time][ootset] | Options categories; modern controls; adjustable fine-aim curve and HUD smoothing; crop mode for prerendered rooms, water quality, audio fades, optional CRT overlay; 20/30 interpolation. | Closest reference for config and options UX. HUD filter and compositor CRT effect can become optional shared capabilities; do not move Zelda's blend algorithm, room projection, or modern movement to other games. |
| [Majora's Mask][mmset] | Related options, modern controls for eligible forms, fine aim, message/HUD filters, independent debug entrance/time/day, 20/30 interpolation off by default. | Reuse UI, settings, and the timing test strategy. Keep forms, world clock, context actions and interpolation points game-specific. Test transformations and race/cutscene transitions. |
| [GoldenEye 007][gedev] | Aim mode, strafe/lean context, real-time fractional motion, capped/uncapped presentation, resolution percentage beneath full-size HUD and many renderer fixes. | Good reference for separating 3D quality from overlay quality and for scene-based benchmarking; keep the Rare scheduler, mission timing and aiming context local. |
| [Perfect Dark][pd] | Aim and weapon wheel, original control styles, optional unlocked missions, configurable speaker gain/bass cut and separate PAL language support. | Reuse per-title options and audio capability UI; leave unlocks in the title, device gain/system volume to BananaOS, and only offer software gain/filter where measured. |
| [F-Zero X][fzx] | Multiple presentation cadence choices, original-border option, steering/lean/double-tap and C-button chord. | Useful cadence preset/telemetry comparison, not speed-up. Original camera/input and race timing stay local; test dense starting grids before tuning. |
| [Star Fox 64][sf] | Steering ramp, camera/comms shortcuts, crisp reticle, optional reduced smart-bomb effect, internal pacing/adaptive quality diagnostics. | Reuse an explicit image quality setting and aim-curve interface; do not silently reduce effects or replace analogue steering. Validate visual fidelity and sound on mission transitions. |
| [Paper Mario][pm] | Optional crop/fill, resume picture; PAL-only [Language and Reset rows][pmmenu] with a title-provided reset. | Good reason for capability-gated menu rows and optional reset confirmation. Preserve the edition and its languages; reset must be routed through a safe title callback, not generic process restart or save deletion. |
| [Super Smash Bros.][ssb] | Half-stick modifier, alternative C-down binding, shared-shell remapping, original save import, scaling options. | Reuse optional modifiers and collision-aware remap UX. Keep N64 save import as a separate title feature; test short hops, tilts, shield-grabs and multiple controllers before rebinding. |
| [Harvest Moon 64][hm] | 20 Hz default, adjustable startup update rate; farm/time behavior, watchdog and ordinary SRAM; rucksack/camera shortcuts. | First plausible 2× *research* candidate once native. Test passage of days, diary/load, audio, and normal movement before live switching. Watchdog diagnostics are not menu Pause/Exit. |
| [Banjo-Kazooie][bk] | Port variants for dithering, fill, rate, suspend, game input, and an unpaced scheduler harness. | Share quality and sleep policy only when supported. Keep camera/control mappings and shoulder context local; verify checkpoints, overlay transitions and world entry. |
| [Pilotwings 64][pw] | Half-tilt flight modifier, per-axis flight/camera controls, native in-game tasks and unpaced test scheduler. | Reuse a logical alternate modifier/preset if needed; favour real analogue range on the RG DS. Flight timing, photos and camera actions stay local. |
| [The New Tetris][tnt] | Modern hold-piece convenience on shoulder buttons; multiple physical aliases for rotate and title input; virtual-clock test paths. | Reuse support for multiple bindings per action, but preserve Title/Start and per-mode hold semantics. Test timer, auto-repeat, gameover and pause/cancel transitions. |

## Order and verification

1. **SM64:** make pause/resume and controls/confirmed exit reliable, then
   persist 30/60 presentation and a disabled-by-default diagnostics HUD. A/B the
   exact original 60 build with the menu closed and report frame-time
   distribution, not only the mean. Test audio restart and saves. Stage as a
   separate BananaOS Ports entry so the known build stays available.
2. **Second compatible title:** map only the shell and its own control hints;
   retain the normal save backend. A successful compile does not prove input
   consumption, lower-panel ordering, audio pause or clean exit on the device.
   Confirm at least a title, representative gameplay and a matching normal
   save round-trip before adding quality experiments or rebinding. Reuse the
   already-working RG DS platform first, not the Miyoo memory/renderer path.
3. **Optional features:** enable controls/remap, per-port restart options,
   effects/filters, save states, suspend, and fast-forward only once the needed
   adapters are present. Test disconnect, lid/suspend, overlays during a save,
   cold/warm and corrupt/incompatible saves, storage write failure, mode
   transitions, replay determinism, and no leakage of F or START into the game.

[root]: https://github.com/mr-finster/miyoo64/tree/68202e05001b6acb6ba7a9ca5b88d3e769955161
[controls]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/README.md#controls
[sm64menu]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64/port/kit/platform/miyoo_menu.c
[remap]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/kit-remap/miyoo_remap.h
[options]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/docs/OPTIONS.md
[ootopts]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/ocarina-of-time/port/src/port/hh/hh_options.c
[mmopts]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/majoras-mask/hh/src/hh_options.c
[states]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64/port/kit/platform/savestate.h
[sleep]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/docs/SLEEP-AND-WAKE.md
[durable]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/kit-sleepsave/miyoo_sleepsave.h
[ootset]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/ocarina-of-time/SETTINGS.md
[mk64dev]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/mario-kart-64/README_MIYOO.md
[fzxdev]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/f-zero-x/README_MIYOO.md
[change]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/CHANGELOG.md
[mmset]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/majoras-mask/SETTINGS.md
[dkrclock]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/diddy-kong-racing/port/ultra/ultra_port.c#L74-L98
[hwblit]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/kit-hwblit/hwblit_test.c
[sm64pace]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64/port/src/hh/gfx_sdl12.c#L473-L487
[mk64pace]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/mario-kart-64/base-psp/src/port/sdl/gfx_sdl12.c#L515-L523
[sfpace]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/star-fox-64/port/src/port/sdl/gfx_sdl12.c#L552-L558
[hmtime]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/harvest-moon-64/hh/src/hh_host.c#L409-L458
[dkrdev]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/diddy-kong-racing/README_MIYOO.md
[gedev]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/goldeneye-007/README_MIYOO.md
[fzx]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/f-zero-x/README.md#settings
[sm64]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-mario-64/README_MIYOO.md
[pd]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/perfect-dark/README.md
[sf]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/star-fox-64/README_MIYOO.md
[pm]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/paper-mario/README_MIYOO.md
[pmmenu]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/paper-mario/kit/platform/miyoo_menu.c#L44-L64
[ssb]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/super-smash-bros/README_MIYOO.md
[hm]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/harvest-moon-64/README_MIYOO.md
[bk]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/banjo-kazooie/README_MIYOO.md
[pw]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/pilotwings-64/README.md
[tnt]: https://github.com/mr-finster/miyoo64/blob/68202e05001b6acb6ba7a9ca5b88d3e769955161/the-new-tetris/README.md
