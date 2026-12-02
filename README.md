# RGDS64

Shared GPU renderer for native Nintendo 64 ports on low-power ARM64 Linux handhelds. The reference platform is the Anbernic RG DS Plus running BananaOS.

RGDS64 combines CPU-efficient native game runtimes and display-list interpreters with GPU rasterization. It is not an emulator, a game distribution, or a fork of Shipwright.

## Status

Early development. The GLES3 renderer and synthetic OOTCAP1 replay have passed native x86-64 and AArch64 CI. Offscreen diagnostics and six real OOT captures at 320x240 ran on RG DS Plus (Mali-G52/Panfrost); see [hardware evidence #1](https://github.com/Luiz-Wendland/rgds64/issues/1) and [issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2). The official BananaOS Ports launcher also completed 600 synthetic presentation frames at 60 Hz and 600 unpaced mixed-capture frames in 16.711 s (27.85 ms/frame) through the patched SDL offscreen/GBM path ([hardware report](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329599601)). Direct visual observation of the panel was not recorded; the separate KMSDRM path still fails at the first swap. Fog and shadow/depth differences remain open. These replay results do not certify any game's gameplay FPS. The separate native SM64 recipe has device boot/gameplay evidence; see the consolidation milestone below.

- [Renderer CI](https://github.com/Luiz-Wendland/rgds64/actions/workflows/build.yml)
- [BananaOS release CI](https://github.com/Luiz-Wendland/rgds64/actions/workflows/bananaos.yml)

## Design

- ARM64 first; Cortex-A55 and Mali-G52/Panfrost are the reference CPU and GPU.
- Reuse efficient native interpreters rather than emulate the N64 CPU.
- Keep rasterization and render targets on the GPU; minimize CPU submission overhead and synchronization.
- Share the renderer across games through adapters, not game-specific renderer forks.
- Prefer a native single-process runtime. ARM32 bridges are transitional, only if necessary.

Ocarina of Time is the first validation workload. The target is 320x240 at 60 presented FPS with normal game speed, not a demonstrated result.

## Native performance candidate

See [native performance consolidation](docs/NATIVE-PERFORMANCE-CANDIDATE.md) for the feature-frozen SM64 recipe, shared renderer improvements, handheld-port research, private build and device acceptance gates. This candidate is on `experimental/sm64-native-enhancements`; it does not replace the independent Zelda development line or certify either game on hardware.

## Documentation

- [Roadmap](ROADMAP.md) — scope, priorities and acceptance gates.
- [Native runtime integration](docs/NATIVE-RUNTIME.md) — reusable adapter, continuous capture presentation, EGL ownership and remaining game integration gates.
- [ARM64 runtime audit](docs/ARM64-RUNTIME-AUDIT.md) — source-level blockers in the installed port's donor runtime.
- [Architecture](docs/ARCHITECTURE.md) — component boundaries and performance rules.
- [Development](docs/DEVELOPMENT.md) — build instructions, implementation details and limitations.
- [OOT replay validation](docs/OOT-REPLAY.md) — private corpus comparison with existing software and GPU binaries.
- [Batched diagnostic suite](docs/DIAGNOSTIC-SUITE.md) — one device session for correctness, profiling, probes, controlled experiments and system telemetry.
- [Contributing](CONTRIBUTING.md) — workflow, tests and provenance.

## References

- [OOT Miyoo](https://github.com/cacuracaptors/oot-miyoomini) — first interpreter adapter.
- [Miyoo64](https://github.com/mr-finster/miyoo64) — shared Fast3D interface and native ports.
- [oot-rgds-test](https://github.com/Luiz-Wendland/oot-rgds-test) — reference runtime and capture/replay.
- [shipwright-rgds](https://github.com/Luiz-Wendland/shipwright-rgds) — reference for GPU integration and profiling.
- [BananaLinux](https://github.com/JorreFog/BananaLinux) — target system.

Development takes place on `dev`. No ROMs, extracted assets, game-data captures or saves belong in this repository. See [donor license](third_party/oot-miyoo-LICENSE.txt) for reused code.
