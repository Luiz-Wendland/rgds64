#!/usr/bin/env python3
"""Check pinned handheld donor declarations and report bypasses, without ROMs."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROFILE = ROOT / "ports/miyoo64/handheld-family.json"
COMMENT = re.compile(r"/\*[\s\S]*?\*/|//[^\n]*")
RGBA = re.compile(r"^struct RGBA\s*\{[^{}]+\}\s*__attribute__\(\(packed,\s*aligned\(4\)\)\);", re.M)
VERTEX = re.compile(r"^typedef struct psp_fast_t\s*\{[^{}]+\}\s*psp_fast_t;", re.M)
BYPASS = re.compile(r"\b(gfx_(?:soft|scegu)_[A-Za-z0-9_]+)\s*\(")


def read_pinned(donor, revision, path):
    return subprocess.check_output(["git", "-C", str(donor), "show",
                                    f"{revision}:{path}"], text=True)


def source_check(donor, revision, game, cc, out):
    directory = game["directory"]
    gfx = f'{directory}/{game["graphics"]}'
    header = read_pinned(donor, revision, f"{gfx}/gfx_rendering_api.h")
    source = COMMENT.sub("", read_pinned(donor, revision, f"{gfx}/gfx_pc.c"))
    config = json.loads(read_pinned(donor, revision, f"{directory}/miyoo/game.json"))
    if config["id"] != game["id"]:
        raise ValueError(f'unexpected packaging ID for {directory}: {config["id"]}')
    build = read_pinned(donor, revision, f'{directory}/{game["build"]}')
    checks = {
        "rgba_declaration": RGBA.search(source),
        "packed_vertex_declaration": VERTEX.search(source),
        "byte_length_increment": re.search(r"buf_vbo_len\s*\+=\s*sizeof\s*\(\s*psp_fast_t\s*\)", source),
        "byte_length_submission": re.search(r"gfx_rapi->draw_triangles\s*\(\(float\s*\*\)\s*buf_vbo,\s*buf_vbo_len,\s*buf_vbo_num_tris\)", source),
        "import_psm_5551": re.search(r"gfx_upload_maybe_mirrored\s*\([^;]*GU_PSM_5551", source),
        "import_psm_8888": re.search(r"gfx_upload_maybe_mirrored\s*\([^;]*GU_PSM_8888", source),
    }
    missing = [name for name, match in checks.items() if not match]
    if missing:
        raise ValueError(f"{directory}: changed handheld source shape: {', '.join(missing)}")

    unit = out / (game["id"] + ".c")
    unit.write_text(
        '#include "rgds64_miyoo64.h"\n#define TARGET_HANDHELD 1\n' + header + "\n"
        + checks["rgba_declaration"][0] + "\n" + checks["packed_vertex_declaration"][0] + "\n"
        + """
#if !defined(__aarch64__) || __SIZEOF_POINTER__ != 8 || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error need little-endian AArch64 LP64
#endif
_Static_assert(sizeof(psp_fast_t)==RG64_HH_VERTEX_BYTES, "wire size");
_Static_assert(offsetof(psp_fast_t,u)==0 && offsetof(psp_fast_t,v)==4, "UV");
_Static_assert(offsetof(psp_fast_t,color)==8 && offsetof(struct RGBA,r)==0 &&
               offsetof(struct RGBA,g)==1 && offsetof(struct RGBA,b)==2 &&
               offsetof(struct RGBA,a)==3, "RGBA");
_Static_assert(offsetof(psp_fast_t,x)==12 && offsetof(psp_fast_t,y)==16 &&
               offsetof(psp_fast_t,z)==20 && offsetof(psp_fast_t,invw)==24, "position");
typedef void (*upload_fn)(const uint8_t *, int, int, unsigned int);
typedef void (*draw_fn)(float *, size_t, size_t);
_Static_assert(_Generic(((struct GfxRenderingAPI *)0)->upload_texture, upload_fn:1, default:0),
               "unexpected upload signature");
_Static_assert(_Generic(((struct GfxRenderingAPI *)0)->draw_triangles, draw_fn:1, default:0),
               "unexpected draw signature");
""")
    subprocess.run([str(cc), "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                    "-c", str(unit), "-o", str(unit.with_suffix(".o"))], check=True)
    return {"id": game["id"], "asset_profile": game["assets"],
            "header_sha256": hashlib.sha256(header.encode()).hexdigest(),
            "source_guards": list(checks), "aarch64_layout_compiled": True,
            "miyoo_build_flags": sorted(set(re.findall(r"-m(?:arch|tune|fpu|float-abi)=[^\s]+", build))),
            "backend_bypass_mentions": sorted(set(BYPASS.findall(source))),
            "full_game_compiled": False}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("donor", type=Path)
    ap.add_argument("compiler", type=Path)
    a = ap.parse_args()
    try:
        manifest = json.loads(PROFILE.read_text())
        if manifest["schema"] != 1:
            raise ValueError("unsupported profile version")
        revision = manifest["donor"]["commit"]
        with tempfile.TemporaryDirectory(prefix="miyoo-family-") as tmp:
            results = [source_check(a.donor, revision, game, a.compiler, Path(tmp))
                       for game in manifest["games"]]
        digests = {row["header_sha256"] for row in results}
        if len(digests) != 1:
            raise ValueError("the four donors do not share an identical handheld renderer header")
        print(json.dumps({"profile": manifest["profile"], "donor": revision,
                          "identical_header": True, "games": results}, indent=2))
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as e:
        print(f"miyoo64-family: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
