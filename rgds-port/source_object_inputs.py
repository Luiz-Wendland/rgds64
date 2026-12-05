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
