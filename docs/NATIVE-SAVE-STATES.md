# Native save-state backend

`RGDS64::state` provides a common request and POSIX slot envelope, not a game
serializer. Nothing is added to either game's pause menu until a corresponding
provider is both available and verified. The normal game's saves (EEPROM, SRAM,
etc.) are unrelated to this API.

## Provider contract

1. Open a dedicated per-game, per-profile **state** directory (not the normal
   save directory), with `O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC`, and hold its
   descriptor for the provider's lifetime. Only trusted platform code supplies
   the directory. It should not share files with the legacy or normal-save
   paths. Do not store those slots or absolute paths in the game's save file.
2. Initialize `RgdsStatePort` with an AArch64 little-endian LP64 identity, a
   stable game ID (at most 16 bytes, zero-padded), a version of the title's
   semantic format, the exact canonical ROM SHA-1 and the exact build SHA-256.
   A linker/build manifest must supply a reproducible identity, not an
   editable environment variable, short Git SHA, or compile timestamp.
   For a launcher + DSO, include both as well as the state-affecting linked
   native backend in the build identity.
3. Install all four callbacks. Capture logical state with explicit bounded
   fields and stable IDs, never data/BSS ranges, raw process memory, pointers,
   threads, or SDL/GLES handles. Design the payload around the title's actual
   actors, script state, RNG, timers, heaps, pending transitions, audio state
   and resources. A progress save, checkpoint, or copy of an ordinary save is
   not a save state.
4. Transfer UI requests to the simulation owner, and call
   `rgds_state_service` only at the real parked frame boundary with
   `quiescent=1`. Wait for outstanding graphics, ROM/asset DMA and other
   threads; stop transient output; don't resume during snapshot. Called with
   `quiescent=0`, the request remains pending without I/O. UI timeout/cancel
   is the title's policy; do not call from an OS signal handler.
5. On load, build replacement state in isolation. Validate every ID, enum,
   bound and collection before reporting prepare success. Commit must be
   infallible after prepare, then discard the plan. Once loaded, rebase the
   presentation deadline, reset interpolation history, reprime audio, clear
   held menu controls, and rebind textures and other host-only resources.
   Keep native progress writes out of the restore transaction.

## On-disk policy

Slots 1–9 are manual; 0 is reserved for a title that explicitly opts into
autosave/resume. The shared layer does not schedule auto state writes. A slot
contains a fixed 104-byte little-endian v1 header (format version, architecture,
title schema, game, ROM, build, bounded length, header and payload CRC-32) plus
the opaque semantic bytes. There is no portable migration right now. CRC-32
detects accidental damage; it neither authenticates untrusted data nor replaces
payload validation.

Writes stage a unique file in the same directory, check every byte, fsync the
file, rename it over the old slot atomically and fsync the directory. Failed
capture or write before rename keeps the previous slot. If directory fsync
fails after rename, report `RGDS_STATE_DURABILITY_UNCONFIRMED`: the new file is
visible but survival across power loss is unknown. A stale temporary file is
never treated as a valid slot or selected for automatic recovery. Do not remove
the legacy title's files to clean these temporary files.

## Title gates

- **SM64:** keep the normal EEPROM save. The donor slot code serializes memory
  ranges chosen by its linker, and stops making sense with the AArch64
  PC/GLES layout. First design a bounded serializer for the selected playable
  states (Mario, level/warp, camera, active objects and behaviors, RNG/timers,
  transient menus/music and interpolation history). A progress export has a
  different job and does not enable the Save State menu.
- **Ocarina of Time:** keep normal SRAM and the existing progress-autosave
  behavior separate. The ARM32 donor's `.oss` is a raw snapshot of game RAM
  and linker-picked sections with address-dependent metadata. Its GPU/RDP
  content and references are incomplete even with an in-process renderer.
  Save-state rows must stay disabled on ARM64 until there is a semantic
  serializer for actors, room/object context, overlays, cutscenes, audio
  and GPU-visible resources at the actual render/DMA safe boundary.
  Never delete or attempt to migrate `.oss` files on this path.

## Minimum acceptance

Run the ROM-free fixture and target cross-compile; errors must leave the
previous good slot usable and must not call restore on malformed files. Then
on the exact device build play into a scene, capture a state and replay a fixed
input sequence before and after restoring (compare state markers and output).
Repeat across cold boot, stalled rendering, reconnect/resume, scene/room
changes, audio transitions, invalid/resource-heavy inputs and interrupted
writes on the actual SD filesystem. Confirm normal saves remain unmodified.
Do not expose a toggle merely because the envelope test passes.
