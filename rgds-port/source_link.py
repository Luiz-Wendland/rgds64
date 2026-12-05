"""P1.7 native object/link primitives. No donor Make, ROM generator or execution.

The caller must independently verify the source tree, SDK, selection and
public input provenance. A linked candidate is not a ROM-free release.
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import subprocess
import tempfile

HEX64 = re.compile(r"[0-9a-f]{64}")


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


def canonical_bytes(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True).encode("utf-8")


def compiler_identity(cc):
    """Fingerprint compiler binary, target machine, version output and prefix flags."""
    need(isinstance(cc, (list, tuple)) and len(cc) >= 1, "invalid compiler command")
    resolved = shutil.which(str(cc[0])) if not os.path.isabs(str(cc[0])) else str(cc[0])
    need(resolved is not None, "compiler not found: " + str(cc[0]))
    # Preserve multicall-wrapper argv[0] (e.g. Buildroot toolchain-wrapper).
    cc_invoked = Path(os.path.abspath(resolved))
    cc_real = cc_invoked.resolve(strict=True)
    need(cc_real.is_file() and os.access(cc_invoked, os.X_OK), "compiler is not executable: " + str(cc_invoked))
    machine = run([cc_invoked, "-dumpmachine"], cc_invoked.parent).decode(errors="replace").strip()
    version = run([cc_invoked, "--version"], cc_invoked.parent).decode(errors="replace").strip()
    return {
        "invoked_name": cc_invoked.name,
        "binary_sha256": sha(cc_real.read_bytes()),
        "machine": machine,
        "version": version,
        "prefix_args": [str(x) for x in cc[1:]],
    }


def build_context_digest(cc, flags, sdk_id=None, rules_id=None):
    """Bind compiler, flags, SDK identity and conversion rules into one digest."""
    return sha(canonical_bytes({
        "schema": 1,
        "compiler": compiler_identity(cc),
        "flags": [str(x) for x in flags],
        "sdk": sdk_id if sdk_id is not None else "none",
        "rules": rules_id if rules_id is not None else "none",
    }))


def default_jobs():
    """Bound compilation concurrency to available CPU cores and free RAM."""
    cpus = os.cpu_count() or 1
    mem_cap = cpus
    meminfo = Path("/proc/meminfo")
    if meminfo.is_file():
        for line in meminfo.read_text(errors="replace").splitlines():
            if line.startswith("MemAvailable:"):
                parts = line.split()
                if len(parts) >= 2 and parts[1].isdigit():
                    # Reserve ~1 GiB per concurrent compiler worker.
                    mem_cap = max(1, int(parts[1]) // (1024 * 1024))
                break
    return max(1, min(cpus, mem_cap, 8))


def _try_cache_hit(entry_dir, name, expected_blob, ctx_sha, tree, source, approved, soi):
    """Return (row, obj_bytes) if cached object and all dependency hashes still match."""
    receipt_path = entry_dir / "receipt.json"
    obj_path = entry_dir / "object.o"
    dep_path = entry_dir / "unit.d"
    for p in (receipt_path, obj_path, dep_path):
        if not p.is_file() or p.is_symlink():
            return None
    try:
        cached = json.loads(receipt_path.read_bytes())
        if not isinstance(cached, dict) or cached.get("schema") != 1:
            return None
        if cached.get("unit") != name or cached.get("source_blob") != expected_blob:
            return None
        if cached.get("context_sha256") != ctx_sha:
            return None
        obj_bytes = obj_path.read_bytes()
        elf_type(obj_bytes, 1)
        if sha(obj_bytes) != cached.get("sha256"):
            return None
        count = cached.get("static_records")
        if type(count) is not int or count < 0:
            return None
        if not (HEX64.fullmatch(cached.get("preprocessed_sha256", ""))
                and HEX64.fullmatch(cached.get("lowered_sha256", ""))):
            return None
        deps = soi.verify(dep_path, tree, source, approved)
        if deps != cached.get("dependencies"):
            return None
        soi.verify_manifest_entries(deps, approved, name)
    except (OSError, ValueError, KeyError, TypeError, json.JSONDecodeError):
        return None
    row = {
        "source_blob": expected_blob,
        "sha256": cached["sha256"],
        "static_records": count,
        "dependencies": deps,
        "preprocessed_sha256": cached["preprocessed_sha256"],
        "lowered_sha256": cached["lowered_sha256"],
    }
    return row, obj_bytes


def _store_cache_entry(cache_dir, unit_key, name, ctx_sha, row, obj_bytes, dep_bytes):
    """Atomically publish a verified compiled object and depfile into cache_dir."""
    entry_dir = cache_dir / unit_key
    with tempfile.TemporaryDirectory(prefix=".cache-tmp-", dir=cache_dir) as tmp:
        stage = Path(tmp) / "entry"
        stage.mkdir()
        (stage / "object.o").write_bytes(obj_bytes)
        (stage / "unit.d").write_bytes(dep_bytes)
        receipt = {
            "schema": 1,
            "unit": name,
            "source_blob": row["source_blob"],
            "context_sha256": ctx_sha,
            "sha256": row["sha256"],
            "static_records": row["static_records"],
            "dependencies": row["dependencies"],
            "preprocessed_sha256": row["preprocessed_sha256"],
            "lowered_sha256": row["lowered_sha256"],
        }
        (stage / "receipt.json").write_bytes(canonical_bytes(receipt))
        if entry_dir.exists() or entry_dir.is_symlink():
            shutil.rmtree(entry_dir, ignore_errors=True)
        try:
            stage.rename(entry_dir)
        except OSError:
            # Another worker populated the exact deterministic key concurrently.
            pass


def compile_units(cc, tree, selection, destination, flags, approved_inputs,
                  *, cache_dir=None, sdk_id=None, rules_id=None, stats=None, jobs=None):
    """Compile exact reviewed C sources; persist only a complete object set.

    flags are trusted, SDK-derived arguments, never copied from a receipt.
    The caller supplies approved hashes for the source, generated inputs and
    SDK headers; actual compiler dependencies are checked before publication.
    When cache_dir is supplied, objects are reused ONLY when source, headers,
    flags, compiler, SDK and rules are all verified equivalent.
    """
    import source_object_inputs
    tree = tree.resolve(strict=True)
    approved = source_object_inputs.roots(approved_inputs, tree)
    destination = destination.absolute()
    need(not destination.exists() and not destination.is_symlink(), "object destination already exists")
    need(bool(selection), "empty source selection")
    ctx_sha = build_context_digest(cc, flags, sdk_id=sdk_id, rules_id=rules_id)
    resolved_cache = None
    if cache_dir is not None:
        resolved_cache = Path(cache_dir).resolve()
        need(not resolved_cache.is_symlink(), "invalid object cache directory")
        resolved_cache.mkdir(parents=True, exist_ok=True)
    items = [(index, name, expected) for index, (name, expected) in enumerate(sorted(selection.items()))]
    worker_count = min(len(items), max(1, int(jobs)) if jobs is not None else default_jobs())

    def prepare_one(item, stage):
        index, name, expected = item
        source = regular(tree, name)
        need(name.endswith(".c") and blob(source.read_bytes()) == expected, "source blob differs: " + name)
        obj = "%05d.o" % index
        out_obj = stage.parent / "objects" / obj
        unit_key = None
        if resolved_cache is not None:
            unit_key = sha(canonical_bytes({
                "schema": 1,
                "unit": name,
                "source_blob": expected,
                "context_sha256": ctx_sha,
            }))
            hit = _try_cache_hit(resolved_cache / unit_key, name, expected, ctx_sha,
                                 tree, source, approved, source_object_inputs)
            if hit is not None:
                row, obj_bytes = hit
                out_obj.write_bytes(obj_bytes)
                row["object"] = obj
                return name, row, True

        tu_dir = stage / ("tu-%05d" % index)
        tu_dir.mkdir()
        dep = tu_dir / "unit.d"
        pre = run([*cc, *flags, "-E", "-P", "-MD", "-MF", dep, "-MT", "unit", name], tree)
        dependencies = source_object_inputs.verify(dep, tree, source, approved)
        preprocessed_sha256 = sha(pre)
        count = len(re.findall(rb"\brgds_static_word_record\s*\(", pre))
        if count:
            import source_static
            lowered, records = source_static.lower(pre.decode("utf-8"))
            need(records == count, "static marker count differs: " + name)
            pre = lowered.encode("utf-8")
        unit = tu_dir / "unit.i"
        unit.write_bytes(pre)
        run([*cc, *flags, "-fno-pie", "-fno-lto", "-c", unit, "-o", out_obj], tree)
        data = out_obj.read_bytes()
        elf_type(data, 1)
        need(dependencies == source_object_inputs.verify(dep, tree, source, approved),
             "compiler dependency changed during object preparation")
        row = {
            "source_blob": expected,
            "object": obj,
            "sha256": sha(data),
            "static_records": count,
            "dependencies": dependencies,
            "preprocessed_sha256": preprocessed_sha256,
            "lowered_sha256": sha(pre),
        }
        if resolved_cache is not None:
            _store_cache_entry(resolved_cache, unit_key, name, ctx_sha, row, data, dep.read_bytes())
        return name, row, False

    rows = {}
    reused_units = []
    compiled_units = []
    with tempfile.TemporaryDirectory(prefix=".rgds-objects-", dir=destination.parent) as tmp:
        stage = Path(tmp)
        output = stage / "objects"
        output.mkdir()
        work_stage = stage / "work"
        work_stage.mkdir()
        if worker_count == 1:
            results = [prepare_one(item, work_stage) for item in items]
        else:
            with ThreadPoolExecutor(max_workers=worker_count) as pool:
                results = list(pool.map(lambda it: prepare_one(it, work_stage), items))
        for name, row, is_hit in results:
            rows[name] = row
            if is_hit:
                reused_units.append(name)
            else:
                compiled_units.append(name)
        output.rename(destination)
    if stats is not None:
        stats.update({
            "context_sha256": ctx_sha,
            "hits": len(reused_units),
            "misses": len(compiled_units),
            "total": len(rows),
            "jobs": worker_count,
            "reused_units": reused_units,
            "compiled_units": compiled_units,
        })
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
        dyn = run(["readelf", "-dW", original], stage)
        need(not re.search(rb"\bPIE\b", dyn), "unexpected PIE flag in linked ELF")
        import source_static
        img = source_static.Image(data, 183)  # require non-PIE ET_EXEC and [0x10000000, 0x80000000) PT_LOAD placement
        need(all(source_static.LOW <= va and end <= source_static.HIGH for va, end, _, _, _ in img.loads),
             "PT_LOAD outside strict [0x10000000, 0x80000000) GBI address space")
        before = sha(data)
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
            "elf_type": "ET_EXEC", "pie": False, "gbi_32bit_address_compatible": True,
            "pt_load_bounds": {"min": source_static.LOW, "max": source_static.HIGH},
            "unsealed_sha256": before, "elf_sha256": sha(data), "seal": seal,
            "audit": checked, "rom_free_proven": False, "release_allowed": False,
            "scope": "native link primitive, not a title or release acceptance"}


def link_from_preparation(cc, preparation_path, destination, link_flags, audit=None):
    """Link an approved object-preparation.json receipt using link_objects."""
    prep_file = Path(preparation_path).resolve(strict=True)
    need(prep_file.is_file() and not prep_file.is_symlink(), "missing or symlinked preparation receipt")
    prep = json.loads(prep_file.read_bytes())
    need(isinstance(prep, dict) and prep.get("schema") == 1, "unsupported preparation receipt schema")
    need(prep.get("kind") == "approved-objects" and prep.get("object_class") == "approved",
         "preparation receipt is not approved objects")
    need(prep.get("diagnostic_objects_separated") is True, "diagnostic separation not attested")
    objects_dir = Path(prep["objects_dir"]).resolve(strict=True)
    need("build-probe" not in objects_dir.parts, "refusing to link from diagnostic build-probe directory")
    return link_objects(cc, objects_dir, prep["units"], destination, link_flags, audit=audit)
