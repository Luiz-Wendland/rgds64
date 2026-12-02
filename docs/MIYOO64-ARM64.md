# Miyoo64 to BananaOS AArch64

This is a source-porting path, not a converter for Miyoo binaries. The current
RGDS64 vertex adapter is a reusable starting point, not a complete replacement
for the handheld renderer. Neither donor game is accepted on this branch yet.

## Start with Mario Kart 64

Use the [Miyoo64 reference checkout](https://github.com/mr-finster/miyoo64/tree/68202e05001b6acb6ba7a9ca5b88d3e769955161)
and generate the source inventory locally:

```sh
python3 tools/audit-miyoo64.py /path/to/miyoo64 > miyoo64-audit.json
```

The scan reads selected source, headers and build recipes. It does not run
donor code or inspect game data. It reports mentions, including declarations,
comments and inactive branches; review the actual target configuration before
deciding which symbols need an implementation. The JSON does not verify
checkout revision or establish that a game can compile.

1. Add an independent BananaOS AArch64 build target to the MK64 donor; leave
   the Miyoo ARMHF and desktop recipes intact. Replace the ARMv7 flags and
   Miyoo SDL 1.2/sysroot bindings with the pinned BananaOS toolchain, SDL2 and
   a thin launcher/platform layer. Audit serialized and generated layout and
   ARM32-only assembly separately from the graphics work.
2. Preserve the donor display-list interpreter initially. Bridge its rendering
   callbacks to the shared RGDS64 core, with donor-specific wrappers. MK64
   handheld's upload callback carries a texture type, unlike SM64's; decode
   format explicitly before RGDS64 upload. Do not cast one vtable to the
   other. Audit direct fog, texture interpolation, edge and 2D calls that
   bypass that API; unsupported state must not silently become a no-op.
3. Build and bring up one course with existing local asset preparation,
   input, audio and menu recovery. Separately cover HUD/text, transparency,
   background and split-screen/pause behavior before calling it supported.
   Match software output where practical without inheriting the software
   renderer's storage or thread model as a public RGDS64 interface.
4. Validate the same RGDS64 core with SM64's Miyoo64 frontend as an independent
   consumer, without replacing the existing sm64-rgds port. Extract only the
   common parts proven by both. Keep Zelda's HLE/asset/ABI path separate from
   both wrappers, and keep its existing mixed-ABI worker usable.

Keep donor revisions and per-game licenses/credits explicit. Do not publish
ROMs, generated game assets, save data or ROM-derived capture logs. A CI
compile, boot, gameplay and hardware performance are separate claims.
