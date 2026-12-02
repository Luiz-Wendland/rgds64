#!/usr/bin/env python3
"""Pinned source recipe for private native ARM64 OoT, no ROM downloads."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
RECIPE = json.loads((ROOT/"ports/oot/port.json").read_text())


def git(path, *args):
    return subprocess.check_output(["git", "-C", str(path), *args], text=True).strip()


def check(path, pin):
    if git(path, "rev-parse", "HEAD") != pin or git(path, "status", "--porcelain", "--untracked-files=no"):
        raise ValueError(f"{path.name}: expected clean pinned checkout {pin}")


def call(port, script, *args):
    subprocess.run([sys.executable, str(port/"tools"/script), *map(str, args)], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("action", choices=("preflight", "build", "verify"))
    for name in ("port", "oot", "renderer", "sdk", "deps", "rom",
                 "base-cart", "audio", "local-package", "out", "reuse-from"):
        p.add_argument("--"+name, type=Path)
    p.add_argument("--jobs", type=int, default=6)
    a = p.parse_args()
    for key,val in vars(a).items():
        if isinstance(val,Path):
            setattr(a,key,val.resolve())
    required = ("port","out") if a.action=="verify" else (
        "port","oot","renderer","sdk","deps","rom","base_cart","audio","local_package","out")
    if any(getattr(a,n) is None for n in required) or not 1<=a.jobs<=32:
        p.error("missing required private paths or invalid job count")
    check(a.port, RECIPE["port"]["commit"])
    if a.action != "verify":
        check(a.oot, RECIPE["decomp"]["commit"])
        check(a.renderer, RECIPE["renderer"]["commit"])
        args = [a.oot, "--profile", RECIPE["build"]["profile"], "--diagnostic",
                "--native-clean", "--renderer-source", a.renderer, "--sdk", a.sdk,
                "--deps", a.deps, "--rom", a.rom, "--base-cart", a.base_cart,
                "--audio", a.audio, "--local-package", a.local_package,
                "--out", a.out, "--jobs", a.jobs]
        if a.reuse_from:
            args += ["--reuse-asset-inputs",a.reuse_from/"asset-objects",
                     "--reuse-game-inputs",a.reuse_from/"game-objects",
                     "--reuse-cart",a.reuse_from/"native-cart"]
        if a.action=="preflight":
            call(a.port,"oot-arm64-build.py",*args,"--check-only")
            return 0
        call(a.port,"oot-arm64-build.py",*args)
    package = a.out/RECIPE["stage"]["directory"]
    call(a.port,"oot-arm64-stage.py","--verify-package",package)
    receipt=json.loads((package/"native-provenance.json").read_text())
    if (receipt.get("port")!=RECIPE["port"]["commit"] or
            receipt.get("renderer")!=RECIPE["renderer"]["commit"] or
            receipt.get("profile")!=RECIPE["build"]["profile"] or
            not receipt.get("diagnostic") or receipt.get("assets_certified") is not False or
            receipt.get("booted") is not False):
        raise ValueError("wrong diagnostic package provenance")
    print("Verified native-clean diagnostic package; gameplay remains unverified.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        print("OoT native recipe:",exc,file=sys.stderr)
        sys.exit(1)
