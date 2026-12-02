# Development coordination

Read [docs/ECOSYSTEM-DECISIONS.md](docs/ECOSYSTEM-DECISIONS.md) before making
changes to any RG DS port, renderer, or platform module. This is the
canonical cross-repository decision and evidence ledger. Follow the most
recent checkpoint, exact dependency pins and per-title validation gates.

The project is paused at the 2026-12-02 consolidation checkpoint. Do not
start new development without an explicit owner request. Avoid bulk
merges, duplicated infrastructure, new renderer forks and unsupported
performance claims. Shared source is preferred only when the consumer
contracts and evidence justify it; preserve individual game renderers,
firmware ownership, fallback paths and saves. Keep failed experiments and
historical controls available. Update the ledger with new evidence.
