#!/usr/bin/env python3
"""Build and stage the native MK64 BananaOS experiment locally (never upload)."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy

import shutil

import subprocess
import sys

BASE = runpy.run_path(str(Path(__file__).with_name("miyoo64-port.py")))
ROM_SHA1 = "579c48e211ae952530ffc8738709f078d5dd215e"
ROM_BYTES = 12582912
ENTRY = "mk64-arm64-exp"


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def run(*a, cwd):
    subprocess.run(a, cwd=cwd, env=dict(os.environ, LC_ALL="C"), check=True)


def verify_binary(sdk, elf):
    h, p, d = (BASE["output"]("readelf", arg, elf) for arg in ("-hW", "-lW", "-dW"))
    if "ELF64" not in h or "AArch64" not in h or "/lib/ld-linux-aarch64.so.1" not in p:
        raise ValueError("not a BananaOS AArch64 executable")
    if "(RPATH)" in d or "(RUNPATH)" in d:
        raise ValueError("build includes a host runtime search path")
    if "libSDL2-2.0.so.0" not in d or "libGLESv2.so.2" not in d:
        raise ValueError("missing BananaOS SDL2/GLES dependencies")
    toolchain = sdk / "toolchain.cmake"
    if not toolchain.is_file():
        raise ValueError("missing BananaOS SDK")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("work", type=Path)
    ap.add_argument("sdk", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--jobs", type=int, default=2)
    args = ap.parse_args()
    if not 1 <= args.jobs <= 8:
        raise ValueError("use 1..8 workers")
    os.umask(0o077)
    work, sdk, out = (x.resolve() for x in (args.work, args.sdk, args.output))
    if out.exists() or out.is_relative_to(BASE["ROOT"]) or out.is_relative_to(work):
        raise ValueError("stage a new private directory outside the source and build trees")
    recipe, cfg, identity = BASE["manifest"]("mk64")
    root = BASE["checked_work"](cfg, identity, work) / "base-psp"
    rom = root / "baserom.us.z64"
    with rom.open("rb") as f:
        if rom.stat().st_size != ROM_BYTES or hashlib.file_digest(f, "sha1").hexdigest() != ROM_SHA1:
            raise ValueError("provide the matching private Mario Kart 64 USA .z64")
    torch = root / "tools/torch/cmake-build-release/torch"
    if not os.access(torch, os.X_OK):
        raise ValueError("build pinned Torch with its host toolchain first")
    run("make", "-C", "tools", f"-j{args.jobs}", "mio0", "n64graphics", "tkmk00", cwd=root)
    run(sys.executable, "extract_assets.py", "us", cwd=root)
    run(str(torch), "code", str(rom), cwd=root)
    run(str(torch), "header", str(rom), cwd=root)
    run(str(torch), "modding", "export", str(rom), cwd=root)
    tool = BASE["sdk_arguments"](sdk)
    make = ("make", "-f", "Makefile.handheld", f"-j{args.jobs}", "PLAT=bananaos",
            "BANANA_PRIVATE_BUILD=1", *(f"{k}={v}" for k, v in tool.items()))
    run(*make, "assets-recipes", cwd=root)
    # Re-emit against this ELF's fresh link stamp, not a stale wire-format v1 file.
    run(*make, "-W", "tools/handheld/recipes_bananaos.json", "build/bananaos/recipes.bin", cwd=root)
    src = root / "build/bananaos"
    elf, recipes = src / "mk64", src / "recipes.bin"
    verify_binary(sdk, elf)
    with recipes.open("rb") as f:
        head = f.read(8)
    if head != b"MK64RCP2":
        raise ValueError("refusing to stage missing or non-ARM64 asset recipes")
    out.mkdir(mode=0o700)
    entry = out / ENTRY
    entry.mkdir()
    files = {
        "MK64-ARM64-Experimental.sh": recipe / "MK64-ARM64-Experimental.sh",
        f"{ENTRY}/mk64": elf,
        f"{ENTRY}/recipes.bin": recipes,
        f"{ENTRY}/rgds-panels.sh": BASE["ROOT"] / "ports/common/rgds-panels.sh",
        f"{ENTRY}/banana-benchmark-onexec.sh": BASE["ROOT"] / "tools/banana-benchmark-onexec.sh",
        f"{ENTRY}/banana-sample.sh": BASE["ROOT"] / "tools/banana-sample.sh",
    }
    for name, source in files.items():
        shutil.copy2(source, out / name)
    (out / "SHA256SUMS.json").write_text(json.dumps(
        {"recipe_sha256": identity, "files": {name: sha(out / name) for name in files}},
        indent=2) + "\n")
    print("Private package staged. Place your own USA ROM next to mk64 for the first run.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(f"mk64-private: {exc}")
