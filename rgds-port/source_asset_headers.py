"""Generate declarations only from reviewed public OoT texture descriptors.

No ROM, payload definitions, inferred display lists or fake asset storage.
The supported XML subset is deliberately narrower than the donor extractor.
"""
import hashlib
from pathlib import Path
import re
import xml.etree.ElementTree as ET

OOT_MAKE = "1c19c30145d005f5a374780776360edae7e54420"
# Pinned NTSC 1.0 donor extractor: segmented resources use alignment 8,
# TextureResource selects u64/u32 and explicit TEX_LEN arrays.
GENERATOR_PINS = {
    "tools/assets/extract/extase_oot64/dlist_resources.py": "5bda06879b6ffe9678ceb5869e30cc05e43ed007",
    "tools/assets/extract/extract_xml_z64.py": "79756908fa8c1fdb44bfc737bc8cb32a84ccd469",
    "tools/assets/descriptor/n64resources.py": "8430084aa879f9c9873fc893a3d9ced1f7023045",
    "include/tex_len.h": "f6e54a82d10f7956f36b2d3cdf2b53d2b7b640ab",
}
# Exact public XML, row count, byte extent. Only selected missing source units
# are eligible; other variants and mixed/CI segments require separate review.
PROFILES = {
    "parameter_static": ("7d25201cfb3a959975da0dae2396ee383a900d8e", 56, 15104),
    "icon_item_dungeon_static": ("e832d35298c432dfc0e6f821eaba308c632ea982", 19, 7552),
    "icon_item_gameover_static": ("d5d893e6b6cfd0668b8ca9a2e2d485a291d8628d", 6, 13056),
    "nes_font_static": ("9561fb1036fbe045e83382d71306bfb28650911b", 139, 17792),
    "message_texture_static": ("34cfb07ed34d7f1a106b244d064a9d9ab9f344e4", 2, 4608),
    "message_static": ("b9798ae423da2967f66f85cfc7d5d4d856aa1591", 7, 16768),
    "map_name_static": ("c35abf0b1d79542ef0455ea7403bcad001fc1ecd", 68, 137216),
}
BPP = {"rgba16": 16, "rgba32": 32, "i4": 4, "i8": 8,
       "ia4": 4, "ia8": 8, "ia16": 16}
IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def need(ok, message):
    if not ok:
        raise ValueError(message)


def blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()


def pinned(tree, path, expected):
    file = tree / path
    need(file.is_file() and not file.is_symlink() and file.resolve().is_relative_to(tree.resolve()), "missing public metadata: " + path)
    data = file.read_bytes()
    need(blob(data) == expected, "public metadata changed: " + path)
    return data


