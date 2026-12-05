# RGDS-Port — P0 accepted (foundation)

Date: 2026-12-05. Scope: reproducible source conversion foundation, not a game release.

## Immutable evidence

- Tested platform revision: `5c25a8ea1ce025123a723ccb8eda45ac26edf5d6`.
- [GitHub Actions run 47475573964](https://github.com/Luiz-Wendland/rgds64/actions/runs/47475573964): completed, success, job 145534136929.
- [Conversion reports artifact 15913357999](https://github.com/Luiz-Wendland/rgds64/actions/runs/47475573964/artifacts/15913357999): reports, conversion diffs and compiler diagnostics only; not a game ZIP.
- MM donor: `f0b6e1380337f01a6a3800872f70ccf4a5b6c4e8`; tree `6da208b77b2bc87f64939c2844816491f170a032`.
- Public OoT 3DS reference: `2e5f586466b95fd64eb82914a1fc5e83e3de3f94`; tree `45387fa3779ca9e606b74892da7cf55ba2db6da8`.
- SDK: release-derived BananaOS 0.6.0 AArch64, pinned archive hashes and existing ELF verifier. Synthetic SDK/ZIP negative suite also passes. No ROM or private donor input used.

| P0 acceptance gate | Result |
|---|---|
| Import pinned donor commit and verify its actual Git tree | PASS, both donors |
| Source capability detection and hybrid MM / original OoT distinction | PASS |
| Versioned exact-context GBI packet-layout rule | PASS, both donors |
| Host LP64 actual-header Gfx/Gnoop/Gsetcolor/TexRect/Mtx size and selected GBI command macro checks | PASS, both donors |
| Negative unconverted-layout, divergent-header and unsupported-revision cases | PASS |
| Engine, rule order, recipe, dependency and target lock mismatch rejection | PASS |
| Read-only check/dry-run; original source preservation | PASS |
| Two independently imported and converted trees; repeat conversion, matching reports and diffs | PASS |
| Real BananaOS 0.6.0 SDK cross-link and static ABI audit of actual-header probes | PASS, both donors |
| Existing SDK/ELF/ZIP synthetic regression suite and end-to-end CI | PASS |

## P1 handoff — deliberately outside P0

The actual converted donor `port/src/gfx/gfx_pc.c` compile diagnostic is **BLOCKED** for both donors. The diagnostic command intentionally reports this as a separate result; the green job certifies the foundation and probes, not renderer compilation. Use the two renderer logs/build reports in the artifact to identify the next exact rules. Do not silence errors or replace the functioning renderer to achieve a pass. Remaining work includes native operand pointer transport, scalar/matrix ABI, DMA/VROM, overlays, lighting, audio/FlashRAM, true interpolation and live lower panel/menu, runtime compatibility, full ROM-free link and reconstruction, ZIP and physical acceptance.

No game executable, installation, hardware run, compatibility across firmware versions or release approval is claimed. Current detector supports the Zelda3DS family and selected evidence markers, not arbitrary projects or all Miyoo/Linux families. P0 is complete for this explicitly tested scope; P1 expands structural conversion and P4/P5 must demonstrate independent families. Same ZIP ARM64 only for explicitly validated BananaOS versions. Preserve all existing ports and active private OoT work; no QEMU added.

The closure commit only records this evidence outside the converter/workflow paths; it does not change the tested implementation. For commands see [CONVERSION.md](../rgds-port/CONVERSION.md).
