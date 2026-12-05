"""P1.7 native object/link primitives. No donor Make, ROM generator or execution.

The caller must independently verify the source tree, SDK, selection and
public input provenance. A linked candidate is not a ROM-free release.
"""
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import tempfile


def need(ok, message):
    if not ok:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()


def elf_type(data, kind):
    need(len(data) >= 64 and data[:7] == b"\x7fELF\x02\x01\x01" and
         struct.unpack_from("<HH", data, 16) == (kind, 183), "expected little-endian AArch64 ELF type " + str(kind))


def run(argv, cwd):
    proc = subprocess.run([str(x) for x in argv], cwd=cwd, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, timeout=180,
                          env=dict(os.environ, LC_ALL="C", SOURCE_DATE_EPOCH="0"))
    need(proc.returncode == 0, "native tool failed: " + proc.stderr.decode(errors="replace")[-12000:])
    return proc.stdout


def regular(root, name):
    p = PurePosixPath(name)
    need(p.as_posix() == name and re.fullmatch(r"[A-Za-z0-9_.+-]+(?:/[A-Za-z0-9_.+-]+)*", name)
         and ".." not in p.parts, "unsafe input path: " + name)
    file = root / name
    need(file.is_file() and file.resolve() == file and not file.is_symlink(), "missing or symlinked input: " + name)
    return file


def compile_units(cc, tree, selection, destination, flags, approved_inputs):
    """Compile exact reviewed C sources; persist only a complete object set.

    flags are trusted, SDK-derived arguments, never copied from a receipt.
    The caller supplies approved hashes for the source, generated inputs and
    SDK headers; actual compiler dependencies are checked before publication.
    """
    import source_object_inputs
    tree = tree.resolve(strict=True)
    approved = source_object_inputs.roots(approved_inputs, tree)
    destination = destination.absolute()
    need(not destination.exists() and not destination.is_symlink(), "object destination already exists")
    need(bool(selection), "empty source selection")
    rows = {}
    with tempfile.TemporaryDirectory(prefix=".rgds-objects-", dir=destination.parent) as tmp:
        stage = Path(tmp)
        output = stage / "objects"
        output.mkdir()
        for index, (name, expected) in enumerate(sorted(selection.items())):
            source = regular(tree, name)
            need(name.endswith(".c") and blob(source.read_bytes()) == expected, "source blob differs: " + name)
            dep = stage / "unit.d"
            pre = run([*cc, *flags, "-E", "-P", "-MD", "-MF", dep, "-MT", "unit", name], tree)
            dependencies = source_object_inputs.verify(dep, tree, source, approved)
            preprocessed_sha256 = sha(pre)
            count = len(re.findall(rb"\brgds_static_word_record\s*\(", pre))
            if count:
                import source_static
                lowered, records = source_static.lower(pre.decode("utf-8"))
                need(records == count, "static marker count differs: " + name)
                pre = lowered.encode("utf-8")
            unit = stage / "unit.i"
            unit.write_bytes(pre)
            obj = "%05d.o" % index
            run([*cc, *flags, "-fno-pie", "-fno-lto", "-c", unit, "-o", output / obj], tree)
            data = (output / obj).read_bytes()
            elf_type(data, 1)
            need(dependencies == source_object_inputs.verify(dep, tree, source, approved), "compiler dependency changed during object preparation")
            rows[name] = {"source_blob": expected, "object": obj, "sha256": sha(data), "static_records": count,
                          "dependencies": dependencies, "preprocessed_sha256": preprocessed_sha256, "lowered_sha256": sha(pre)}
        output.rename(destination)
    return rows


def link_objects(cc, objects, rows, destination, link_flags, audit=None):
    """Link all and only reviewed object receipts, seal GBI, audit before publication.

    link_flags must come from a reviewed build policy (not donor LD scripts or
    arbitrary receipt flags). audit is the caller's final ELF/VROM/SDK gate.
    """
    objects = objects.resolve(strict=True)
    destination = destination.absolute()
    need(not destination.exists() and not destination.is_symlink(), "ELF destination already exists")
    need(bool(rows), "empty object selection")
    names = [r["object"] for r in rows.values()]
    need(len(set(names)) == len(names) and set(names) == {p.name for p in objects.iterdir()}, "object set differs from receipts")
    total = 0
    inputs = []
    for source, row in sorted(rows.items()):
        name = row["object"]
        need(re.fullmatch(r"[0-9]{5}\.o", name), "invalid object filename")
        path = regular(objects, name)
        data = path.read_bytes()
        elf_type(data, 1)
        need(sha(data) == row["sha256"], "object digest differs: " + source)
        count = row["static_records"]
        need(type(count) is int and count >= 0, "invalid static record count")
        total += count
        inputs.append(path)
    with tempfile.TemporaryDirectory(prefix=".rgds-link-", dir=destination.parent) as tmp:
        stage = Path(tmp)
        original = stage / "unsealed.elf"
        run([*cc, "-no-pie", "-fno-lto", "-Wl,--no-undefined,-z,defs,--fatal-warnings,--build-id=none",
             *inputs, *link_flags, "-o", original], stage)
        data = original.read_bytes()
        elf_type(data, 2)
        before = sha(data)
        import source_static
        source_static.Image(data, 183)  # require low PT_LOAD placement even without markers
        if total:
            data, seal = source_static.patch_bytes(data, 183, total)
        else:
            # Zero markers is legitimate only if no relocation records survived.
            sections = run(["readelf", "-SW", original], stage)
            need(b".rgds_addr_fixups" not in sections, "unexpected static relocation section")
            seal = {"records": 0}
        final = stage / "candidate.elf"
        final.write_bytes(data)
        final.chmod(0o755)
        elf_type(data, 2)
        checked = audit(final) if audit else None
        need(final.read_bytes() == data, "ELF changed during audit")
        final.rename(destination)
    return {"schema": 1, "object_count": len(inputs), "static_records": total,
            "unsealed_sha256": before, "elf_sha256": sha(data), "seal": seal,
            "audit": checked, "rom_free_proven": False, "release_allowed": False,
            "scope": "native link primitive, not a title or release acceptance"}
