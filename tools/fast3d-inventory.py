#!/usr/bin/env python3
"""Inventory the pinned SM64 PC startup shader table, not gameplay coverage."""
import csv
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import sys

def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: fast3d-inventory.py MIYOO64_CHECKOUT PROBE")
    family = json.loads((Path(__file__).resolve().parents[1] / "ports/miyoo64/handheld-family.json").read_text())
    pin = family["donor"]["commit"]
    path = "super-mario-64/port/src/pc/gfx/gfx_pc.c"
    original = subprocess.check_output(["git", "-C", sys.argv[1], "show", f"{pin}:{path}"], text=True)
    m = re.search(r"\bprecomp_shaders\s*\[\s*\]\s*=\s*\{([^}]*)\}", original)
    if not m:
        raise SystemExit("pinned startup shader table not found")
    body = re.sub(r"/\*[\s\S]*?\*/|//[^\n]*", "", m[1])
    ids = [item.strip() for item in body.split(",") if item.strip()]
    if not ids or any(not re.fullmatch(r"0[xX][0-9a-fA-F]{1,8}", v) for v in ids):
        raise SystemExit("startup shader table is not a list of literal IDs")
    rows = list(csv.DictReader(subprocess.check_output([str(Path(sys.argv[2]).resolve()), *ids], text=True).splitlines()))
    if len(rows) != len(ids) or any("result" not in row for row in rows):
        raise SystemExit("incomplete shader probe")
    print(json.dumps({"donor":pin,"source":path,"startup_only":True,
                      "counts":Counter(row["result"] for row in rows),"shaders":rows}, indent=2))
    return 0

if __name__ == "__main__":
    sys.exit(main())
