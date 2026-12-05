"""Actual AArch64 compile/link controls using public synthetic source only."""
from pathlib import Path
import shutil
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_link as link
import source_static
import struct


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("invalid link accepted")


cc = [shutil.which("clang"), "--target=aarch64-linux-gnu"]
assert cc[0] and shutil.which("ld.lld") and shutil.which("readelf")
def approved(tree):
    return {"source": (tree, {p.relative_to(tree).as_posix(): link.sha(p.read_bytes()) for p in tree.rglob("*") if p.is_file()})}


flags = ["-std=gnu11", "-O2", "-ffreestanding", "-fno-stack-protector"]
ldflags = ["-nostdlib", "-static", "-fuse-ld=lld", "-Wl,-e,entry,--image-base=0x20000000"]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp).resolve()
    tree = root / "tree"
    tree.mkdir()
    (tree / "a.c").write_text("extern int transform(int); int entry(void) { return transform(17); }\n")
    (tree / "b.c").write_text("int transform(int x) { return x * 3 + 7; }\n")
    selection = {p.name: link.blob(p.read_bytes()) for p in tree.iterdir()}
    rows = link.compile_units(cc, tree, selection, root / "objects", flags, approved(tree))
    rows2 = link.compile_units(cc, tree, selection, root / "objects2", flags, approved(tree))
    assert rows == rows2
    a = link.link_objects(cc, root / "objects", rows, root / "a.elf", ldflags)
    b = link.link_objects(cc, root / "objects2", rows2, root / "b.elf", ldflags)
    assert a["elf_sha256"] == b["elf_sha256"] and not a["release_allowed"]
    assert a["object_count"] == 2 and a["static_records"] == 0
    rejected(lambda: link.compile_units(cc, tree, {"a.c": "0" * 40}, root / "bad", flags, approved(tree)))
    assert not (root / "bad").exists()
    only = link.compile_units(cc, tree, {"a.c": selection["a.c"]}, root / "incomplete", flags, approved(tree))
    rejected(lambda: link.link_objects(cc, root / "incomplete", only, root / "missing.elf", ldflags))
    assert not (root / "missing.elf").exists()
    rejected(lambda: link.link_objects(cc, root / "objects", {"a.c": rows["a.c"]}, root / "extra.elf", ldflags))
    obj = root / "objects" / rows["a.c"]["object"]
    obj.write_bytes(obj.read_bytes() + b"changed")
    rejected(lambda: link.link_objects(cc, root / "objects", rows, root / "changed.elf", ldflags))
    def fail(_):
        raise ValueError("VROM/ABI audit rejected")
    rejected(lambda: link.link_objects(cc, root / "objects2", rows2, root / "audit.elf", ldflags, fail))
    assert not (root / "audit.elf").exists()
    # Headers actually used by the compiler must be explicitly approved.
    (tree / "config.h").write_text("#define VALUE 17\n")
    (tree / "a.c").write_text('#include "config.h"\nint entry(void) { return VALUE; }\n')
    selected = {"a.c": link.blob((tree / "a.c").read_bytes())}
    manifest = approved(tree)
    inputs = link.compile_units(cc, tree, selected, root / "with-header", flags, manifest)
    assert set(inputs["a.c"]["dependencies"]) == {"source:a.c", "source:config.h"}
    (tree / "config.h").write_text("#define VALUE 18\n")
    rejected(lambda: link.compile_units(cc, tree, selected, root / "changed-header", flags, manifest))
    assert not (root / "changed-header").exists()
    manifest = approved(tree)
    manifest["source"][1].pop("config.h")
    rejected(lambda: link.compile_units(cc, tree, selected, root / "missing-header-approval", flags, manifest))
    (root / "outside.h").write_text("#define OUTSIDE 1\n")
    (tree / "a.c").write_text('#include "../outside.h"\nint entry(void) { return OUTSIDE; }\n')
    selected = {"a.c": link.blob((tree / "a.c").read_bytes())}
    rejected(lambda: link.compile_units(cc, tree, selected, root / "outside", flags, approved(tree)))
    (tree / "config.h").unlink()
    # Exercise actual static lower/seal across two objects, not just a single probe.
    (tree / "a.c").write_text("typedef union { struct { unsigned w0,w1; } words; unsigned long force; } Gfx;\nextern unsigned target; Gfx commands[] = {{0xDA000000u, rgds_static_word_record(&target,1)}}; int entry(void) { return commands[0].words.w1 != 0; }\n")
    (tree / "b.c").write_text("unsigned target = 42; typedef union { struct { unsigned w0,w1; } words; unsigned long force; } Gfx; Gfx other[] = {{0xDB000000u, rgds_static_word_record(0x12345678u,2)}};\n")
    selection = {p.name: link.blob(p.read_bytes()) for p in tree.iterdir()}
    rows = link.compile_units(cc, tree, selection, root / "marked", flags, approved(tree))
    assert sum(r["static_records"] for r in rows.values()) == 2
    marked = link.link_objects(cc, root / "marked", rows, root / "marked.elf", ldflags)
    assert marked["static_records"] == marked["seal"]["records"] == 2
    img = source_static.Image((root / "marked.elf").read_bytes(), 183)
    section = next(s for s in img.sections if s[0] == source_static.SECTION)
    observed = {}
    for i in range(2):
        site, value, kind, reserved = struct.unpack_from("<QQII", img.data, section[4] + i * 24)
        assert not reserved and struct.unpack_from("<I", img.data, img.file_word(site))[0] == value
        observed[kind] = value
    assert img.mapped(observed[1]) and observed[2] == 0x12345678
    rows["a.c"]["static_records"] = 0
    rejected(lambda: link.link_objects(cc, root / "marked", rows, root / "wrong-count.elf", ldflags))
    rows["b.c"]["static_records"] = 0
    rejected(lambda: link.link_objects(cc, root / "marked", rows, root / "hidden-records.elf", ldflags))
print("AArch64 two-TU reproducible link and missing/digest/extra-object/audit rejection PASS")
