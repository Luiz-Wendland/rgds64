# Contributing

Work on dev; keep main stable. Read [ROADMAP.md](ROADMAP.md) and [architecture](docs/ARCHITECTURE.md) before expanding scope.

- Use Conventional Commits: `type(scope): imperative summary` (e.g. `fix(renderer): preserve draw ordering`). Prefer focused commits and avoid overlapping CI runs.
- Keep changes focused and testable. Do not merge unrelated game forks into the renderer.
- Add regression tests for changed graphics semantics and preserve ordering, resource ownership and error reporting.
- Run native CI on x86-64 and AArch64. Construct related commits locally or on an unreferenced commit chain, then update dev once per batch. For a deployment milestone, append `[banana-build]` to the final push commit message: the Renderer build workflow calls the BananaOS release workflow only after both native matrix jobs succeed. Ordinary edits do not launch BananaOS builds; manual workflow_dispatch remains available. No intermediate skip-CI markers or force-push are needed.
- Document unsupported operations and approximation counters. Do not claim hardware FPS or compatibility from software Mesa or QEMU.
- Record donor repository, revision, file and applicable license for reused code. Preserve notices; do not assume a repository-level license covers all nested code.
- Never commit ROMs, extracted assets, saves or game-data captures. Synthetic fixtures only.
- Keep original software rendering available as a reference. Hardware tests should use verified diagnostic packages and avoid modifying system files.

Update roadmap status only with concrete evidence (commit, CI run, reproducible test or device log). See [development instructions](docs/DEVELOPMENT.md).
