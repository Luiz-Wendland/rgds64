"""P1.7.3 incremental object preparation pipeline & diagnostic separation controls."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import source_build
import source_flow as flow
import source_link as link
from rgds_sdk import RELEASE_HASHES


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("invalid object preparation accepted")


def sha(data):
    return hashlib.sha256(data).hexdigest()


clang = shutil.which("clang")
assert clang and shutil.which("ld.lld") and shutil.which("readelf")

with tempfile.TemporaryDirectory(prefix="rgds-obj-pipe-") as td:
    root = Path(td).resolve()

    # Build a minimal valid registered SDK layout backed by clang --target=aarch64-linux-gnu.
    sdk = root / "sdk"
    (sdk / "headers" / "SDL2").mkdir(parents=True)
    (sdk / "headers" / "EGL").mkdir(parents=True)
    (sdk / "headers" / "GLES3").mkdir(parents=True)
    (sdk / "headers" / "SDL2" / "SDL.h").write_text("#define RGDS_TEST_SDL 1\n")
    (sdk / "headers" / "EGL" / "egl.h").write_text("#define RGDS_TEST_EGL 1\n")
    (sdk / "headers" / "GLES3" / "gl3.h").write_text("#define RGDS_TEST_GL3 1\n")
    (sdk / "toolchain" / "bin").mkdir(parents=True)
    (sdk / "toolchain" / "sysroot" / "usr" / "include").mkdir(parents=True)
    (sdk / "rootfs" / "etc" / "banana").mkdir(parents=True)
    (sdk / "rootfs" / "etc" / "banana" / "version").write_text("0.5.3.6\n")
    (sdk / "rootfs" / "etc" / "banana" / "board").write_text("rgds-plus\n")
    cc = sdk / "toolchain" / "bin" / "aarch64-buildroot-linux-gnu-gcc"
    cc.write_text(f'#!/bin/sh\nif [ "$1" = "-print-sysroot" ]; then echo "{sdk / "toolchain" / "sysroot"}"; exit 0; fi\nexec "{clang}" --target=aarch64-linux-gnu "$@"\n')
    cc.chmod(0o755)
    (sdk / "toolchain.cmake").write_text(
        f'set(CMAKE_C_COMPILER "{cc}")\n'
        f'set(CMAKE_SYSROOT "{sdk / "toolchain" / "sysroot"}")\n'
        f'set(RG64_GRAPHICS_INCLUDE "{sdk / "headers"}" CACHE PATH "" FORCE)\n'
        f'set(RG64_SDL_INCLUDE "{sdk / "headers" / "SDL2"}" CACHE PATH "" FORCE)\n'
    )
    (sdk / "provenance.txt").write_text(
        f"BananaOS RG DS Plus v0.5.3.6; Buildroot 2026.02.3\n"
        f"{RELEASE_HASHES['0.5.3.6']}  /downloads/banana-rgds-plus-0.5.3.6.update.tar\n"
        f"dfb47eee874eef9e8a7fc042eee4e0a183f444b6bcde6a82fef8f009918389c9  /downloads/aarch64--glibc--stable-2025.08-1.tar.xz\n"
        f"592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6  /downloads/mesa-25.0.7.tar.xz\n"
        f"5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165  /downloads/SDL2-2.32.10.tar.gz\n"
    )

    def verify_sdk(sdk_path, gate_recipe, historical=False, downloads=None):
        return {"release": "0.5.3.6", "board": "rgds-plus", "provenance_sha256": sha((sdk_path / "provenance.txt").read_bytes())}

    # Create two independent workspaces with identical converted trees.
    def make_workspace(ws):
        tree = ws / "conversion" / "tree"
        (tree / "port" / "src" / "gfx").mkdir(parents=True)
        (tree / "port" / "include").mkdir(parents=True)
        (tree / "include").mkdir(parents=True)
        (tree / "src").mkdir(parents=True)
        (tree / "port" / "include" / "shared.h").write_text("#define SHARED_CONST 42\n")
        (tree / "port" / "src" / "a.c").write_text('#include "shared.h"\nint fn_a(void) { return SHARED_CONST; }\n')
        (tree / "port" / "src" / "b.c").write_text(
            "typedef union { struct { unsigned w0,w1; } words; unsigned long force; } Gfx;\n"
            "extern unsigned tgt;\n"
            "Gfx dl[] = {{0xDA000000u, rgds_static_word_record(&tgt, 1)}};\n"
            "unsigned tgt = 7;\n"
        )
        (tree / "port" / "src" / "diag_only.c").write_text("int broken_diag(void) { return UNDEFINED_SYM; }\n")
        # Fake git-free conversion workspace hooks for unit testing source_build.prepare_objects
        return tree

    ws1 = root / "ws1"
    ws2 = root / "ws2"
    t1 = make_workspace(ws1)
    t2 = make_workspace(ws2)

    orig_checked = flow.checked
    orig_convert = flow.convert
    orig_snapshot = flow.snapshot
    orig_tree_oid = flow.tree_oid

    fake_tree = "a" * 40
    fake_lock = {"detected": {"capabilities": ["gbi.f3dex2"]}}
    fake_report = {"converted_tree": fake_tree, "rule_order": ["gbi.packet-layout@2"]}
    flow.checked = lambda game, workspace: ({"source": {"commit": "b" * 40}}, None, fake_lock, None)
    flow.convert = lambda game, workspace: fake_report
    flow.snapshot = lambda tree: b"snap"
    flow.tree_oid = lambda snap: fake_tree

    try:
        sel = {
            "schema": 1,
            "converted_tree": fake_tree,
            "units": {
                "port/src/a.c": {"state": "include", "source_blob": link.blob((t1 / "port/src/a.c").read_bytes())},
                "port/src/b.c": {"state": "include", "source_blob": link.blob((t1 / "port/src/b.c").read_bytes())},
                "port/src/diag_only.c": {"state": "exclude", "source_blob": link.blob((t1 / "port/src/diag_only.c").read_bytes()), "reason": "diagnostic only"},
            },
        }
        sel_path = root / "selection.json"
        sel_path.write_text(json.dumps(sel))

        # Reject placing approved objects inside diagnostic build-probe/.
        rejected(lambda: source_build.prepare_objects(
            "oot-reference", ws1, sdk, sel_path, verify_sdk,
            destination=ws1 / "build-probe" / "0.5.3.6",
        ))

        cache_dir = root / "shared-cache"
        r1 = source_build.prepare_objects(
            "oot-reference", ws1, sdk, sel_path, verify_sdk,
            destination=root / "out1", cache_dir=cache_dir, jobs=2,
        )
        assert r1["kind"] == "approved-objects" and r1["object_class"] == "approved"
        assert r1["diagnostic_objects_separated"] is True
        assert r1["cache"]["misses"] == 2 and r1["cache"]["hits"] == 0
        assert r1["static_records_total"] == 1
        assert r1["units"]["port/src/b.c"]["preprocessed_sha256"] != r1["units"]["port/src/b.c"]["lowered_sha256"]

        # Second build reuses both cached objects.
        r2 = source_build.prepare_objects(
            "oot-reference", ws1, sdk, sel_path, verify_sdk,
            destination=root / "out2", cache_dir=cache_dir, jobs=2,
        )
        assert r2["cache"]["hits"] == 2 and r2["cache"]["misses"] == 0
        assert r1["units"] == r2["units"]

        # Independent workspace without shared cache produces identical units & ET_REL bytes.
        r3 = source_build.prepare_objects(
            "oot-reference", ws2, sdk, sel_path, verify_sdk,
            destination=root / "out3", cache_dir=None, jobs=2,
        )
        assert r3["cache"]["misses"] == 2 and r3["cache"]["hits"] == 0
        assert r1["units"] == r3["units"]
        for unit_name, row in r1["units"].items():
            obj_name = row["object"]
            assert (root / "out1" / "objects" / obj_name).read_bytes() == (root / "out2" / "objects" / obj_name).read_bytes() == (root / "out3" / "objects" / obj_name).read_bytes()

        # Link from approved object-preparation.json receipts across independent builds -> identical ET_EXEC ELF!
        ldflags = ["-nostdlib", "-static", "-fuse-ld=lld", "-Wl,-e,fn_a,--image-base=0x20000000"]
        l1 = link.link_from_preparation([clang, "--target=aarch64-linux-gnu"], root / "out1" / "object-preparation.json", root / "cand1.elf", ldflags)
        l3 = link.link_from_preparation([clang, "--target=aarch64-linux-gnu"], root / "out3" / "object-preparation.json", root / "cand3.elf", ldflags)
        assert l1["elf_sha256"] == l3["elf_sha256"]
        assert l1["elf_type"] == "ET_EXEC" and l1["pie"] is False and l1["gbi_32bit_address_compatible"] is True
        assert l1["static_records"] == l1["seal"]["records"] == 1

        # Reject linking from a diagnostic-probe receipt.
        diag_prep = root / "diag-prep.json"
        diag_prep.write_text(json.dumps({"schema": 1, "kind": "probe", "object_class": "diagnostic-probe", "diagnostic_objects_separated": False}))
        rejected(lambda: link.link_from_preparation([clang, "--target=aarch64-linux-gnu"], diag_prep, root / "bad-cand.elf", ldflags))
    finally:
        flow.checked = orig_checked
        flow.convert = orig_convert
        flow.snapshot = orig_snapshot
        flow.tree_oid = orig_tree_oid

print("P1.7.3 incremental object pipeline, diagnostic separation and reproducibility PASS")
