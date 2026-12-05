"""Diagnostic-only declarations from reviewed public OoT object descriptors.

DList length and collision payload need ROM-derived data; do not guess them.
This does not reconstruct a complete extractor header or a build-ready asset.
"""
import hashlib
import re
import xml.etree.ElementTree as ET

COLLISION_PIN = "f2c1e6a22f078f470fe4e3be9aa96435b4675a14"
COLLISION_PATH = "tools/assets/extract/extase_oot64/collision_resources.py"
PROFILES = {
    "gameplay_dangeon_keep": ("debafa33e78caa36caff29dda478113f89b60b5d", 97),
    "object_haka_objects": ("dfac5ebb62879bf4b9a43e36f33e3213c54dc08c", 112),
    "object_mizu_objects": ("641c0a40e2cdba10b08e0d06b25a9e591c69ca1f", 62),
    "object_hakach_objects": ("73e1b8f52ea78c77f112dbd263a78615dbe7ff74", 32),
    "object_ice_objects": ("97ce9b782cde52579a7edbbc000ad3e9ba6fe993", 30),
}
IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def need(ok, msg):
    if not ok:
        raise ValueError(msg)


def parse(data, name, count):
    from source_asset_headers import BPP
    need(IDENT.fullmatch(name) and len(data) <= 1024 * 1024, "invalid object descriptor")
    need(b"<!DOCTYPE" not in data.upper() and b"<!ENTITY" not in data.upper(), "unsupported XML declaration")
    try:
        root = ET.fromstring(data)
    except ET.ParseError as exc:
        raise ValueError("invalid object XML") from exc
    need(root.tag == "Root" and not root.attrib and len(root) == 1, "external or mixed resource pool")
    file = root[0]
    need(file.tag == "File" and file.attrib.get("Name") == name and set(file.attrib) == {"Name", "Segment"}, "invalid object file")
    need(file.attrib["Segment"] in ("5", "6"), "unsupported object segment")
    rows = []
    for e in file:
        a = e.attrib
        need(IDENT.fullmatch(a.get("Name", "")) and re.fullmatch(r"0[xX][0-9a-fA-F]{1,8}", a.get("Offset", "")), "invalid resource identity")
        offset = int(a["Offset"], 16)
        row = {"symbol": a["Name"], "kind": e.tag, "offset": offset, "wire_bytes": None, "native_bytes": None}
        if e.tag == "Array":
            need(set(a) == {"Name", "Offset", "Count"} and len(e) == 1 and e[0].tag == "Vtx" and not e[0].attrib and not len(e[0]), "unsupported array element")
            need(re.fullmatch(r"[1-9][0-9]{0,4}", a["Count"]), "invalid vertex count")
            n = int(a["Count"])
            need(offset % 8 == 0, "unaligned vertex array")
            row.update(kind="Vtx", count=n, wire_bytes=n * 16, native_bytes=n * 16)
        elif e.tag == "DList":
            need(set(a) == {"Name", "Offset"} and not len(e) and offset % 8 == 0, "unsupported display list")
            row.update(count=None, declaration="incomplete-array", reason="G_ENDDL and inferred subresources need real payload")
        elif e.tag == "Collision":
            need(set(a) == {"Name", "Offset"} and not len(e) and offset % 4 == 0, "unsupported collision")
            row.update(declaration="native-typed-object", reason="native pointer-bearing layout differs from ROM wire layout")
        elif e.tag == "Texture":
            need(set(a) == {"Name", "Offset", "Format", "Width", "Height"} and not len(e), "unsupported texture attributes")
            need(a["Format"] in BPP and all(re.fullmatch(r"[1-9][0-9]{0,4}", a[k]) for k in ("Width", "Height")), "unsupported texture format or size")
            w, h, bits = int(a["Width"]), int(a["Height"]), BPP[a["Format"]]
            size_bits = w * h * bits
            need(size_bits % 8 == 0 and 0 < size_bits // 8 <= 0x1000000, "invalid texture span")
            n = size_bits // 8
            word = 8 if n % 8 == offset % 8 == 0 else 4
            need(n % word == offset % word == 0, "unaligned texture")
            row.update(width=w, height=h, bpp=bits, word_bytes=word, wire_bytes=n, native_bytes=n)
        else:
            raise ValueError("unsupported object resource: " + e.tag)
        rows.append(row)
    rows.sort(key=lambda r: r["offset"])
    symbols = [s for r in rows for s in ([r["symbol"], r["symbol"] + "_WIDTH", r["symbol"] + "_HEIGHT"] if r["kind"] == "Texture" else [r["symbol"]])]
    need(len(rows) == count and len(symbols) == len(set(symbols)), "object resource census differs")
    need(len({r["offset"] for r in rows}) == len(rows), "duplicate resource offset")
    for a, b in zip(rows, rows[1:]):
        need(a["wire_bytes"] is None or a["offset"] + a["wire_bytes"] <= b["offset"], "known resource overlaps next resource")
    return rows


def render(name, rows):
    guard = "RGDS_METADATA_OBJECT_" + name.upper() + "_H"
    out = ["/* Diagnostic declarations only; incomplete extractor header. No asset storage. */", "#ifndef " + guard, "#define " + guard,
           '#include "ultra64.h"', '#include "tex_len.h"', '#include "bgcheck.h"', ""]
    for r in rows:
        sym = r["symbol"]
        if r["kind"] == "Vtx":
            out.append(f'extern Vtx {sym}[{r["count"]}];')
        elif r["kind"] == "DList":
            out.append(f"extern Gfx {sym}[];")
        elif r["kind"] == "Collision":
            out.append(f"extern CollisionHeader {sym};")
        else:
            word = "u" + str(r["word_bytes"] * 8)
            out.extend([f'#define {sym}_WIDTH {r["width"]}', f'#define {sym}_HEIGHT {r["height"]}',
                        f'extern {word} {sym}[TEX_LEN({word}, {sym}_WIDTH, {sym}_HEIGHT, {r["bpp"]})];'])
    return "\n".join(out + ["", "#endif", ""]).encode()


def plans(tree, graph):
    from source_asset_headers import GENERATOR_PINS, pinned
    pinned(tree, COLLISION_PATH, COLLISION_PIN)
    result = {}
    for name, (expected, count) in sorted(PROFILES.items()):
        header = f"assets/objects/{name}/{name}.h"
        unit = f"extracted/ntsc-1.0/assets/objects/{name}/{name}.c"
        need(graph["units"].get(unit, {}).get("state") == "missing-generated", "reviewed object source changed: " + unit)
        need(not any((tree / p / header).exists() or (tree / p / header).is_symlink() for p in graph["include_dirs"]), "generated header would shadow donor input: " + header)
        xml = f"assets/xml/objects/{name}.xml"
        rows = parse(pinned(tree, xml, expected), name, count)
        for row in rows:
            declared = graph["asset_wire_metadata"]["rows"].get(row["symbol"])
            if declared is not None:
                need(row.get("word_bytes") == 4 and row["wire_bytes"] == declared, "u32 object metadata disagrees: " + row["symbol"])
        data = render(name, rows)
        result[header] = (data, {"xml": xml, "xml_blob": expected, "generator_blobs": dict(GENERATOR_PINS, **{COLLISION_PATH: COLLISION_PIN}),
                                 "header_sha256": hashlib.sha256(data).hexdigest(), "rows": rows,
                                 "missing_source": unit, "payload": "BLOCKED", "scope": "partial public object declarations; no inferred resources, no display list length or collision payload"})
    return result
