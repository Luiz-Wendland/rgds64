# RGDS64

Shared GPU renderer for native Nintendo 64 ports on Anbernic RG DS / RG DS Plus running BananaOS.

The goal is to reuse the CPU-efficient native game runtimes and display-list interpreters of [Miyoo64](https://github.com/mr-finster/miyoo64) and [OOT Miyoo](https://github.com/cacuracaptors/oot-miyoomini), while moving rasterization and pixel operations to the Mali GPU. This is not a Nintendo 64 emulator, a fork of Shipwright, or a game distribution.

## Status

Early development. The dev branch contains an offscreen GLES3/EGL renderer, N64 combiner shader generation and N64 tile sampling, GPU-resident color/depth targets and ordered batching with synthetic tests. Synthetic OOTCAP1 replay has passed CI; native ARM64 CI and diagnostic packages are being added. Real capture validation and native game integration remain pending. No game compatibility or device FPS is claimed yet.

- [oot-rgds-test](https://github.com/Luiz-Wendland/oot-rgds-test): reference runtime and capture/replay.
- [Miyoo64](https://github.com/mr-finster/miyoo64): shared Fast3D backend interface across its game ports.
- [shipwright-rgds](https://github.com/Luiz-Wendland/shipwright-rgds): reference for BananaOS GPU integration.

Development takes place on `dev`. Keep original ports and software rendering intact until the accelerated path is validated.

No ROMs, extracted assets, capture files containing game data, or saves belong in this repository.
