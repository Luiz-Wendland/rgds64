"""Verify actual compiler dependencies against approved input hashes.

The caller supplies read-only roots and approved file digests from the locked
source tree, public generated metadata and verified SDK. No auto-trust of
headers discovered by the compiler; no build-time network access is needed.
"""
import hashlib
from pathlib import Path, PurePosixPath
import re
import shlex


def need(ok, msg):
    if not ok:
        raise ValueError(msg)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def roots(approved, tree):
    need(isinstance(approved, dict) and "source" in approved, "approved source input root required")
    result = {}
    for name, (root, files) in sorted(approved.items()):
        need(re.fullmatch(r"[a-z][a-z0-9_-]*", name), "invalid input root name")
        path = Path(root).resolve(strict=True)
        need(path.is_dir() and isinstance(files, dict), "invalid input root")
        for rel, sha in files.items():
            p = PurePosixPath(rel)
            need(not p.is_absolute() and p.as_posix() == rel and all(x not in (".", "..") for x in p.parts)
                 and re.fullmatch(r"[0-9a-f]{64}", sha), "invalid approved input record")
        for old, _ in result.values():
            need(not (path.is_relative_to(old) or old.is_relative_to(path)), "overlapping approved input roots")
        result[name] = (path, dict(files))
    need(result["source"][0] == tree.resolve(), "approved source root differs")
    return result


def verify(depfile, tree, source, approved):
    text = depfile.read_text().replace("\\\n", " ")
    need(text.startswith("unit:"), "unexpected dependency target")
    result = {}
    paths = []
    for raw in shlex.split(text[5:]):
        p = Path(raw)
        if not p.is_absolute():
            p = tree / p
        path = p.resolve(strict=True)
        need(path.is_file(), "non-file compiler dependency: " + raw)
        owners = [(name, root, files) for name, (root, files) in approved.items() if path.is_relative_to(root)]
        need(len(owners) == 1, "unapproved compiler dependency: " + raw)
        name, root, files = owners[0]
        rel = path.relative_to(root).as_posix()
        sha = digest(path)
        need(files.get(rel) == sha, "unapproved or changed compiler dependency: " + name + ":" + rel)
        key = name + ":" + rel
        result[key] = sha
        paths.append(path)
    need(source.resolve(strict=True) in paths, "compiler omitted selected source from dependencies")
    return dict(sorted(result.items()))


def manifest(root, include_file=None):
    """Build a read-only SHA-256 manifest of regular files under root."""
    root = Path(root).resolve(strict=True)
    need(root.is_dir() and not root.is_symlink(), "invalid manifest root")
    files = {}
    for path in sorted(root.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        rel = path.relative_to(root)
        if include_file is not None and not include_file(rel.parts):
            continue
        files[rel.as_posix()] = digest(path)
    return (root, files)


def sdk_inputs(sdk):
    """Build approved SHA-256 manifests for SDK graphics/SDL and toolchain headers."""
    sdk = Path(sdk).resolve(strict=True)
    return {
        "sdk_headers": manifest(sdk / "headers"),
        "sdk_toolchain": manifest(
            sdk / "toolchain",
            include_file=lambda parts: any(p in ("include", "include-fixed") for p in parts),
        ),
    }


def verify_manifest_entries(dependencies, approved, unit_name=None):
    """Verify every recorded dependency key/digest against current approved roots."""
    need(isinstance(dependencies, dict) and bool(dependencies), "empty cached dependency manifest")
    if unit_name is not None:
        need(("source:" + unit_name) in dependencies, "cached dependencies omit selected source")
    for key, expected_sha in dependencies.items():
        need(isinstance(key, str) and ":" in key and re.fullmatch(r"[0-9a-f]{64}", expected_sha or ""),
             "invalid cached dependency entry")
        name, rel = key.split(":", 1)
        need(name in approved, "unapproved dependency root: " + name)
        root, files = approved[name]
        p = PurePosixPath(rel)
        need(not p.is_absolute() and p.as_posix() == rel and all(x not in (".", "..") for x in p.parts),
             "unsafe cached dependency path: " + rel)
        need(files.get(rel) == expected_sha, "approved manifest changed for dependency: " + key)
        path = (root / p).resolve(strict=True)
        need(path.is_file() and not path.is_symlink() and path.is_relative_to(root),
             "missing or escaping cached dependency: " + key)
        need(digest(path) == expected_sha, "cached dependency bytes changed on disk: " + key)
    return True
