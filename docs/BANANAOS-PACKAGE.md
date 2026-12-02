# Private BananaOS Ports packages

Use the same sequence for each complete Miyoo64 recipe: prepare a pinned
donor tree, build privately for the BananaOS SDK, stage into a **new** directory
and verify before copying to the device. These steps do not distribute a
game, install it or run it on the RG DS Plus.

```sh
python3 tools/miyoo64-port.py prepare sm64 "$MIYOO64" "$WORK"
sh "$WORK/super-mario-64/tools/decomp_data.sh"
python3 tools/miyoo64-port.py preflight sm64 "$WORK" --sdk "$BANANA_SDK"
# Add your matching ROM privately in $WORK as documented for SM64.
python3 tools/miyoo64-port.py build sm64 "$WORK" "$BANANA_SDK"
python3 tools/miyoo64-port.py stage sm64 "$WORK" "$PACKAGE"
python3 tools/miyoo64-port.py verify sm64 "$PACKAGE" --sdk "$BANANA_SDK" --work "$WORK"
```

See [MIYOO64-ARM64.md](MIYOO64-ARM64.md) for the prerequisites and expected
local ROM. A preflight checks compilation without a ROM and does not make a
package. A completed package includes a ROM-derived executable and is private.

## Layout and evidence

```text
PACKAGE/
  .rgds64-package.json       # local verification record, not read at runtime
  <recipe launcher>.sh      # keep the launcher and its entry folder together
  <recipe entry>/
    <executable>
    <recipe support files>
```

Only files listed by the recipe are copied. There is no ROM, asset source tree,
save, settings folder, or run log in a pristine package. The launcher still
uses its existing per-entry writable state path. For testing, deploy a separate
entry from the one you play and leave the current entry and saves untouched.
Verification rejects an already-run entry with new state or logs; do not
delete saves to make it pass. Verify the original staging directory instead.

- **Prepare:** records donor commit and a recipe hash covering the manifest,
  patches, overlaid common sources, launcher and staged support files.
- **Build:** requires the expected private input and re-links the target. It
  checks ELF64 AArch64 with no RPATH/RUNPATH, and checks the target loader and
  dependency closure for recipes that require this audit. The build receipt
  records the target, donor/recipe/SDK hashes, ELF SHA-256 and relative library
  inventory. It contains no host paths or private input paths. A failed build
  invalidates any previous receipt for that worktree.
- **Stage and verify:** stage requires a matching prepare record and build
  receipt, and verifies itself before reporting success. The explicit
  `verify` command checks the exact file inventory, types, executable bits
  and checksums. Launcher and support files are compared against the checked-out
  recipe; the executable is compared against the recorded build hash and
  checked as ELF. `--work` also checks that hash against the private build
  receipt and executable; `--sdk` also checks the provenance digest and repeats
  the recorded dependency audit against that SDK. Use both options when you
  can.

The local JSON is an inventory, not a signature or proof of an unmodified
working tree. Treat the trusted recipe, worktree and SDK as your inputs. ELF
checks do not cover dynamically opened drivers or prove boot, input, audio,
display, frame pacing or save compatibility. With a new tool version, an old
build receipt may require rebuilding before staging.

## Porting to another game

Choose stable, distinct launcher and entry names in the recipe. Keep writable
state behind that entry; never let a diagnostic stage share the installed
game's path. Use only an explicit recipe allowlist of runtime support files;
do not recursively copy a build directory. The launcher must not depend on the
provenance file. A different runtime (for example OoT with its custom donor
asset pipeline and multiple helper executables) needs its own builder and
allowlist; adopt the same evidence and isolation rules rather than pretending
it is already a Miyoo64 Make recipe.

```sh
python3 tests/banana-package.py "$BANANA_SDK"
```

This test exercises the CLI with a synthetic source and links a small AArch64
SDL program using the release-derived SDK. It checks rejection of mismatched
content, unexpected runtime state, symlinks and failed-build receipts without
using a game ROM or executing target code.
