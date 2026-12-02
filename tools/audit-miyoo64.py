#!/usr/bin/env python3
"""Inventory Miyoo64 source boundaries before an AArch64/GPU port.

Reads source only. Does not fetch, build, run a game, or extract ROM assets.
Findings are lexical leads, not proof that a path is active on a target.
"""
import argparse
import json
import os
import re
from pathlib import Path

REFERENCE = "68202e05001b6acb6ba7a9ca5b88d3e769955161"

PORTS = {
    "sm64": {
        "root": "super-mario-64/port",
        "build": "Makefile",
        "api": "src/pc/gfx/gfx_rendering_api.h",
        "scan": ("src/hh", "src/pc/gfx", "kit/platform"),
    },
    "mk64": {
        "root": "mario-kart-64/base-psp",
        "build": "Makefile.handheld",
        "api": "src/port/gfx/gfx_rendering_api.h",
        "scan": ("src/port",),
    },
}

DIRECT = re.compile(r"\b(gfx_(?:soft|scegu)_[A-Za-z0-9_]+)\b")
ARM32 = re.compile(
    r"arm-linux-gnueabihf|armv7(?:ve|-a)?|cortex-a7\b|-mfpu(?:=|\b)"
    r"|-mfloat-abi(?:=|\b)|-marm\b|__arm__\b|\b(?:Miyoo|MIYOO)_SYSROOT\b"
)
PLATFORM = re.compile(r"\b(?:SDL_SetVideoMode|SDL_Flip|SDL_WM_SetCaption|FBIOPAN_DISPLAY|FBIOPUT_VSCREENINFO)\b")
CALLBACK = re.compile(r"\(\*\s*([A-Za-z_]\w*)\s*\)\s*\(([^;\n]*)\)\s*;")
SOURCE_SUFFIXES = {".c", ".h", ".cc", ".cpp", ".s", ".S"}


def read_source(path):
    return path.read_text(encoding="utf-8", errors="replace")


def scan_paths(base, spec):
    paths = {base / spec["build"], base / spec["api"]}
    for directory in spec["scan"]:
        for parent, dirs, files in os.walk(base / directory, followlinks=False):
            dirs[:] = sorted(d for d in dirs if not d.startswith("."))
            paths.update(
                Path(parent) / name for name in files
                if Path(name).suffix in SOURCE_SUFFIXES
            )
    return sorted(path for path in paths if not path.is_symlink())


def audit(checkout, game):
    spec = PORTS[game]
    base = checkout / spec["root"]
    build = base / spec["build"]
    api = base / spec["api"]
    for expected in (build, api, *(base / d for d in spec["scan"])):
        if not expected.exists():
            raise ValueError(f"missing donor path: {expected.relative_to(checkout)}")
    callbacks = {}
    for name, args in CALLBACK.findall(read_source(api)):
        callbacks.setdefault(name, []).append(" ".join(args.split()))
    findings = {"renderer_symbols": {}, "arm32": [], "miyoo_platform": []}
    count = 0
    for path in scan_paths(base, spec):
        relative = path.relative_to(checkout).as_posix()
        count += 1
        for number, line in enumerate(read_source(path).splitlines(), 1):
            for symbol in sorted(set(DIRECT.findall(line))):
                findings["renderer_symbols"].setdefault(symbol, []).append(
                    {"path": relative, "line": number}
                )
            for key, pattern in (("arm32", ARM32), ("miyoo_platform", PLATFORM)):
                if pattern.search(line):
                    findings[key].append({"path": relative, "line": number, "text": line.strip()})
    return {"api_header": api.relative_to(checkout).as_posix(),
            "callbacks": callbacks, "scanned_files": count, **findings}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path, help="local mr-finster/miyoo64 checkout")
    args = parser.parse_args()
    checkout = args.checkout.resolve()
    try:
        ports = {game: audit(checkout, game) for game in PORTS}
    except (OSError, ValueError) as exc:
        parser.exit(1, f"miyoo64 audit: {exc}\n")
    sm, mk = (ports[k]["callbacks"] for k in ("sm64", "mk64"))
    differences = {
        name: {"sm64": sm.get(name, []), "mk64": mk.get(name, [])}
        for name in sorted(sm.keys() | mk.keys()) if sm.get(name) != mk.get(name)
    }
    print(json.dumps({
        "reference_layout": REFERENCE, "checkout_revision_verified": False,
        "lexical_inventory_only": True, "callback_differences": differences,
        "ports": ports,
    }, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
