#!/usr/bin/env python3
"""Prepare a pinned source port in a new private directory; build only on request."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import stat
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PORTS = ROOT / "ports" / "miyoo64"
TOOL_ENV = dict(os.environ, LC_ALL="C")
SDK_NAMES = {
    "CMAKE_C_COMPILER": "BANANA_CC",
    "RG64_GRAPHICS_INCLUDE": "BANANA_HEADERS",
    "RG64_SDL_LIBRARY": "BANANA_SDL",
    "RG64_GLES_LIBRARY": "BANANA_GLES",
}
PACKAGE_RECORD = ".rgds64-package.json"
PACKAGE_SCHEMA = 1
SHA256 = re.compile(r"[0-9a-f]{64}")
SDK_RECORD = re.compile(r'^set\(([A-Z0-9_]+) "([^"\r\n]+)"(?:\s[^\r\n]*)?\)$')


def run(*args, cwd=None):
    subprocess.run([str(a) for a in args], cwd=cwd, check=True)


def output(*args, cwd=None):
    return subprocess.check_output([str(a) for a in args], cwd=cwd, text=True, env=TOOL_ENV).strip()


def overlay_paths(cfg):
    for item in cfg.get("overlays", []):
        name = item["common"]
        dst = Path(item["target"])
        if not re.fullmatch(r"[A-Za-z0-9_.-]+", name) or name in (".", ".."):
            raise ValueError("overlay source must be a common filename")
        if dst.is_absolute() or not dst.parts or ".." in dst.parts:
            raise ValueError("overlay destination must stay inside donor source")
        yield ROOT / "ports" / "common" / name, dst


def stage_support(cfg):
    for name in cfg.get("stage_support", []):
        if (not re.fullmatch(r"[A-Za-z0-9_.-]+", name) or name in (".", "..")
                or name in cfg.get("stage", {}).values() or name == "state"):
            raise ValueError("invalid staged support filename")
        yield ROOT / "ports" / "common" / name


def manifest(game, profile="o2"):
    if not re.fullmatch(r"[a-z0-9-]+", game):
        raise ValueError("invalid game ID")
    path = PORTS / game / "port.json"
    raw = path.read_bytes()
    cfg = json.loads(raw)
    if cfg["schema"] != 1 or cfg["game"] != game or cfg["distribution"] != "source-and-patches-only":
        raise ValueError("unsupported manifest")
    identity = hashlib.sha256(raw)
    for name in cfg["patches"]:
        if Path(name).name != name:
            raise ValueError("patch path must be a recipe-local filename")
        identity.update((path.parent / name).read_bytes())
    for src, _ in overlay_paths(cfg):
        identity.update(src.read_bytes())
    for src in stage_support(cfg):
        identity.update(src.read_bytes())
    if "stage" in cfg:
        launcher = cfg["stage"]["launcher"]
        if Path(launcher).name != launcher:
            raise ValueError("launcher path must be a recipe-local filename")
        identity.update((path.parent / launcher).read_bytes())
    profiles = cfg["build"].get("optimization_profiles", ["o2"])
    if profile not in profiles or profile not in ("o2", "o3", "o2-lto", "o3-lto"):
        raise ValueError(f"unsupported optimization profile for {game}: {profile}")
    if profile != "o2":
        identity.update(b"\0optimization-profile=" + profile.encode("ascii"))
        cfg["build"]["make_variables"]["BANANA_OPT_PROFILE"] = profile
    return path.parent, cfg, identity.hexdigest()


def prepare(recipe, cfg, identity, donor, work):
    if work.exists() or work.is_relative_to(donor) or work.is_relative_to(ROOT):
        raise ValueError("work must be a new directory outside both checkouts")
    sha = cfg["donor"]["commit"]
    if not re.fullmatch(r"[0-9a-f]{40}", sha) or output("git", "-C", donor, "rev-parse", sha + "^{commit}") != sha:
        raise ValueError("pinned donor commit not available")
    subtree = cfg["donor"]["subdirectory"]
    if not re.fullmatch(r"[a-z0-9-]+", subtree):
        raise ValueError("invalid donor subdirectory")
    work.mkdir(mode=0o700, parents=False)
    tarfile = work / ".source.tar"
    with tarfile.open("wb") as tar:
        subprocess.run(["git", "-C", str(donor), "archive", sha, subtree],
                       stdout=tar, check=True)
    try:
        run("tar", "-xf", tarfile, "-C", work)
        for name in cfg["patches"]:
            run("git", "apply", "--check", recipe / name, cwd=work)
            run("git", "apply", recipe / name, cwd=work)
        for src, name in overlay_paths(cfg):
            root = (work / subtree).resolve()
            dst = root / name
            if not dst.resolve().is_relative_to(root) or dst.exists() or dst.is_symlink():
                raise ValueError("overlay destination would escape or replace donor source")
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dst)
    finally:
        tarfile.unlink(missing_ok=True)
    (work / ".rgds64-port.json").write_text(json.dumps(
        {"game": cfg["game"], "donor_commit": sha, "recipe_sha256": identity}, indent=2) + "\n")
    print("Prepared", work / subtree)


def sdk_arguments(sdk):
    result = {}
    for line in (sdk / "toolchain.cmake").read_text().splitlines():
        m = SDK_RECORD.fullmatch(line)
        if m and m[1] in SDK_NAMES:
            # Bootlin's compiler name is a symlink to a multicall wrapper.
            # Check the resolved location without replacing argv[0]'s tool name.
            p = Path(os.path.abspath(m[2]))
            if not p.resolve(strict=True).is_relative_to(sdk) or not re.fullmatch(r"[/A-Za-z0-9_.+:-]+", str(p)):
                raise ValueError(f"SDK path outside SDK or incompatible with donor Makefile: {p}")
            result[SDK_NAMES[m[1]]] = str(p)
    if set(result) != set(SDK_NAMES.values()):
        raise ValueError("incomplete release-derived SDK config")
    cc = Path(result["BANANA_CC"])
    if not output(cc, "-dumpmachine").startswith("aarch64"):
        raise ValueError("compiler is not AArch64")
    for suffix in ("as", "objcopy", "objdump", "g++"):
        tool = cc.with_name(cc.name.removesuffix("gcc") + suffix)
        if not os.access(tool, os.X_OK):
            raise ValueError(f"missing cross tool: {tool}")
        result["BANANA_" + ("CXX" if suffix == "g++" else suffix.upper())] = str(tool)
    hdr = Path(result["BANANA_HEADERS"])
    for name in ("SDL2/SDL.h", "GLES3/gl3.h"):
        if not (hdr / name).is_file():
            raise ValueError(f"SDK missing {name}")
    for lib in (result["BANANA_SDL"], result["BANANA_GLES"]):
        if "AArch64" not in output("readelf", "-h", lib):
            raise ValueError(f"non-AArch64 library: {lib}")
    roots = {sdk / "rootfs/lib", sdk / "rootfs/usr/lib",
             Path(result["BANANA_SDL"]).parent, Path(result["BANANA_GLES"]).parent}
    result["BANANA_LINK_PATHS"] = " ".join(f"-Wl,-rpath-link,{x}" for x in sorted(roots))
    return result


def checked_work(cfg, identity, work):
    state = json.loads((work / ".rgds64-port.json").read_text())
    if state != {"game": cfg["game"], "donor_commit": cfg["donor"]["commit"],
                 "recipe_sha256": identity}:
        raise ValueError("worktree recipe differs; prepare a fresh directory")
    return work / cfg["donor"]["subdirectory"]


def preflight(cfg, identity, work, sdk, compiler, headers):
    source = checked_work(cfg, identity, work)
    build = cfg["build"]
    cwd = source / build["directory"]
    probe = build["preflight"]
    if sdk:
        params = sdk_arguments(sdk)
        compiler = Path(params["BANANA_CC"])
        headers = Path(params["BANANA_HEADERS"])
    elif not compiler or not headers:
        raise ValueError("provide --sdk or both --compiler and --headers")
    compiler, headers = Path(os.path.abspath(compiler)), headers.resolve(strict=True)
    if not output(compiler, "-dumpmachine").startswith("aarch64"):
        raise ValueError("preflight compiler is not AArch64")
    for name in ("SDL2/SDL.h", "GLES3/gl3.h"):
        if not (headers / name).is_file():
            raise ValueError(f"preflight headers missing {name}")
    with tempfile.TemporaryDirectory(prefix="miyoo64-preflight-") as tmp:
        for idx, relative in enumerate(probe["sources"]):
            path = (cwd / relative).resolve(strict=True)
            if not path.is_relative_to(cwd) or path.suffix != ".c":
                raise ValueError("invalid preflight source path")
            obj = Path(tmp) / f"{idx}.o"
            run(compiler, *probe["flags"], "-I" + str(headers),
                "-c", relative, "-o", obj, cwd=cwd)
            if "AArch64" not in output("readelf", "-h", obj):
                raise ValueError(f"unexpected object ABI: {relative}")
    print("AArch64 compile-only preflight passed:", len(probe["sources"]), "C units. No game link.")


def audit_aarch64_runtime(binary, rootfs):
    """Validate the loader and DT_NEEDED closure, without running target code."""
    rootfs = rootfs.resolve(strict=True)
    libdirs = (rootfs / "lib", rootfs / "usr/lib")
    needed_pattern = re.compile(r"\(NEEDED\).*?\[([^\]]+)\]")
    interpreter_pattern = re.compile(r"Requesting program interpreter: ([^\]]+)")

    def inside_rootfs(guest_path):
        # Absolute symlinks inside an extracted rootfs are guest-relative.
        parts = list(guest_path.parts[1:])
        resolved = []
        redirects = 0
        while parts:
            name, *parts = parts
            if name == "..":
                if not resolved:
                    raise ValueError(f"SDK runtime path escapes rootfs: {guest_path}")
                resolved.pop()
                continue
            candidate = rootfs.joinpath(*resolved, name)
            if candidate.is_symlink():
                redirects += 1
                if redirects > 40:
                    raise ValueError(f"SDK runtime symlink loop: {guest_path}")
                target = candidate.readlink()
                if target.is_absolute():
                    resolved.clear()
                parts = list(target.parts[1:] if target.is_absolute() else target.parts) + parts
            else:
                resolved.append(name)
        return rootfs.joinpath(*resolved)

    program_headers = output("readelf", "-lW", binary)
    interpreter = interpreter_pattern.search(program_headers)
    if not interpreter or interpreter[1] != "/lib/ld-linux-aarch64.so.1":
        raise ValueError("expected the BananaOS AArch64 Linux interpreter")
    pending = [binary, inside_rootfs(Path(interpreter[1]))]
    seen = set()
    while pending:
        path = pending.pop()
        if path in seen:
            continue
        seen.add(path)
        elf = output("readelf", "-hW", path)
        if not re.search(r"Class:\s+ELF64\b", elf) or not re.search(r"Machine:\s+AArch64\b", elf):
            raise ValueError(f"runtime dependency is not AArch64 ELF64: {path}")
        dynamic = output("readelf", "-dW", path)
        if "(RPATH)" in dynamic or "(RUNPATH)" in dynamic:
            raise ValueError(f"unexpected RPATH/RUNPATH in runtime: {path}")
        for name in needed_pattern.findall(dynamic):
            if not re.fullmatch(r"[A-Za-z0-9_+.-]+", name) or name in (".", ".."):
                raise ValueError(f"invalid runtime library name: {name}")
            choices = [inside_rootfs(Path("/") / directory.relative_to(rootfs) / name)
                       for directory in libdirs]
            lib = next((candidate for candidate in choices if candidate.is_file()), None)
            if lib is None:
                raise ValueError(f"runtime library missing from BananaOS rootfs: {name} ({path.name})")
            pending.append(lib)
    return {"interpreter": interpreter[1], "library_count": len(seen - {binary}),
            "libraries": sorted(str(p.relative_to(rootfs)) for p in seen - {binary})}


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def write_json(path, data):
    with tempfile.NamedTemporaryFile("w", prefix=".rgds-tmp-", dir=path.parent,
                                     delete=False) as f:
        tmp = Path(f.name)
        try:
            json.dump(data, f, indent=2, sort_keys=True)
            f.write("\n")
            f.close()
            tmp.replace(path)
        finally:
            tmp.unlink(missing_ok=True)


def contained(root, relative):
    path = root / relative
    if not path.resolve().is_relative_to(root.resolve()):
        raise ValueError(f"recipe path escapes its private root: {relative}")
    return path


def validate_elf(binary):
    """Check a runnable AArch64 ELF, without executing it."""
    if not stat.S_ISREG(binary.lstat().st_mode):
        raise ValueError("runtime executable must be a regular file")
    header = output("readelf", "-hW", binary)
    if (not re.search(r"Class:\s+ELF64\b", header)
            or not re.search(r"Machine:\s+AArch64\b", header)
            or not re.search(r"Type:\s+(?:EXEC|DYN)\b", header)):
        raise ValueError("output is not an AArch64 ELF64 executable")
    dynamic = output("readelf", "-dW", binary)
    if "(RPATH)" in dynamic or "(RUNPATH)" in dynamic:
        raise ValueError("build unexpectedly embeds a library search path")


def build_root(cfg, identity, work):
    source = checked_work(cfg, identity, work)
    contained(work, source.relative_to(work))
    return contained(source, cfg["build"]["directory"])


def stage_entries(recipe_dir, cfg):
    layout = cfg["stage"]
    if set(layout) != {"launcher", "directory", "binary_name"}:
        raise ValueError("unknown staging layout")
    names = tuple(layout.values())
    if (len(set(names)) != len(names) or
            any(not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", name)
                or name == "state" for name in names)):
        raise ValueError("invalid staging name")
    launcher = Path(layout["launcher"])
    entry = Path(layout["directory"])
    files = {launcher: (recipe_dir / launcher, True),
             entry / layout["binary_name"]: (None, True)}
    for support in stage_support(cfg):
        relative = entry / support.name
        if relative in files:
            raise ValueError("duplicate package file")
        files[relative] = (support, False)
    return entry, files


def validate_build_receipt(cfg, identity, receipt):
    if not isinstance(receipt, dict) or set(receipt) != {
        "schema", "game", "donor_commit", "recipe_sha256", "binary_sha256",
        "compiler_target", "sdk_provenance_sha256", "runtime"
    } or (receipt.get("schema"), receipt.get("game"), receipt.get("donor_commit"),
          receipt.get("recipe_sha256")) != (PACKAGE_SCHEMA, cfg["game"],
                                          cfg["donor"]["commit"], identity):
        raise ValueError("build receipt differs; rebuild using this recipe")
    for key in ("binary_sha256", "sdk_provenance_sha256"):
        if not isinstance(receipt[key], str) or not SHA256.fullmatch(receipt[key]):
            raise ValueError(f"invalid {key} in build receipt")
    machine = receipt["compiler_target"]
    if not isinstance(machine, str) or not re.fullmatch(r"aarch64[A-Za-z0-9_.-]*", machine):
        raise ValueError("invalid compiler target in build receipt")
    audit = receipt["runtime"]
    if cfg["build"].get("audit_aarch64_runtime"):
        if (not isinstance(audit, dict) or set(audit) != {"interpreter", "library_count", "libraries"} or
                audit["interpreter"] != "/lib/ld-linux-aarch64.so.1" or
                not isinstance(audit["libraries"], list) or
                audit["library_count"] != len(audit["libraries"]) or not audit["libraries"]):
            raise ValueError("missing BananaOS dependency audit")
        if (any(not isinstance(item, str) or not re.fullmatch(
                r"(?:[A-Za-z0-9_+.-]+/)*[A-Za-z0-9_+.-]+", item) or
                any(part in ("..", ".") for part in item.split("/"))
                for item in audit["libraries"]) or
                audit["libraries"] != sorted(set(audit["libraries"]))):
            raise ValueError("invalid runtime library inventory")
    elif audit is not None:
        raise ValueError("unexpected BananaOS dependency audit")


def build(cfg, identity, work, sdk, jobs):
    cwd = build_root(cfg, identity, work)
    src = work / cfg["donor"]["subdirectory"]
    recipe = cfg["build"]
    if recipe["kind"] != "make-bananaos":
        raise ValueError("unimplemented build driver")
    # Never let a failed build leave a previously valid receipt.
    build_record = work / ".rgds64-build.json"
    build_record.unlink(missing_ok=True)
    rom = contained(src, cfg["private_input"]["path"])
    if not rom.is_file() or rom.stat().st_size != cfg["private_input"]["bytes"]:
        raise ValueError(f"provide your own matching ROM at {rom}")
    if hashlib.sha1(rom.read_bytes()).hexdigest() != cfg["private_input"]["sha1"]:
        raise ValueError("ROM does not match the pinned version")
    if not (cwd / "assets.json").is_file():
        raise ValueError(f"missing donor data: restore in the private tree with {shlex.join(['sh', str(src / 'tools/decomp_data.sh')])}")
    params = sdk_arguments(sdk) | recipe["make_variables"]
    provenance = digest(sdk / "provenance.txt")
    binary = contained(cwd, recipe["target"])
    binary.unlink(missing_ok=True)  # require a fresh link, retain intermediate objects
    run("make", f"-j{jobs}", *(f"{k}={v}" for k, v in params.items()), cwd=cwd)
    if binary.parent.resolve() != binary.resolve().parent or not binary.resolve().is_relative_to(cwd.resolve()):
        raise ValueError("linked executable path escaped the private build")
    validate_elf(binary)
    audit = None
    if recipe.get("audit_aarch64_runtime"):
        audit = audit_aarch64_runtime(binary, sdk / "rootfs")
        print(f"BananaOS ELF runtime verified: {audit['library_count']} AArch64 libraries.")
    receipt = {"schema": PACKAGE_SCHEMA, "game": cfg["game"], "donor_commit": cfg["donor"]["commit"],
               "recipe_sha256": identity, "binary_sha256": digest(binary),
               "compiler_target": output(params["BANANA_CC"], "-dumpmachine"),
               "sdk_provenance_sha256": provenance, "runtime": audit}
    validate_build_receipt(cfg, identity, receipt)
    write_json(build_record, receipt)
    print("Private local output (do not distribute):", binary)


def checked_receipt(cfg, identity, work):
    cwd = build_root(cfg, identity, work)
    master = work / ".rgds64-build.json"
    if not stat.S_ISREG(master.lstat().st_mode):
        raise ValueError("build receipt must be a regular file")
    receipt = json.loads(master.read_text())
    validate_build_receipt(cfg, identity, receipt)
    binary = contained(cwd, cfg["build"]["target"])
    validate_elf(binary)
    if digest(binary) != receipt["binary_sha256"]:
        raise ValueError("binary does not match this recipe's build receipt")
    return receipt, binary


def verify_package(recipe_dir, cfg, identity, package, sdk=None, work=None):
    entry, files = stage_entries(recipe_dir, cfg)
    provenance = package / PACKAGE_RECORD
    if (not package.is_dir() or package.is_symlink() or
            not (package / entry).is_dir() or (package / entry).is_symlink()):
        raise ValueError("package and entry must be ordinary directories")
    expected = {Path(PACKAGE_RECORD), entry, *files}
    actual = {child.relative_to(package) for folder in (package, package / entry)
              for child in folder.iterdir()}
    if actual != expected:
        raise ValueError("pristine package layout differs (unexpected or missing files)")
    if not stat.S_ISREG(provenance.lstat().st_mode):
        raise ValueError("package provenance must be a regular file")
    record = json.loads(provenance.read_text())
    if not isinstance(record, dict) or set(record) != {"schema", "distribution", "build", "files"} or (
            record.get("schema"), record.get("distribution")) != (PACKAGE_SCHEMA, "private-local"):
        raise ValueError("unsupported private package format")
    receipt = record["build"]
    validate_build_receipt(cfg, identity, receipt)
    if work is not None and receipt != checked_receipt(cfg, identity, work)[0]:
        raise ValueError("staged build provenance does not match the private worktree")
    binary = None
    inventory = {}
    for relative, (source, executable) in files.items():
        path = package / relative
        mode = path.lstat().st_mode
        if not stat.S_ISREG(mode) or (executable and not mode & stat.S_IXUSR):
            raise ValueError(f"invalid file type or executable mode: {relative}")
        checksum = digest(path)
        if checksum != (digest(source) if source is not None else receipt["binary_sha256"]):
            raise ValueError(f"checksum mismatch: {relative}")
        inventory[relative.as_posix()] = checksum
        if source is None:
            binary = path
    if inventory != record["files"]:
        raise ValueError("staged file inventory does not match provenance")
    validate_elf(binary)
    if sdk is not None:
        if digest(sdk / "provenance.txt") != receipt["sdk_provenance_sha256"]:
            raise ValueError("SDK provenance does not match the package")
        if receipt["runtime"] is not None and audit_aarch64_runtime(binary, sdk / "rootfs") != receipt["runtime"]:
            raise ValueError("SDK runtime inventory does not match the package")


def stage(recipe_dir, cfg, identity, work, output_dir):
    if (output_dir.exists() or output_dir.is_relative_to(ROOT) or
            output_dir.is_relative_to(work) or work.is_relative_to(output_dir)):
        raise ValueError("private staging needs a new directory outside RGDS64 and the worktree")
    receipt, binary = checked_receipt(cfg, identity, work)
    entry, files = stage_entries(recipe_dir, cfg)
    output_dir.mkdir(mode=0o700)
    try:
        (output_dir / entry).mkdir(mode=0o700)
        inventory = {}
        for relative, (source, executable) in files.items():
            target = output_dir / relative
            shutil.copyfile(source if source is not None else binary, target)
            target.chmod(0o700 if executable else 0o600)
            inventory[relative.as_posix()] = digest(target)
        write_json(output_dir / PACKAGE_RECORD,
                   {"schema": PACKAGE_SCHEMA, "distribution": "private-local",
                    "build": receipt, "files": inventory})
        verify_package(recipe_dir, cfg, identity, output_dir)
    except (Exception, KeyboardInterrupt):
        shutil.rmtree(output_dir)
        raise
    print("Verified private Ports package. Do not upload/share:", output_dir)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--profile", choices=("o2", "o3", "o2-lto", "o3-lto"), default="o2",
                    help="prepare/build/stage/verify with the same isolated optimization profile")
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("prepare")
    p.add_argument("game")
    p.add_argument("donor", type=Path)
    p.add_argument("work", type=Path)
    b = sub.add_parser("build")
    b.add_argument("game")
    b.add_argument("work", type=Path)
    b.add_argument("sdk", type=Path)
    b.add_argument("--jobs", type=int, default=4)
    probe = sub.add_parser("preflight")
    probe.add_argument("game")
    probe.add_argument("work", type=Path)
    probe.add_argument("--sdk", type=Path)
    probe.add_argument("--compiler", type=Path)
    probe.add_argument("--headers", type=Path)
    x = sub.add_parser("stage")
    x.add_argument("game")
    x.add_argument("work", type=Path)
    x.add_argument("output", type=Path)
    v = sub.add_parser("verify", help="verify a pristine staged BananaOS package")
    v.add_argument("game")
    v.add_argument("package", type=Path)
    v.add_argument("--sdk", type=Path, help="also verify the recorded SDK and library closure")
    v.add_argument("--work", type=Path, help="also verify against the private build receipt and ELF")
    args = ap.parse_args()
    try:
        recipe, cfg, identity = manifest(args.game, args.profile)
        if args.command == "prepare":
            prepare(recipe, cfg, identity, args.donor.resolve(), args.work.resolve())
        elif args.command == "preflight":
            if args.sdk and (args.compiler or args.headers):
                raise ValueError("use either --sdk or --compiler/--headers")
            preflight(cfg, identity, args.work.resolve(),
                      args.sdk.resolve() if args.sdk else None, args.compiler, args.headers)
        elif args.command == "stage":
            stage(recipe, cfg, identity, args.work.resolve(), args.output.resolve())
        elif args.command == "verify":
            verify_package(recipe, cfg, identity, args.package.absolute(),
                           args.sdk.resolve() if args.sdk else None,
                           args.work.resolve() if args.work else None)
            print("Pristine BananaOS package verified. No target execution attempted.")
        else:
            if args.jobs < 1:
                raise ValueError("--jobs must be positive")
            build(cfg, identity, args.work.resolve(), args.sdk.resolve(), args.jobs)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        print(f"miyoo64-port: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
