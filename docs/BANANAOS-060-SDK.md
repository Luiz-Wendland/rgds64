# BananaOS 0.6.0 SDK migration and Mali tiler A/B

BananaLinux [v0.6.0 release](https://github.com/JorreFog/BananaLinux/releases/tag/v0.6.0) and [issue #316](https://github.com/JorreFog/BananaLinux/issues/316) confirm the tiler change. The [release patch](https://github.com/JorreFog/BananaLinux/blob/v0.6.0/buildroot/package/mesa3d-panfrost/0002-panfrost-spread-the-tiler-hierarchy-levels.patch) backports upstream 548f652d101f to Mesa **25.0.7**, not a full Mesa 25.2 upgrade. The Mesa package, Buildroot 2026.02.3, external Bootlin AArch64 glibc stable selection, and both Banana SDL panel patch blobs remain compatible at the source/configuration level. The binary release still needs extraction and ELF/loader verification. Do not ship a foreign Mesa or use an SDK header version inferred from the upstream fix.

- Existing two-argument banana-sdk.sh invocation remains on 0.5.3.6.
- Pass 0.6.0 as the optional third argument and use a fresh output directory.
- The Plus update archive digest is pinned from the GitHub release asset metadata. Existing Bootlin/Mesa/SDL header archives keep their existing hashes.
- The rootfs supplies actual EGL/GLES/SDL DSOs. The compiler sysroot stays separate. The native package binds provenance via SHA-256.
- CI compatibility workflow now has separate release matrix jobs/artifact names. QEMU proves CPU/ELF/loader compatibility only, not the Mali driver or physical panels.
- First measure the *same* old game/renderer binaries on both firmwares. Then measure a same-source rebuild using each SDK as a separate experiment. Driver libraries must resolve from the installed OS, not from a bundled older stack.
- The existing SDL offscreen stacked two-panel path remains required; no fallback to single-panel KMSDRM as a performance optimization.
- 0.6.0 also changes speaker startup and other firmware behavior, so a whole-firmware A/B cannot attribute every improvement solely to the tiler.
- Shared SDK consumers (OoT, SM64, MK64 and future ports) must retain version/hash checks; no weakening the staging/provenance gates. Per-port migration and physical validation are separate from this SDK change.

Validation status: source audit and pinned asset metadata verified. The new rootfs extraction, cross-build, QEMU and real device tests are pending; do not label this SDK as hardware-validated.
