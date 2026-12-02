# SM64 RG DS Plus enhancement track

Reference: the source recipe in this branch descends from e407db5, with the
original 30 FPS hardware baseline and the earlier 60-swap/s experiment in
[issue #4](https://github.com/Luiz-Wendland/rgds64/issues/4). The menu branch
is not hardware-certified. Keep original installation, config and saves intact.

## Candidate graphics implementation

The Graphics page exposes fixed 320x240, 640x480, 800x600, 960x720 and
1024x768 render targets. Resolution changes take effect on the next launch,
not while the paused image is resident. Failed larger FBO allocation falls
back to 320x240 and logs both the failure and actual target. No adaptive
resolution or N64 texture-filter override is claimed. Output nearest/linear
and integer scaling apply to presentation only. Integer scaling uses the
largest whole-number multiple of the internal target that fits the panel,
or aspect fit when downscaling. The existing 4:3 game HUD remains in the
game render target; independent HUD rendering is future work.

The RGDSM3 configuration reads existing RGDSM1/RGDSM2 settings and writes the
selected mode atomically. The normal and smooth FPS override contract is
unchanged. Graphics defaults preserve the prior output. No ROM or derived
data is added to the branch.

## Validation gate (not a result)

1. ROM-free: compile and run the shared menu/viewport tests on x86_64 and
   AArch64; apply all patches against the exact donor; compile the full
   available source sweep; link the SDL/GLES platform probe against the
   release SDK. Run the host SDL smoke in both panel modes with software
   Mesa and dummy audio; exercise settings and resolution changes.
2. Private build: hash the user's USA input using the recipe; full AArch64
   build and loader/dependency audit; no public binary, ROM, assets, save,
   capture or private CI artifact. Stage to a separate Ports entry.
3. Actual device: title, hub and stage gameplay, normal save/reload, speaker
   and headphones, pause/resume, lid/suspend, button and analog mappings.
   Verify actual panel presentation; compare 30 and 60 without double
   simulation or audio ticks. At every resolution compare the same scenes:
   title, castle grounds, Bob-omb Battlefield, water, particles, boss,
   moving platforms and transitions. Record unique frames, p95/p99/max
   intervals, GPU work where measured, swap wait, RSS, and actual resolution.
4. Do not label the candidate playable or claim stable 60 until this evidence
   exists. Do not make adaptive quality decisions using swap wait as GPU work.

## Remaining work and prerequisites

- Adaptive resolution: separate GPU work from blocking present; hysteresis,
  cooldown, no changes during transitions; compare fixed presets first.
- Texture three-point filter, HUD separation, AA and optional
  texture fixes: reference captures and isolated shader switches.
- Input: second stick currently maps to C-buttons, not free camera. Evaluate
  Puppycam/sm64ex, remapping/deadzones, rumble, preserve original controls.
- Audio: real speaker/headphone recovery; music/effects volume in game mixer.
- Companion panel: game-owned immutable progress view, stars/coins/mission,
  touch after input ownership is proven; map requires a real game adapter.
- QoL and cheats: individual opt-in patches, original default behavior,
  reproducible comparison, no save corruption. Include PT-BR after text
  encoding and permission audit.
- Save and resume: retain native EEPROM; versioned explicit snapshots and
  atomic writes, reject incompatible or corrupt data before changing live
  state. No raw ARM32 memory dump. Test suspend separately.
- First boot: audit Miyoo64 assets.bin versus PC embedded assets, implement
  verified local extraction, versioned cache and transactional update only
  after redistribution/licensing review.
- Keep GLES baseline; compare with RGDS64 only after evidence of a bottleneck.

References: [OOT Miyoo](https://github.com/cacuracaptors/oot-miyoomini),
[Miyoo64](https://github.com/mr-finster/miyoo64),
[sm64ex](https://github.com/sm64pc/sm64ex), and
[sm64-port](https://github.com/sm64-port/sm64-port).

## Retro presentation candidate

Off (ordinary blit), scanlines, CRT RGB aperture mask and LCD grid, with
three strengths. Single GLES3 triangle, one texture sample, analytic
240-line/320-column mask, no bloom, extra target, CPU readback or imported
shader code. The filter runs before the menu and restores affected GLES
state. Output nearest/linear is separate from game texture sampling.
Compilation/link failure uses the ordinary blit. Default off.

Conceptual reference: [zfast-crt by Greg Hogan](https://github.com/libretro/glsl-shaders/blob/master/crt/shaders/zfast_crt.glsl),
GPL-2.0-or-later; no copied GLSL. No claim of identical output or hardware
performance. Compare the same scenes at 30/60 FPS, with off/on, p95/p99,
GPU timing where available, and physical panel video. Prefer 960x720
integer fit for a 320x240 reference image.
