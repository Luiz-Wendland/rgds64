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

## Downstream audit

- **OoT**: the native ARM64 build originally rejected any provenance other than 0.5.3.6. The dedicated game migration branch uses the shared release validator and checks package SDK SHA against link SDK SHA; the legacy ARM32/worker route remains on its former supported SDK. Same-binary tests do not require a rebuild.
- **SM64** (`experimental/sm64-native-enhancements`, 12d4990): reads SDK paths in its historical branch and records/compares the SDK provenance SHA in the package. It can use the dual-release SDK shape, but needs a dedicated rebuild and loader/device gate. Do not replace its working release by assuming compatibility.
- **MK64** (`fix/mk64-stability-baseline`, 9b19474): its historical port recipe parses the CMake SDK settings independently. The shape is retained; migrate that recipe to shared validation only in a tested branch, and confirm package provenance and runtime.
- **Dobra**: separate core pinned by the OoT integration; both BananaOS SDL panel patch blobs are byte-identical at the two release tags. Verify actual two-panel GBM scanout, touch, and SDL fallback rather than redesigning the layout.
- **Shipwright**: separate `bananaos/build-arm64.sh` and `toolchain-aarch64-bananaos.cmake` refer to the older banana-native-ports environment and cached firmware DSOs; its runtime search also includes an origin-relative library path. Do not bundle the previous Panfrost/Mesa stack in a 0.6.0 benchmark. This is a separate migration and needs its own dependency/link/ABI audit.
- Private SM64/MK64 inputs are not distribution artifacts. No ROMs or captured data are added by the migration.

The extracted rootfs now additionally checks the actual BananaOS board/version files and records EGL/GLES/SDL DSO hashes. The SDK matrix can run on pushes to the dedicated migration branch; host shader fixtures and physical hardware remain separate evidence.
