# RGDS-Port source portability SDK

Goal: a source-oriented native recompilation workflow, inspired by the tooling/runtime separation of static recompilation SDKs such as ReXGlue, not a binary translator, emulator or blanket promise of automatic porting. Input is authorized source code, not an executable. Rules accumulate verified corrections; game adapters supply actual game semantics. One CLI and internal module boundaries until real consumers justify splitting libraries.

First conversion milestone: MM 3DS and public OoT 3DS reference, one reviewed GBI wire-layout correction set (Gfx, Gnoop, packed color, TexRect and Mtx). No code from the private OoT repo copied and no changes to its active branch. Family detection uses positive source markers rather than CPU names; current detector is deliberately scoped to Zelda3DS and does not yet infer an arbitrary build graph. Unresolved dependencies and manual game work remain in each lock/report.

```sh
python3 rgds-port/rgds-port.py import mm --workspace /tmp/mm-rgds-work
python3 rgds-port/rgds-port.py check mm --workspace /tmp/mm-rgds-work
python3 rgds-port/rgds-port.py convert mm --workspace /tmp/mm-rgds-work --dry-run
python3 rgds-port/rgds-port.py convert mm --workspace /tmp/mm-rgds-work
python3 rgds-port/rgds-port.py build mm --workspace /tmp/mm-rgds-work --sdk /tmp/banana-sdk --probe
```

For an existing donor clone, pass --donor /path/to/clone; the exact commit tree is used, not dirty checkout state. Outputs: lock.json, original source snapshot, conversion/tree, conversion.diff, report.json and actual donor-header ABI probe source. A repeat must yield identical converted Git tree identity and report. No execution of donor code. CI cross-links the isolated ABI probe and checks the same verifier used by SM64. This is not an MM game build or installable package.

Next: expand only rules proven against actual donor revisions and decoder/translation-unit fixtures, then demonstrate the same conversion machinery on a Miyoo64 rule. Full ROM-free native link, game-specific runtime, package acceptance and hardware tests remain gates. Single ZIP ARM64 for explicitly tested BananaOS releases, not "multiplatform".

The explicit build --probe stage links and audits the actual-header ABI fixture and attempts one actual donor gfx_pc.c translation unit with the pinned SDK. The report records PASS or BLOCKED and the compiler log; a blocked renderer does not turn the probe into a game build. No runtime backend, full link or package is claimed. Build outputs remain local; CI publishes reports/logs only.

### P0 reproducibility contract

The import lock binds the full source Git tree, ordered rule IDs and content hashes, recipe, conversion executor digest, target and dependency declarations. An engine or recipe change requires a fresh import rather than silently reusing a stale workspace. Check is read-only and reports blocked rules/revision mismatches; convert rejects them. Output reports bind converted tree, diff and probe-source hashes. CI injects stale/tampered locks and unsupported revision contexts. A host fixture pass is not the AArch64 probe or game acceptance.

### SDK and firmware independence

Select a registered, provenance-checked AArch64 SDK with --sdk. Conversion never chooses a firmware version from the donor. Both 0.5.3.6 and 0.6.0 are first-class build SDKs for new conversion recipes. Probe builds are isolated in build-probe/<sdk-release>/; the receipt records the selected SDK. Legacy SM64 package provenance remains tied to its original build recipe; use the independent compat command for cross-firmware static ABI checks. Example:

```sh
python3 rgds-port/rgds-port.py compat mm --elf /tmp/mm-rgds-work/build-probe/0.5.3.6/abi-probe --sdk /tmp/sdk-0536 --sdk /tmp/sdk-060
```

CI builds probes from both SDKs, then checks each exact ELF SHA-256 against both firmware rootfs. No firmware is marked physically supported by an ABI probe; actual title packages require installation and hardware acceptance of the same ZIP. Adding a future SDK means registering its actual archive provenance, toolchain/header contract and tests, not assuming all future firmware is compatible. The current SDK registry recognizes two known releases; unknown releases fail closed.

### P1.1 — scalar ABI and multi-rule tests

P1 introduces exact reversible contextual edits with a second catalog rule, `abi.n64-scalars@1`, for the actual public donor ultratypes declarations. It preserves native LP64 size_t/uintptr_t; MM uses hosted stddef.h rather than declaring a legacy size_t. No global -D_SIZE_T: it prevented the real libc from defining size_t in the P0 renderer compile diagnostic. Every rule has a separately hashed fixture and ARM64 linked probe, and CI audits each exact ELF against both registered SDKs. Rules test the final converted tree. The renderer log remains an explicit diagnostic, not a success gate until its actual translation unit compiles. Remaining pointer transport, matrix packing and DMA/VROM work is not certified by scalar assertions.

