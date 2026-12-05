#!/usr/bin/env python3
"""rgds-port: pinned source conversion and SDK/ELF/package gates; never executes donor game code."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tools"))
from rgds_sdk import RELEASE_HASHES, sdk_paths, sdk_release
import source_flow
import source_build
import source_runtime

HEX = re.compile(r"[0-9a-f]{64}")
NEEDED = re.compile(r"\(NEEDED\).*?\[([^\]]+)\]")
LOADER = "/lib/ld-linux-aarch64.so.1"
ARCHIVES = {
    "aarch64--glibc--stable-2025.08-1.tar.xz": "dfb47eee874eef9e8a7fc042eee4e0a183f444b6bcde6a82fef8f009918389c9",
    "mesa-25.0.7.tar.xz": "592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6",
    "SDL2-2.32.10.tar.gz": "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165",
}
KEYS = ("CMAKE_C_COMPILER", "CMAKE_SYSROOT", "RG64_GRAPHICS_INCLUDE",
        "RG64_EGL_LIBRARY", "RG64_GLES_LIBRARY", "RG64_SDL_INCLUDE", "RG64_SDL_LIBRARY")
KINDS = ("probe", "rom-assisted", "rom-free-candidate")
MAX_ZIP = 512 * 1024 * 1024

def require(ok, reason):
    if not ok:
        raise ValueError(reason)

def sha(path):
    with Path(path).open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()

def sha_bytes(data):
    return hashlib.sha256(data).hexdigest()

def unique_pairs(pairs):
    out = {}
    for k, v in pairs:
        require(k not in out, "duplicate JSON field: " + k)
        out[k] = v
    return out

def parse(data):
    return json.loads(data, object_pairs_hook=unique_pairs)

def regular(p):
    require(stat.S_ISREG(p.lstat().st_mode), "not a regular file: " + str(p))
    return p

def output(*args):
    return subprocess.check_output([str(a) for a in args], text=True,
                                   env=dict(os.environ, LC_ALL="C"), stderr=subprocess.PIPE)

def recipe(game):
    require(re.fullmatch(r"[a-z0-9-]+", game), "invalid game")
    path = ROOT / "recipes" / (game + ".json")
    r = parse(path.read_bytes())
    require(r["schema"] == 1 and r["game"] == game, "unsupported recipe")
    raw = (path.parent / r["source"]["recipe_file"]).read_bytes()
    blob = hashlib.sha1(("blob %d\0" % len(raw)).encode() + raw).hexdigest()
    require(blob == r["source"]["recipe_blob"], "pinned upstream recipe changed")
    upstream = parse(raw)
    require(upstream["game"] == game, "upstream recipe game mismatch")
    r["donor_commit"] = upstream["donor"]["commit"]
    r["recipe_sha256"] = sha(path)
    return r

def guest(root, name):
    """Resolve guest absolute symlinks inside rootfs, never through host /lib."""
    require(name.startswith("/"), "expected absolute guest path")
    todo = list(PurePosixPath(name).parts[1:])
    done = []
    redirects = 0
    while todo:
        part = todo.pop(0)
        if part == "..":
            require(done, "rootfs symlink escapes")
            done.pop()
            continue
        if part == ".":
            continue
        p = root.joinpath(*done, part)
        if p.is_symlink():
            redirects += 1
            require(redirects <= 40, "rootfs symlink loop")
            target = p.readlink()
            if target.is_absolute():
                done = []
            todo = list(target.parts[1:] if target.is_absolute() else target.parts) + todo
        else:
            done.append(part)
    return root.joinpath(*done)

def registered_sdk_policy():
    """Build SDK selection is independent of the firmware acceptance matrix."""
    return {"sdk":{"selection":"registered"}}

def sdk_check(sdk, r, historical=False, downloads=None):
    sdk = sdk.resolve(strict=True)
    version = sdk_release(sdk)
    registered = r["sdk"].get("selection") == "registered"
    expected = version if registered else r["sdk"]["target"]
    require(version in RELEASE_HASHES, "unregistered SDK release")
    require(registered or version == expected or (historical and version in r["sdk"]["historical"]),
            "SDK release differs from pinned legacy build recipe; historical comparison requires --historical")
    root = sdk / "rootfs"
    require(root.is_dir() and not root.is_symlink(), "missing ordinary rootfs")
    for path, value in (("/etc/banana/version", version), ("/etc/banana/board", "rgds-plus")):
        require(guest(root, path).read_text().strip() == value, "SDK board/release mismatch: " + path)
    paths = sdk_paths(sdk, KEYS, make_safe=True)
    require(Path(output(paths["CMAKE_C_COMPILER"], "-print-sysroot").strip()).resolve()
            == paths["CMAKE_SYSROOT"].resolve(), "compiler sysroot differs from SDK config")
    for key in ("CMAKE_SYSROOT", "RG64_GRAPHICS_INCLUDE", "RG64_SDL_INCLUDE"):
        require(paths[key].is_dir(), "SDK directory missing: " + key)
    provenance = sdk / "provenance.txt"
    lines = provenance.read_text().splitlines()
    dso_digests = {}
    for key, soname in (("RG64_EGL_LIBRARY", "libEGL.so.1"),
                        ("RG64_GLES_LIBRARY", "libGLESv2.so.2"),
                        ("RG64_SDL_LIBRARY", "libSDL2-2.0.so.0")):
        p = paths[key].resolve()
        require(p.is_relative_to(root) and p.is_file(), "SDK DSO outside firmware rootfs: " + key)
        elf_header(p)
        require(re.findall(r"\(SONAME\).*?\[([^\]]+)\]", output("readelf", "-dW", p)) == [soname],
                "SDK DSO SONAME mismatch: " + key)
        matches = [line.split(None, 1)[0] for line in lines
                   if len(line.split(None, 1)) == 2 and
                   Path(line.split(None, 1)[1].lstrip("*")).name == p.name]
        if matches or version == expected:
            require(matches == [sha(p)], "SDK DSO digest mismatch: " + key)
            dso_digests[soname] = matches[0]
    pins = dict(ARCHIVES, **{"banana-rgds-plus-" + version + ".update.tar": RELEASE_HASHES[version]})
    for filename, digest in pins.items():
        matches = [line.split(None, 1)[0] for line in lines
                   if len(line.split(None, 1)) == 2 and
                   Path(line.split(None, 1)[1].lstrip("*")).name == filename]
        require(matches == [digest], "SDK archive provenance mismatch: " + filename)
        if downloads is not None:
            require(sha(regular(downloads / filename)) == digest, "SDK archive bytes mismatch: " + filename)
    return {"release": version, "board": "rgds-plus", "provenance_sha256": sha(provenance),
            "archive_hashes_checked": downloads is not None, "historical": version != expected,
            "selection": "registered" if registered else "legacy-recipe",
            "dso_provenance_digests_checked": dso_digests,
            "scope": "pinned provenance and installed SDK paths; not a signed rootfs attestation"}

def elf_header(p):
    h = output("readelf", "-hW", regular(p))
    require(re.search(r"Class:\s+ELF64\b", h) and re.search(r"Machine:\s+AArch64\b", h)
            and "little endian" in h, "not little-endian AArch64 ELF64: " + str(p))
    return h

def version_info(p):
    text = output("readelf", "-VW", p)
    mode = None
    provider = None
    definitions, requirements = set(), {}
    for line in text.splitlines():
        if "Version definition section" in line:
            mode = "def"
        elif "Version needs section" in line:
            mode = "need"
            provider = None
        elif "Version symbols section" in line:
            mode = None
        if mode == "need":
            match = re.search(r"\bFile:\s+(\S+)", line)
            if match:
                provider = match[1]
            match = re.search(r"\bName:\s+(\S+)", line)
            if match:
                require(provider, "malformed ELF version requirements")
                requirements.setdefault(provider, set()).add(match[1])
        elif mode == "def":
            match = re.search(r"\bName:\s+(\S+)", line)
            if match:
                definitions.add(match[1])
    return definitions, requirements

def elf_check(binary, sdk, required=()):
    binary = binary.absolute()
    root = sdk.resolve(strict=True) / "rootfs"
    require(re.search(r"Type:\s+(EXEC|DYN)\b", elf_header(binary)), "not an executable")
    headers = output("readelf", "-lW", binary)
    require(re.findall(r"Requesting program interpreter: ([^\]]+)", headers) == [LOADER],
            "unexpected or missing PT_INTERP")
    interp = guest(root, LOADER)
    regular(interp)
    def library(name):
        require(re.fullmatch(r"[A-Za-z0-9_+.-]+", name) and name not in (".", ".."),
                "unsafe DT_NEEDED: " + name)
        for folder in ("/lib/", "/usr/lib/"):
            p = guest(root, folder + name)
            if p.is_file():
                return p
        raise ValueError("missing firmware DSO: " + name)
    pending = [binary, interp]
    seen = {}
    while pending:
        p = pending.pop()
        if p in seen:
            continue
        elf_header(p)
        d = output("readelf", "-dW", p)
        require("(RPATH)" not in d and "(RUNPATH)" not in d, "RPATH/RUNPATH: " + str(p))
        names = NEEDED.findall(d)
        defs, needs = version_info(p)
        seen[p] = (names, defs, needs)
        pending.extend(library(name) for name in names)
    require(set(required).issubset(seen[binary][0]), "required game DT_NEEDED missing")
    checked = 0
    for p, (names, _, needs) in seen.items():
        for name, versions in needs.items():
            require(name in names, "version provider missing from DT_NEEDED: " + name)
            target = library(name)
            missing = versions - seen[target][1]
            require(not missing, "missing symbol version(s) in " + name + ": " + ", ".join(sorted(missing)))
            checked += len(versions)
    return {"sha256": sha(binary), "interpreter": LOADER, "needed": seen[binary][0],
            "firmware_libraries": sorted(str(p.relative_to(root)) for p in seen if p != binary),
            "version_requirements_checked": checked,
            "scope": "static ELF/DT_NEEDED/version-node audit; no dlopen, execution or payload proof"}

def zip_check(path, sdk, r, sdk_result):
    allowed = set(r["files"])
    legacy_name = ".rgds64-package.json"
    manifest_name = "RGDS-PORT.json"
    parents = {str(p) for n in allowed for p in PurePosixPath(n).parents if str(p) != "."}
    with zipfile.ZipFile(regular(path)) as z:
        files, seen = {}, set()
        total = 0
        for i in z.infolist():
            n = i.filename
            clean = n.rstrip("/") if i.is_dir() else n
            require(n == i.orig_filename and clean and "\\" not in clean and not clean.startswith("/")
                    and all(part not in ("", ".", "..") for part in clean.split("/"))
                    and not any(ord(c) < 32 for c in clean), "unsafe ZIP member: " + repr(n))
            require(clean.casefold() not in seen, "duplicate/case-colliding ZIP member: " + clean)
            seen.add(clean.casefold())
            mode = i.external_attr >> 16
            ftype = stat.S_IFMT(mode)
            require(not i.flag_bits & 1, "encrypted ZIP entry")
            if i.is_dir():
                require(clean in parents and ftype in (0, stat.S_IFDIR), "unexpected ZIP directory")
                continue
            require(ftype in (0, stat.S_IFREG), "nonregular ZIP member")
            require(clean in allowed | {manifest_name, legacy_name}, "unexpected ZIP file: " + clean)
            require(0 <= i.file_size <= MAX_ZIP, "oversized ZIP member")
            total += i.file_size
            require(total <= MAX_ZIP, "oversized expanded ZIP")
            if clean == r["elf"] or clean.endswith(".sh") and "/" not in clean:
                require(mode & stat.S_IXUSR, "missing executable permission: " + clean)
            files[clean] = i
        require(set(files) in (allowed | {legacy_name}, allowed | {manifest_name}),
                "missing files or ambiguous manifest")
        manifest = manifest_name if manifest_name in files else legacy_name
        require(files[manifest].file_size <= 1024 * 1024, "oversized manifest")
        m = parse(z.read(manifest))
        with tempfile.TemporaryDirectory(prefix="rgds-port-elf-") as td:
            elf = Path(td) / "game"
            hashes = {}
            for name in sorted(allowed):
                digest = hashlib.sha256()
                with z.open(files[name]) as f:
                    with (elf.open("wb") if name == r["elf"] else open(os.devnull, "wb")) as dst:
                        for chunk in iter(lambda: f.read(1024 * 1024), b""):
                            digest.update(chunk)
                            dst.write(chunk)
                hashes[name] = digest.hexdigest()
            require(m["files"] == hashes, "ZIP member digest mismatch")
            if manifest == legacy_name:
                b = m["build"]
                require(m["schema"] == 1 and m["distribution"] == "private-local"
                        and b["schema"] == 1 and HEX.fullmatch(b["recipe_sha256"])
                        and re.fullmatch(r"aarch64[A-Za-z0-9_.-]*", b["compiler_target"])
                        and b["game"] == r["game"] and b["donor_commit"] == r["donor_commit"]
                        and b["binary_sha256"] == hashes[r["elf"]]
                        and b["sdk_provenance_sha256"] == sdk_result["provenance_sha256"],
                        "legacy private build receipt mismatch")
                kind = "rom-assisted"
                source_identity = {"status": "legacy-receipt-unbound-to-source-commit",
                                   "legacy_recipe_sha256": b["recipe_sha256"]}
            else:
                kind = m["build_kind"]
                require(kind != "rom-free-candidate" or r["build_kind"] != "rom-assisted",
                        "known ROM-assisted recipe cannot declare a ROM-free candidate")
                require(m["schema"] == 1 and kind in KINDS and m["game"] == r["game"]
                        and m["source_commit"] == r["source"]["commit"]
                        and m["donor_commit"] == r["donor_commit"]
                        and m["recipe_sha256"] == r["recipe_sha256"]
                        and m["sdk_provenance_sha256"] == sdk_result["provenance_sha256"],
                        "package manifest identity mismatch")
                source_identity = {"status": "manifest-declared-not-build-attested",
                                   "source_commit": m["source_commit"]}
            checked = elf_check(elf, sdk, () if kind == "probe" else r["required_needed"])
    return {"sha256": sha(path), "build_kind": kind, "files": hashes, "elf": checked,
            "rom_free_proven": False, "release_allowed": False, "source_identity": source_identity,
            "scope": "exact allowlist and byte hashes; embedded payload/license/first boot not certified"}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    source_flow.add_commands(sub)
    p=sub.add_parser("build",help="explicitly link an ABI probe and diagnose a donor translation unit")
    p.add_argument("game")
    p.add_argument("--workspace",required=True,type=Path)
    p.add_argument("--sdk",required=True,type=Path)
    p.add_argument("--downloads",type=Path)
    p.add_argument("--probe",required=True,action="store_true",help="first milestone only; no full game link")
    p=sub.add_parser("prepare-objects",help="incrementally prepare provenance-verified AArch64 ET_REL objects")
    p.add_argument("game")
    p.add_argument("--workspace",required=True,type=Path)
    p.add_argument("--sdk",required=True,type=Path)
    p.add_argument("--selection",required=True,type=Path)
    p.add_argument("--output",type=Path)
    p.add_argument("--cache-dir",type=Path)
    p.add_argument("--downloads",type=Path)
    p.add_argument("--jobs",type=int)
    p.add_argument("--include-runtime",action="store_true")
    p.add_argument("--runtime-root",type=Path)
    p=sub.add_parser("prepare-runtime",help="incrementally prepare provenance-verified P2.1 shared runtime ET_REL objects")
    p.add_argument("--sdk",required=True,type=Path)
    p.add_argument("--output",required=True,type=Path)
    p.add_argument("--runtime-root",type=Path)
    p.add_argument("--cache-dir",type=Path)
    p.add_argument("--downloads",type=Path)
    p.add_argument("--jobs",type=int)
    p=sub.add_parser("link-objects",help="link approved prepared objects into a non-PIE AArch64 ET_EXEC ELF")
    p.add_argument("game")
    p.add_argument("--workspace",required=True,type=Path)
    p.add_argument("--sdk",required=True,type=Path)
    p.add_argument("--preparation",required=True,type=Path)
    p.add_argument("--output",type=Path)
    p.add_argument("--downloads",type=Path)
    p=sub.add_parser("compat",help="audit the same ELF against one or more registered firmware SDKs")
    p.add_argument("game")
    p.add_argument("--elf",required=True,type=Path)
    p.add_argument("--sdk",required=True,type=Path,action="append",help="repeat for each firmware rootfs")
    p.add_argument("--downloads",type=Path)
    p.add_argument("--kind",choices=KINDS,default="probe")
    for name in ("check", "verify"):
        p = sub.add_parser(name)
        p.add_argument("game")
        p.add_argument("--sdk", required=name=="verify", type=Path)
        p.add_argument("--downloads", type=Path)
        p.add_argument("--historical", action="store_true")
        p.add_argument("--zip", type=Path, required=name == "verify")
        if name == "check":
            p.add_argument("--workspace", type=Path)
            p.add_argument("--elf", type=Path)
            p.add_argument("--kind", choices=KINDS)
        p.add_argument("--report", type=Path)
    args = parser.parse_args()
    try:
        if args.command=="compat":
            require(re.fullmatch(r"[a-z0-9-]+",args.game),"invalid game")
            if (source_flow.CAT/"recipes"/(args.game+".json")).is_file():
                source_flow.read_recipe(args.game)
                require(args.kind=="probe","conversion-only recipe currently supports probes")
                needed=()
            else:
                r=recipe(args.game)
                require(args.kind!="rom-free-candidate" or r["build_kind"]!="rom-assisted",
                        "known ROM-assisted recipe cannot declare a ROM-free candidate")
                needed=() if args.kind=="probe" else r["required_needed"]
            elf_hash=sha(args.elf)
            results={}
            for sdk_path in args.sdk:
                try:
                    receipt=sdk_check(sdk_path,registered_sdk_policy(),False,args.downloads)
                    release=receipt["release"]
                except (OSError,ValueError,KeyError,subprocess.SubprocessError) as exc:
                    raise ValueError("invalid runtime SDK "+str(sdk_path)+": "+str(exc)) from exc
                require(release not in results,"duplicate runtime SDK release: "+release)
                try:
                    audit=elf_check(args.elf,sdk_path,needed)
                    require(audit["sha256"]==elf_hash,"ELF changed during compatibility audit")
                    results[release]={"static_abi":"PASS","sdk":receipt,"elf":audit,"hardware":"NOT RUN"}
                except (OSError,ValueError,KeyError,subprocess.SubprocessError) as exc:
                    results[release]={"static_abi":"FAIL","sdk":receipt,"reason":str(exc),"hardware":"NOT RUN"}
            require(sha(args.elf)==elf_hash,"ELF changed during compatibility audit")
            passed=all(x["static_abi"]=="PASS" for x in results.values())
            print(json.dumps({"schema":1,"game":args.game,"kind":args.kind,"elf_sha256":elf_hash,
                              "firmware_results":results,"all_static_abi_passed":passed,
                              "release_allowed":False,"rom_free_proven":False,
                              "scope":"same ELF, static ABI only; no hardware or package acceptance"},
                             indent=2,sort_keys=True))
            return 0 if passed else 1
        if args.command=="build":
            result=source_build.build(args.game,args.workspace.resolve(strict=True),
                                      args.sdk.resolve(strict=True),elf_check,sdk_check,args.downloads)
            print(json.dumps(result,indent=2,sort_keys=True))
            return 0
        if args.command=="prepare-objects":
            result=source_build.prepare_objects(
                args.game,args.workspace.resolve(strict=True),
                args.sdk.resolve(strict=True),args.selection.resolve(strict=True),
                sdk_check,destination=args.output,cache_dir=args.cache_dir,
                downloads=args.downloads,jobs=args.jobs,
                include_runtime=args.include_runtime,runtime_root=args.runtime_root)
            print(json.dumps(result,indent=2,sort_keys=True))
            return 0
        if args.command=="prepare-runtime":
            result=source_runtime.prepare_runtime(
                args.sdk.resolve(strict=True),sdk_check,args.output,
                runtime_root=args.runtime_root,cache_dir=args.cache_dir,
                downloads=args.downloads,jobs=args.jobs)
            print(json.dumps(result,indent=2,sort_keys=True))
            return 0
        if args.command=="link-objects":
            result=source_build.link_candidate(
                args.game,args.workspace.resolve(strict=True),
                args.sdk.resolve(strict=True),args.preparation.resolve(strict=True),
                elf_check,sdk_check,destination=args.output,downloads=args.downloads)
            print(json.dumps(result,indent=2,sort_keys=True))
            return 0
        if args.command in ("import", "convert") or (args.command=="check" and args.workspace):
            if args.command=="check":
                require(not any((args.sdk,args.elf,args.zip,args.downloads,args.historical,args.kind,args.report)), "source check and SDK/ELF/ZIP check are separate modes")
            print(json.dumps(source_flow.execute(args), indent=2, sort_keys=True))
            return 0
        require(args.sdk is not None, "provide --sdk for ABI/package check or --workspace for source check")
        conversion_recipe = source_flow.CAT / "recipes" / (args.game + ".json")
        if re.fullmatch(r"[a-z0-9-]+",args.game) and conversion_recipe.is_file():
            cr, rh = source_flow.read_recipe(args.game)
            require(args.command=="check" and args.elf and args.kind=="probe" and not args.zip,
                    "conversion-only recipe supports --elf --kind probe; no game packaging yet")
            r={"game":cr["game"],"source":cr["source"],"donor_commit":cr["source"]["commit"],
               "recipe_sha256":rh,"sdk":registered_sdk_policy()["sdk"],
               "build_kind":"probe","required_needed":[]}
        else:
            r = recipe(args.game)
        sdk = sdk_check(args.sdk, r, args.historical, args.downloads)
        result = {"schema": 1, "game": r["game"], "source_commit": r["source"]["commit"],
                  "donor_commit": r["donor_commit"], "recipe_sha256": r["recipe_sha256"],
                  "sdk": sdk, "release_allowed": False}
        if getattr(args, "elf", None):
            kind = args.kind or r["build_kind"]
            require(kind != "rom-free-candidate" or r["build_kind"] != "rom-assisted",
                    "known ROM-assisted recipe cannot declare a ROM-free candidate")
            result["elf"] = elf_check(args.elf, args.sdk, () if kind == "probe" else r["required_needed"])
            result["build_kind"] = kind
            result["rom_free_proven"] = False
        if args.zip:
            result["zip"] = zip_check(args.zip, args.sdk, r, sdk)
        text = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.report:
            with args.report.open("x") as f:
                f.write(text)
        print(text, end="")
        return 0
    except (OSError, ValueError, KeyError, TypeError, AttributeError, subprocess.SubprocessError,
            zipfile.BadZipFile, RuntimeError) as exc:
        print("rgds-port: " + str(exc), file=sys.stderr)
        return 1

if __name__ == "__main__":
    sys.exit(main())
