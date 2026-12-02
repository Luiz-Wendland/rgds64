# RGDS64

Shared GPU renderer for native Nintendo 64 ports on low-power ARM64 Linux handhelds, with the Anbernic RG DS Plus running BananaOS as the reference platform.

RGDS64 combines CPU-efficient native game runtimes and display-list interpreters with GPU rasterization. It is not a Nintendo 64 emulator, a game distribution, or a fork of Shipwright.

## Current development and decisions

Read the [ecosystem decision ledger](docs/ECOSYSTEM-DECISIONS.md) before starting renderer, platform, or native-port work. It records selected development lines, frozen controls, retired strategies, code ownership, current CI/device evidence and promotion gates. It is a coordination reference, not a release claim.

## Historical renderer diagnostics

Early development. The GLES3 renderer and synthetic OOTCAP1 replay have passed native x86-64 and AArch64 CI. Offscreen diagnostics and six real OOT captures at 320x240 ran on RG DS Plus (Mali-G52/Panfrost); see [hardware evidence #1](https://github.com/Luiz-Wendland/rgds64/issues/1) and [issue #2](https://github.com/Luiz-Wendland/rgds64/issues/2). The official BananaOS Ports launcher also completed 600 synthetic presentation frames at 60 Hz and 600 unpaced mixed-capture frames in 16.711 s (27.85 ms/frame) through the patched SDL offscreen/GBM path ([hardware report](https://github.com/Luiz-Wendland/rgds64/issues/2#issuecomment-7329599601)). Direct visual observation of the panel was not recorded; the separate KMSDRM path still fails at the first swap. Fog and shadow/depth differences remain open. These are historical replay/presentation diagnostics, not certified gameplay. Experimental native game integration and newer evidence are tracked in the decision ledger; replay throughput is not gameplay FPS.

The first workload is Ocarina of Time. The target is 320x240 at 60 presented FPS with normal game speed, not a demonstrated result.

## Development

`main` is the project entry point and coordination reference. The historical [`dev`](https://github.com/Luiz-Wendland/rgds64/tree/dev) documentation describes the earlier implementation. The active experimental renderer line is [`experimental/rgds64-next-foundation`](https://github.com/Luiz-Wendland/rgds64/tree/experimental/rgds64-next-foundation); game integration lines and exact revisions are in the decision ledger.

Historical documentation:

- [Roadmap](https://github.com/Luiz-Wendland/rgds64/blob/dev/ROADMAP.md)
- [Architecture](https://github.com/Luiz-Wendland/rgds64/blob/dev/docs/ARCHITECTURE.md)
- [Development and build instructions](https://github.com/Luiz-Wendland/rgds64/blob/dev/docs/DEVELOPMENT.md)
- [Native runtime integration](https://github.com/Luiz-Wendland/rgds64/blob/dev/docs/NATIVE-RUNTIME.md)
- [ARM64 runtime audit](https://github.com/Luiz-Wendland/rgds64/blob/dev/docs/ARM64-RUNTIME-AUDIT.md)

## Related projects

- [Dobra](https://github.com/Luiz-Wendland/dobra-rgds) — independent dual-panel presentation infrastructure and optional RGDS64 adapters.

- [OOT Miyoo](https://github.com/cacuracaptors/oot-miyoomini) — first interpreter donor.
- [Miyoo64](https://github.com/mr-finster/miyoo64) — shared Fast3D interface and native ports.
- [oot-rgds-test](https://github.com/Luiz-Wendland/oot-rgds-test) — software reference runtime and experimental ARM64 integration.
- [shipwright-rgds](https://github.com/Luiz-Wendland/shipwright-rgds) — GPU integration and profiling reference.
- [BananaLinux](https://github.com/JorreFog/BananaLinux) — target firmware.

Keep original ports and software rendering intact until the accelerated path is validated. No ROMs, extracted assets, raw game-data captures or saves belong in this repository. See the [donor license](https://github.com/Luiz-Wendland/rgds64/blob/dev/third_party/oot-miyoo-LICENSE.txt).
