# Dobra + native geometry interpolation

Base: 2955f76 (Foundation FI). Dobra core pinned to af65b43132775855fc19c828029c46892c656e38; no Dobra source copied into RGDS64. Its Next and SDL adapters are intentionally disabled inside this build: the OoT adapter already owns EGL/SDL, VI generation selection, diagnostics, menu texture cache and FI cadence. Link the generic Dobra callback library with PIC into the existing DSO; do not add another display owner or DSO ABI.

RGDS_NATIVE_DOBRA=1 activates actual Dobra composition when the lower panel is available; the existing top-overlay fallback is preserved if firmware panel restoration fails. The owner selects a resident canonical/intermediate image first, then Dobra lays out and draws upper, draws cached lower menu/HUD if present, and calls the original checked swap callback exactly once. An absent lower layer clears old pixels. Dobra never changes game timing, texture ownership, panel mode, or scanout lifetime. RGDS_NATIVE_DOBRA=0 retains the previous composition path. RGDS_NATIVE_FI=1 enables 20/30/60 modes, independent of Dobra.

ROM-free tests cover independent Dobra core layout/pacing, native stacked local menu, SDL path, and actual FI donor display-list substitutions with both panels compared at submission. CPU readback in the fixture is not production behavior. The test suite does not prove physical dual-panel scanout or 30/60 FPS on Mali. Existing Native ABI 1 structs and 17 versioned DSO exports unchanged. No ROM assets are included.

Integrated the subsequent validated FI revision d02b7a6b04b018914219c3c58caa0136260409bb: generation revalidation before prepare/draw and full RGBA reference images at 0, 1/3, 2/3, 1. The Dobra fixture independently compares every pixel of both panels on the composed drawable, including both distinct intermediate positions and missing lower-panel clearing. The legacy direct call uses the same single drawable refresh as the Dobra preparation path.

### Interactive candidate (unverified on device)

Dobra's calibrated Plus stack is used to map complete SDL finger taps to the displayed lower menu. Touching the lower panel when closed opens the native menu; row and footer taps are delivered via the additive RGDS64_LOCAL_4 mailbox. The game input thread retains action ownership. Touching upper panel or dragging out of a row does not activate it. The existing menu/HUD is the only interactive UI; no new OoT inventory or map is implied. `RGDS_NATIVE_TOUCH_SPACE=lower` is an explicit alternative for differently calibrated firmware; the validated default is stack.

FI now reserves canonical time using measured per-pose cost, permits a partial 60 Hz batch within budget, retries after a one-task cooldown, and services a due subframe before a new task. The generation guard is retained. New counters distinguish admission, partial batches, budget skips, late/generation cancellations and actual owner draws/swaps. Host timing is still not physical FPS; replay isolation copies remain and full-scene speed must be measured.

### Replay optimization candidate

Read-only FI uses lazy isolated snapshots. Initialized targets are copied on first use, or discarded if a full-target clear with full scissor is proven; unused targets are never copied. Partial fills retain previous pixels. Canonical color/depth IDs and guest RAM stay protected. Only content-keyed texture and background LRU storage is shared with the canonical renderer; replay target pools remain private. `RGDS_NATIVE_FI_OPT=0` restores eager copies and separate texture caches for controlled A/B. Bounded reason counts replace repeated adapter error spam for expected pose rejection. The isolation test exercises partial and full clears and canonical RGBA preservation in both arms. No device FPS claim.
