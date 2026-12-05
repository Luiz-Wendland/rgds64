# First integration gate: SDK / ELF / ZIP

This branch owns the verifier only; it does not migrate SM64 rendering, input, audio, EEPROM or the installed launcher. Run from the repository root with Python 3.11+, binutils and the release-derived SDK.

```sh
bash rgds-port/tools/banana-sdk.sh /path/downloads /path/sdk 0.6.0
python3 rgds-port/rgds-port.py check sm64 --sdk /path/sdk --downloads /path/downloads
python3 rgds-port/rgds-port.py check sm64 --sdk /path/sdk --elf /path/sm64 --kind rom-assisted
python3 rgds-port/rgds-port.py verify sm64 --sdk /path/sdk --zip /path/private.zip --report /path/report.json
python3 rgds-port/tests/native-sdk.py
python3 rgds-port/tests/verifier.py
python3 rgds-port/tests/verifier.py --sdk /path/sdk --downloads /path/downloads
```

For a historical 0.5.3.6 SDK append --historical; the target stays 0.6.0. Do not copy private artifacts into the checkout. The verifier checks the pinned recipe blob, SDK provenance/board/compiler paths, optional actual archive hashes, ELF64 little-endian AArch64, PT_INTERP, standard firmware library closure, version definition nodes, absence of RPATH/RUNPATH, ZIP exact members/modes/digests and manifest identity. No game execution, QEMU, global changes, ROM, asset extraction, or publication. Static version-node checking is not complete runtime symbol resolution; dlopen, firmware route, actual ROM-free inputs, embedded asset provenance, clean first boot and hardware remain separate. The SDK metadata check is not a cryptographically signed rootfs attestation.

Legacy SM64 private receipt is classified rom-assisted, never ROM-free, even if the ZIP contains no separately named ROM. New RGDS-PORT.json is schema 1 with game, build_kind, source_commit, donor_commit, recipe_sha256, sdk_provenance_sha256 and files (member SHA-256 map). A declared rom-free-candidate is not proof and is rejected for a known ROM-assisted recipe. Legacy receipts record their recipe digest but do not attest a specific source SHA; their reports explicitly distinguish unbound legacy provenance from a new manifest-declared source identity. DSO SONAMEs and recorded hashes are checked for the current SDK; old manifests without DSO hashes are historical comparisons only. All results keep release_allowed=false. The current allowlist reflects the pinned private SM64 layout, not the eventual first-boot package. No build/package commands are claimed yet; this is the first reusable gate. Source SDK files are copied unchanged from the pinned RGDS64 branch within the same repository; redistribution/license review remains mandatory. The other agent's local ALO and TMC worktrees and historical private ZIPs are not accessible here; run the verifier locally against those artifacts only after selecting their matching recipe/SDK.

The tests distinguish synthetic SDK metadata + actual cross-linked ARM64 fixture from a real BananaOS SDK link. Neither constitutes gameplay or release acceptance.
