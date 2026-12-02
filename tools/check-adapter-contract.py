#!/usr/bin/env python3
"""Compile ABI assertions against pinned public donor headers, not replicas."""
import json
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FAMILY = json.loads((ROOT / "ports/miyoo64/handheld-family.json").read_text())
PIN = FAMILY["donor"]["commit"]

def source(donor, path):
    return subprocess.check_output(["git", "-C", str(donor), "show", f"{PIN}:{path}"])

def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: check-adapter-contract.py MIYOO64_CHECKOUT")
    donor = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        cases = [(g["id"], g["directory"] + "/" + g["graphics"] + "/gfx_rendering_api.h", True)
                 for g in FAMILY["games"]]
        cases.append(("sm64-pc", "super-mario-64/port/src/pc/gfx/gfx_rendering_api.h", False))
        for game, path, handheld in cases:
            (work / "donor.h").write_bytes(source(donor, path))
            signature = "void (*)(const uint8_t *,int,int" + (",unsigned int" if handheld else "") + ")"
            (work / "check.c").write_text(
                '#include "donor.h"\n'
                '#define TYPE(field,type) _Static_assert(__builtin_types_compatible_p(__typeof__(((struct GfxRenderingAPI*)0)->field),type),#field)\n'
                f'TYPE(upload_texture,{signature});\n'
                'TYPE(draw_triangles,void (*)(float *,size_t,size_t));\n'
                'TYPE(set_sampler_parameters,void (*)(int,bool,uint32_t,uint32_t));\n'
                'TYPE(set_zmode_decal,void (*)(bool));\n'
                'TYPE(set_viewport,void (*)(int,int,int,int));\n'
                'TYPE(set_scissor,void (*)(int,int,int,int));\n')
            cmd = [os.environ.get("CC", "cc"), "-std=c11", "-Werror", "-fsyntax-only"]
            if handheld:
                cmd += ["-DTARGET_HANDHELD"]
            subprocess.run(cmd + [str(work / "check.c")], check=True)
            print(f"{game}: pinned GfxRenderingAPI callback types verified")
    return 0

if __name__ == "__main__":
    sys.exit(main())
