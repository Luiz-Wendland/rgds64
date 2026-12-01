# Contributing

Work on dev; keep main stable. Read [ROADMAP.md](ROADMAP.md) and [architecture](docs/ARCHITECTURE.md) before expanding scope.

- Keep changes focused and testable. Do not merge unrelated game forks into the renderer.
- Add regression tests for changed graphics semantics and preserve ordering, resource ownership and error reporting.
- Run native CI on x86-64 and AArch64. Use the pinned BananaOS SDK workflow for deployment changes.
- Document unsupported operations and approximation counters. Do not claim hardware FPS or compatibility from software Mesa or QEMU.
- Record donor repository, revision, file and applicable license for reused code. Preserve notices; do not assume a repository-level license covers all nested code.
- Never commit ROMs, extracted assets, saves or game-data captures. Synthetic fixtures only.
- Keep original software rendering available as a reference. Hardware tests should use verified diagnostic packages and avoid modifying system files.

Update roadmap status only with concrete evidence (commit, CI run, reproducible test or device log). See [development instructions](docs/DEVELOPMENT.md).
