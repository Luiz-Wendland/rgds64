"""Actual AArch64 compile/link controls using public synthetic source only."""
from pathlib import Path
import shutil
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_link as link


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("invalid link accepted")


cc = [shutil.which("clang"), "--target=aarch64-linux-gnu"]
assert cc[0] and shutil.which("ld.lld") and shutil.which("readelf")
flags = ["-std=gnu11", "-O2", "-ffreestanding", "-fno-stack-protector"]
ldflags = ["-nostdlib", "-static", "-fuse-ld=lld", "-Wl,-e,entry"]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp).resolve()
    tree = root / "tree"
    tree.mkdir()
    (tree / "a.c").write_text("extern int transform(int); int entry(void) { return transform(17); }\n")
    (tree / "b.c").write_text("int transform(int x) { return x * 3 + 7; }\n")
    selection = {p.name: link.blob(p.read_bytes()) for p in tree.iterdir()}
    rows = link.compile_units(cc, tree, selection, root / "objects", flags)
    rows2 = link.compile_units(cc, tree, selection, root / "objects2", flags)
    assert rows == rows2
    a = link.link_objects(cc, root / "objects", rows, root / "a.elf", ldflags)
    b = link.link_objects(cc, root / "objects2", rows2, root / "b.elf", ldflags)
    assert a["elf_sha256"] == b["elf_sha256"] and not a["release_allowed"]
    assert a["object_count"] == 2 and a["static_records"] == 0
    rejected(lambda: link.compile_units(cc, tree, {"a.c": "0" * 40}, root / "bad", flags))
    assert not (root / "bad").exists()
    only = link.compile_units(cc, tree, {"a.c": selection["a.c"]}, root / "incomplete", flags)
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
print("AArch64 two-TU reproducible link and missing/digest/extra-object/audit rejection PASS")