P1.1 acceptance checks all signed/unsigned and volatile scalar widths, host pointer and size_t widths, 32-bit unsigned wrapping, signed boundary arithmetic, native malloc/memcpy pointer roundtrip and a size_t value above 4 GiB. Both actual donor headers are compiled and executed in host tests before and after libc headers; both include orders cross-link to ARM64 and are independently checked against the registered firmware rootfs. This does not resolve guest address transport or prove ARM64 runtime behavior on hardware.

### P1.2 — N64 fixed-point matrix packing (first lot)

P1.1 passed on 83c737a (run 47476225365; both SDKs, both real gfx_pc.c translation units, both libc include orders). P1.2 begins with `matrix.gu-fixed16@1`, a shared exact-context rule over the common public guMtxF2L/guMtxL2F source blob. The rule depends on the scalar and GBI layout rules; it preserves the 64-byte s15.16 matrix contract, uses defined unsigned word packing and signed reconstruction, removes cross-row pointer arithmetic, and includes real donor headers instead of an unnecessary platform umbrella. Host tests exercise the real converted functions under UBSan, golden packed words, negative/fractional representable values, alignment, canaries, identity and roundtrip. The old arithmetic must trip UBSan under the same converted headers. The existing ARM64 per-rule probe pipeline links and audits each firmware target. Still open: renderer matrix decoder, game Matrix_* writers (including MM-specific packing and OoT's guarded little-endian path), specialized scale/translate builders and visual validation. No game link/hardware pass claimed.

P1.2 second lot fixes the OoT gu.h/GBI macro ownership by using gu.h before gbi.h (`matrix.gu-fixed16@2`). Two additional exact-context rules connect the actual Fast3D fixed matrix reader and the real game Matrix_* pack/unpack functions to the same canonical native-word representation. OoT's three specialized scale/translation paths are also normalized; MM has no corresponding specialized functions in this pinned source. Real extracted functions are exercised with the actual converted gu translation unit and actual MtxF declarations, under UBSan, against the original negative controls. Each rule is independently probed with both SDKs. This is not a full sys_matrix.c build or visual acceptance; static matrix macro and other producers remain to be audited.

P1.2 final structural lot: versioned GBI static matrix macro, real SkinMatrix_MtxFToMtx on both donors, MM su_mtx's three fast paths. Preserve documented rotation math and use injected trig outputs only in the isolated fixture. The static initializer and dynamic macro have independent golden words. All rule prerequisites use exact version IDs; the previous rule files stay immutable. CI now requires actual gfx_pc.c translation unit compilation PASS for both donors on both SDKs, alongside per-rule host/UBSan and ARM64 probes. Out-of-range/nonfinite matrices, asset byte order, guest-address resolution, whole game linking and physical visuals remain outside P1.2.

### P1.3 — guest words versus native pointers (first lot)

P1.2 accepted on a2508f86: CI run 47477262269 completed success, both real donor gfx_pc.c units and all probes on both registered SDKs, host UBSan and original negative controls. Artifact 15914391910 records the scope. P1.3 adds `abi.host-stdint@1` and `address.segmented-native@1`. The converted shadow stdint header uses hosted LP64 limits. The native segment header separates uint32_t guest words from uintptr_t host values with checked low native interval and rejects unset/invalid bases, range crossing and high addresses rather than narrowing silently. The original macro's two evaluations are preserved. Native guard is enabled only in the address fixture until allocation, producer/consumer and physical bridge are integrated. This numeric contract is not a live memory map, full object-bound validation, or proof of game rendering. The per-rule probes use either SDK, and every ELF is audited against both known rootfs. Existing renderer compile gates remain in place.

P1.3 second lot: ordered composition of rules on the same pinned donor file, with explicit predecessor and original/intermediate blob receipts. `address.segmented-native@2` shares checked resolver tables. `address.gbi-dynamic@1` checks actual dynamic GBI macros without widening the eight-byte packet or treating scalar MOVEWORD/POPMTX data as addresses. `address.renderer-consumer@1` uses the same resolver with the renderer segment table and validates segment writes. `address.low-arena@1` replaces the SystemArena implementation under the native guard with a checked, bounded low mmap heap (no MAP_FIXED), preserving allocation failure semantics. Native renderer compilation is now enabled in the actual build gate. Host probes exercise actual macros, extracted resolver, and real mmap allocator, cross-link all probes with each SDK. The 64 MiB arena default is configurable at compile time, not a firmware constraint. Static GBI symbol relocations, full pointer census, physical bridge, S2DEX and final game image placement remain explicit blockers; no game package/hardware pass.

P1.3 bridge lot: root quoted-include routing, native physical conversion macros, correctly typed MM/OoT osVirtualToPhysical implementation and S2DEX 32-bit embedded address fields. Real headers are probed for 40-byte backgrounds and 24-byte texture descriptors with offset assertions; the original native-pointer header is a required failing control. This does not convert every asset writer or implement emulated RDRAM. All native checks remain independent of firmware selection.