def parse_textures(data, name, expected_rows, expected_bytes):
    need(IDENT.fullmatch(name) and len(data) <= 1024 * 1024, "invalid texture descriptor identity")
    need(b"<!DOCTYPE" not in data.upper() and b"<!ENTITY" not in data.upper(), "XML declarations not supported")
    try:
        root = ET.fromstring(data)
    except ET.ParseError as exc:
        raise ValueError("invalid texture descriptor") from exc
    need(root.tag == "Root" and not root.attrib and len(root) == 1, "unsupported root layout")
    file = root[0]
    need(file.tag == "File" and set(file.attrib) == {"Name", "Segment"} and file.attrib["Name"] == name, "unsupported file layout")
    need(re.fullmatch(r"[0-9]+", file.attrib["Segment"]) and 0 <= int(file.attrib["Segment"]) < 16, "unsupported segment")
    rows = []
    for tex in file:
        need(tex.tag == "Texture" and not len(tex) and set(tex.attrib) == {"Name", "Format", "Width", "Height", "Offset"}, "unsupported texture descriptor element")
        a = tex.attrib
        sym = a["Name"]
        need(IDENT.fullmatch(sym) and a["Format"] in BPP, "unsupported texture name or format")
        need(all(re.fullmatch(r"[1-9][0-9]{0,4}", a[k]) for k in ("Width", "Height")), "invalid dimensions")
        need(re.fullmatch(r"0[xX][0-9a-fA-F]{1,8}", a["Offset"]), "invalid texture offset")
        w, h, bits, offset = int(a["Width"]), int(a["Height"]), BPP[a["Format"]], int(a["Offset"], 16)
        size_bits = w * h * bits
        need(size_bits % 8 == 0 and 0 < size_bits // 8 <= expected_bytes, "invalid texture span")
        size = size_bits // 8
        align = 8 if size % 8 == offset % 8 == 0 else 4
        need(size % align == offset % align == 0, "unaligned texture span")
        rows.append({"symbol": sym, "format": a["Format"], "width": w, "height": h,
                     "offset": offset, "bytes": size, "bpp": bits, "word_bytes": align})
    rows.sort(key=lambda r: r["offset"])
    symbols = [s for r in rows for s in (r["symbol"], r["symbol"] + "_WIDTH", r["symbol"] + "_HEIGHT")]
    need(len(symbols) == len(set(symbols)), "duplicate texture or dimension name")
    end = 0
    for r in rows:
        need(r["offset"] == end, "gap/overlap in reviewed texture segment")
        end += r["bytes"]
    need(len(rows) == expected_rows and end == expected_bytes, "texture descriptor census differs")
    return rows


def render_header(name, rows):
    guard = "RGDS_METADATA_" + name.upper() + "_H"
    out = ["/* Public metadata declarations only. Asset storage is not defined. */",
           "#ifndef " + guard, "#define " + guard,
           '#include "ultra64.h"', '#include "tex_len.h"', ""]
    for r in rows:
        sym, word, bits = r["symbol"], "u" + str(r["word_bytes"] * 8), r["bpp"]
        out.extend([f'#define {sym}_WIDTH {r["width"]}', f'#define {sym}_HEIGHT {r["height"]}',
                    f"extern {word} {sym}[TEX_LEN({word}, {sym}_WIDTH, {sym}_HEIGHT, {bits})];"])
    return ("\n".join(out + ["", "#endif", ""])).encode()


def generate(tree, stage, graph):
    """Generate an isolated diagnostic include overlay; never modify donor tree."""
    if graph["version"] != "ntsc-1.0" or graph["make_blob"] != OOT_MAKE:
        return None, {}
    for path, expected in GENERATOR_PINS.items():
        pinned(tree, path, expected)
    root = stage / "asset-headers"
    need(not root.exists() and not root.is_symlink(), "generated include overlay already exists")
    plans = {}
    for name, (expected, count, size) in sorted(PROFILES.items()):
        header = f"assets/textures/{name}/{name}.h"
        unit = f"extracted/ntsc-1.0/assets/textures/{name}/{name}.c"
        need(graph["units"].get(unit, {}).get("state") == "missing-generated", "reviewed missing source changed: " + unit)
        need(not any((tree / p / header).exists() or (tree / p / header).is_symlink() for p in graph["include_dirs"]), "generated header would shadow donor input: " + header)
        xml = f"assets/xml/textures/{name}.xml"
        rows = parse_textures(pinned(tree, xml, expected), name, count, size)
        for row in rows:
            declared = graph["asset_wire_metadata"]["rows"].get(row["symbol"])
            if declared is not None:
                need(row["word_bytes"] == 4 and row["bytes"] == declared, "u32 asset metadata disagrees: " + row["symbol"])
        data = render_header(name, rows)
        plans[header] = (data, {"xml": xml, "xml_blob": expected, "generator_blobs": GENERATOR_PINS,
                                "header_sha256": hashlib.sha256(data).hexdigest(), "rows": rows,
                                "missing_source": unit, "payload": "BLOCKED", "scope": "public declarations only"})
    import source_geometry_headers
    objects = source_geometry_headers.plans(tree, graph)
    need(not set(plans) & set(objects), "duplicate declaration header")
    plans.update(objects)
    for header, (data, _) in plans.items():
        out = root / header
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(data)
    return root, {header: row for header, (_, row) in plans.items()}
