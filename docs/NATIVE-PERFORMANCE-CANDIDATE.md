# Native performance consolidation — hardware candidate

This milestone freezes feature scope for device validation. It includes
the native SM64 recipe and improvements in the reusable RGDS64 GLES
renderer; SM64 still uses its own Fast3D interpreter/GLES backend, not
a replacement RGDS64 interpreter. It is not a release or a claim of
full-game certification.

## Prior art and decisions

- [vitaGL](https://github.com/Rinnegatamante/vitaGL): cached vertex layouts,
  scratch/circular VBOs and shader caches. Adopt layout reuse and the already
  implemented opt-in append stream. Do not import Vita-specific speedhacks.
- [SM64 Vita](https://github.com/Rinnegatamante/sm64-vita) and
  [Ghostship Vita](https://github.com/Rinnegatamante/Ghostship): native GLES
  port and Fast3D/interpolation/renderer-thread work. Do not port a second
  renderer thread without a measured bottleneck and immutable draw packets.
- [SM64 PSP](https://github.com/JustKidding23/SM64-PSP/blob/master/PSP_BUILD.md):
  texture cache, compact formats, guard bands and vblank pacing. This is
  another architecture with different pixel conversion and VRAM constraints.
  Keep exact RGBA conversion and existing clipping; avoid accuracy tradeoffs.
- [SM64 3DS](https://github.com/Wyatt-James/sm64-3ds-port): hardware vertex
  processing is an architectural reference, not a drop-in shader for Mali.
- [Shipwright-NX](https://github.com/MintCarasique/Shipwright-NX): native
  deko3d and shader caching. Keep the release-derived BananaOS GLES driver;
  do not introduce another graphics API or an unversioned shader binary cache.
- [Arm tiled rendering](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/mali-performance-2-how-to-correctly-handle-framebuffers):
  full clears before rendering and invalidate transient attachments. SM64
  can discard its game depth after a pose; OOT live depth cannot be
  discarded on that assumption.

These are independent implementations inspired by documented techniques.
No donor-specific Vita/PSP/3DS source or proprietary asset was imported.

## Consolidated default

| Component | Policy |
|---|---|
| Compiler | Existing O2/Cortex-A55; O3 and O2+LTO are isolated alternatives |
| SM64 draw | Original buffer upload remains default; per-shader VAOs cached |
| Texture cache | Bounded slot replacement, protected active tile, complete geometry/palette key |
| Depth | SM64 transient attachment discarded after drawing; color retained |
| Pacing | Fractional clock, bounded lateness, no busy spin |
| Panels | Shared compositor, cached companion, full redraw on each swap |
| HUD | Dirty row-band uploads; detailed log only when explicitly enabled |
| RGDS64 renderer | Shared compiled vertex stage; direct submission of complete batches |
| Fidelity | Original gameplay, 320x240 internal game image, 30 Hz simulation, optional 60 Hz interpolation |

The comparison build at c0251d23069ad394bd06b0a65fd67b6816485519
passed the private O2, O3 and O2+LTO full-game ARM64 compile, ABI, and
package verification matrix ([run](https://github.com/Luiz-Wendland/sm64-private-input/actions/runs/46858030795)).
That result predates the final layout/depth changes; use the final revision's
own CI and build receipt. The shared renderer changes are not device-certified.

## Build and install privately

Use the pinned donor and release-derived SDK from the normal recipe.
The source is public; do not distribute a ROM-derived executable, assets
or saves. Build in a fresh private work directory outside both checkouts.
For example, with the RGDS64 checkout at the selected candidate commit,
the pinned donor at "$DONOR", the SDK at "$SDK" and a local matching ROM
at "$ROM":

```sh
python3 tools/miyoo64-port.py prepare sm64 "$DONOR" "$WORK"
sh "$WORK/super-mario-64/tools/decomp_data.sh"
python3 tools/miyoo64-port.py preflight sm64 "$WORK" --sdk "$SDK"
python3 tools/miyoo64-romfree.py sm64 "$WORK" "$SDK" "$WORK/romfree.json"
install -m 600 "$ROM" "$WORK/super-mario-64/port/baserom.us.z64"
python3 tools/miyoo64-port.py build sm64 "$WORK" "$SDK" --jobs 4
python3 tools/miyoo64-port.py stage sm64 "$WORK" "$PACKAGE"
python3 tools/miyoo64-port.py verify sm64 "$PACKAGE" --sdk "$SDK" --work "$WORK"
```

Back up existing saves/configuration. Install in an isolated Ports entry
using the existing launcher; do not replace the known-good executable
until the device check passes. Copy only the verified private package.
Test with normal defaults before enabling experimental options.

## Hardware gates

1. Start through BananaOS Ports. Check sound, controller mapping, both
   panels and the red pause menu. Test F+START, resume, save, exit and relaunch.
2. Run identical scenes in 30 and 60 presentation modes, including the
   courtyard, a crowded course, water, transparency and palette-heavy text.
   Inspect the actual panels for lines, missing triangles, stale textures and
   incorrect colors. Verify audio and simulation speed.
3. Benchmark against 034f98a in matched runs using RGDS_PERF=1 and
   [PORT-PERF-AB.md](PORT-PERF-AB.md). Check p95/max swap intervals, CPU,
   batches, triangles, vertex bytes, texture events and tick rate.
4. Isolate one experiment at a time: RGDS_SM64_VERTEX_STREAM=1,
   RGDS_SM64_KEEP_DEPTH=1 (control for default depth discard),
   RGDS_SM64_SKIP_COVERED_CLEAR=1, then O3 or O2+LTO builds. Do not enable
   everything together. Compare equal route, HUD, filtering and power settings.
5. For shared RGDS64, repeat the private OOT capture corpus and live
   runtime checks separately. No blanket depth discard or assumption that
   the SM64 gameplay result validates Zelda.

Stop on a visual or stability regression; retain the baseline, logs,
commit and package receipt. Do not label this stable or merge overlapping
Zelda development solely because a compile/test run is green.

## Out of scope

No save states, first-boot asset extraction, gameplay enhancements, new
menu features, wholesale renderer rewrite, overclock, or fast-math.
Those remain separate from this consolidation. Physical panel timing,
audio audibility, full-game correctness and performance improvement
must be measured on the RG DS Plus.
