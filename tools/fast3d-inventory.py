#!/usr/bin/env python3
"""Inventory the pinned donor's static Fast3D startup shader table."""
import argparse
import csv
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys
from collections import Counter

BUILD = runpy.run_path(str(Path(__file__).with_name("miyoo64-port.py")))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("game")
    p.add_argument("donor", type=Path)
    p.add_argument("probe", type=Path)
    p.add_argument("--require-complete", action="store_true",
                   help="fail if any static startup shader is not convertible")
    a = p.parse_args()
    try:
        _, manifest, _ = BUILD["manifest"](a.game)
        selected = manifest["rgds64_candidate"]
        if selected["frontend"] != "fast3d-pc":
            raise ValueError("not a PC Fast3D recipe")
        source = "/".join([manifest["donor"]["subdirectory"], manifest["build"]["directory"],
                           selected["startup_shader_source"]])
        pin = manifest["donor"]["commit"]
        original = subprocess.check_output(["git", "-C", str(a.donor.resolve()),
                                            "show", pin + ":" + source], text=True)
        symbol = selected["startup_shader_table"]
        m = re.search(r"\b" + re.escape(symbol) + r"\s*\[\s*\]\s*=\s*\{([^}]*)\}", original)
        if not m:
            raise ValueError("pinned startup shader table not found")
        body = re.sub(r"/\*[\s\S]*?\*/|//[^\n]*", "", m[1])
        ids = [item.strip() for item in body.split(",") if item.strip()]
        if not ids or any(not re.fullmatch(r"0[xX][0-9a-fA-F]{1,8}", v) for v in ids):
            raise ValueError("startup shader table is not a list of literal IDs")
        raw = subprocess.check_output([str(a.probe.resolve(strict=True)), *ids], text=True)
        rows = list(csv.DictReader(raw.splitlines()))
        if len(rows) != len(ids) or any("result" not in row for row in rows):
            raise ValueError("probe returned an incomplete inventory")
        counts = Counter(row["result"] for row in rows)
        print(json.dumps({"game": a.game, "donor": pin, "source": source,
                          "startup_only": True, "counts": counts, "shaders": rows}, indent=2))
        return int(a.require_complete and counts["candidate"] != len(rows))
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as e:
        print(f"fast3d-inventory: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
