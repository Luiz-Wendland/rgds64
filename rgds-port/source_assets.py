"""P1.7.3 structural asset preparation and first-boot reconstruction interface.

Classifies and prepares all 10 Zelda3DS/OoT asset categories while strictly
separating:
  1. declaration          (public metadata, N64 vs ARM64 layout, no storage)
  2. storage_reservation  (distributable-clean section/pack reservation)
  3. reconstructed_content (first-boot reconstruction from user-supplied ROM)
  4. final_validation     (invariant checks for distributable & post-boot state)

Distributable builds MUST NOT embed proprietary ROM bytes or fake empty
textures/animations, and MUST NOT guess display list lengths without payload
evidence.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import struct
import sys
import xml.etree.ElementTree as ET
from source_texture_storage import native_texture_words

IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
HEX_OFFSET = re.compile(r"0[xX][0-9a-fA-F]{1,8}")
HEX64 = re.compile(r"[0-9a-f]{64}")

ASSET_CATEGORIES = (
    "texture_tlut",
    "vertex",
    "display_list",
    "matrix",
    "collision",
    "skeleton_limb",
    "animation",
    "scene_room",
    "message",
    "audio",
)

STORAGE_STRATEGIES = (
    "extern-declaration-only",
    "vrom-section-reservation",
    "first-boot-reconstructed-file",
    "first-boot-reconstructed-arena",
)

TEXTURE_BPP = {
    "rgba16": 16,
    "rgba32": 32,
    "ci4": 4,
    "ci8": 8,
    "i4": 4,
    "i8": 8,
    "ia4": 4,
    "ia8": 8,
    "ia16": 16,
}

# Explicit N64 (32-bit big-endian) vs ARM64 (LP64 little-endian) layout contracts.
# None for wire_bytes/native_bytes means payload-dependent (never guessed).
LAYOUT_CONTRACTS = {
    "Texture": {
        "category": "texture_tlut",
        "c_type": "u64/u32[]",
        "declaration_form": "sized-array",
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "endian_swap_storage_words",
    },
    "Vtx": {
        "category": "vertex",
        "c_type": "Vtx[]",
        "declaration_form": "sized-array",
        "wire_elem_bytes": 16,
        "native_elem_bytes": 16,
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "n64_vtx_to_native",
    },
    "DList": {
        "category": "display_list",
        "c_type": "Gfx[]",
        "declaration_form": "incomplete-array",
        "wire_elem_bytes": 8,
        "native_elem_bytes": 8,
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": ("words.w1",),
        "transform": "n64_dlist_to_native_with_relocs",
    },
    "Mtx": {
        "category": "matrix",
        "c_type": "Mtx",
        "declaration_form": "native-typed-object",
        "wire_bytes": 64,
        "native_bytes": 64,
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "n64_mtx_s15_16_to_native",
    },
    "Collision": {
        "category": "collision",
        "c_type": "CollisionHeader",
        "declaration_form": "native-typed-object",
        "wire_bytes": 44,
        "native_bytes": 72,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("vtxList", "polyList", "surfaceTypeList", "bgCamList", "waterBoxes"),
        "transform": "n64_collision_header_to_lp64",
    },
    "Skeleton_Normal": {
        "category": "skeleton_limb",
        "c_type": "SkeletonHeader",
        "declaration_form": "native-typed-object",
        "wire_bytes": 8,
        "native_bytes": 16,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("segment",),
        "transform": "n64_skeleton_to_lp64",
    },
    "Skeleton_Flex": {
        "category": "skeleton_limb",
        "c_type": "FlexSkeletonHeader",
        "declaration_form": "native-typed-object",
        "wire_bytes": 12,
        "native_bytes": 24,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("segment",),
        "transform": "n64_flex_skeleton_to_lp64",
    },
    "Limb_Standard": {
        "category": "skeleton_limb",
        "c_type": "StandardLimb",
        "declaration_form": "native-typed-object",
        "wire_bytes": 12,
        "native_bytes": 16,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("dList",),
        "transform": "n64_standard_limb_to_lp64",
    },
    "LimbTable": {
        "category": "skeleton_limb",
        "c_type": "void*[]",
        "declaration_form": "sized-array",
        "wire_elem_bytes": 4,
        "native_elem_bytes": 8,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("entries[]",),
        "transform": "n64_pointer_table_to_lp64",
    },
    "Animation": {
        "category": "animation",
        "c_type": "AnimationHeader",
        "declaration_form": "native-typed-object",
        "wire_bytes": 16,
        "native_bytes": 32,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("frameData", "jointIndices"),
        "transform": "n64_animation_header_to_lp64",
    },
    "PlayerAnimation": {
        "category": "animation",
        "c_type": "LinkAnimationHeader",
        "declaration_form": "native-typed-object",
        "wire_bytes": 8,
        "native_bytes": 16,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("segment",),
        "transform": "n64_player_animation_header_to_lp64",
    },
    "PlayerAnimationData": {
        "category": "animation",
        "c_type": "s16[]",
        "declaration_form": "sized-array",
        "wire_elem_bytes": 0x86,
        "native_elem_bytes": 0x86,
        "wire_align": 2,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "endian_swap_s16_array",
    },
    "LegacyAnimation": {
        "category": "animation",
        "c_type": "LegacyAnimationHeader",
        "declaration_form": "native-typed-object",
        "wire_bytes": None,
        "native_bytes": None,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("frameData", "jointIndices"),
        "transform": "n64_legacy_animation_to_lp64",
    },
    "CurveAnimation": {
        "category": "animation",
        "c_type": "TransformUpdateIndex",
        "declaration_form": "native-typed-object",
        "wire_bytes": None,
        "native_bytes": None,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("refIndex", "transformData", "copyValues"),
        "transform": "n64_curve_animation_to_lp64",
    },
    "Scene": {
        "category": "scene_room",
        "c_type": "SceneCmd[]",
        "declaration_form": "incomplete-array",
        "wire_elem_bytes": 8,
        "native_elem_bytes": 8,
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": ("cmd.data",),
        "transform": "n64_scene_cmds_to_native",
    },
    "Room": {
        "category": "scene_room",
        "c_type": "SceneCmd[]",
        "declaration_form": "incomplete-array",
        "wire_elem_bytes": 8,
        "native_elem_bytes": 8,
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": ("cmd.data",),
        "transform": "n64_room_cmds_to_native",
    },
    "Path": {
        "category": "scene_room",
        "c_type": "Path[]",
        "declaration_form": "sized-array",
        "wire_elem_bytes": 8,
        "native_elem_bytes": 16,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("points",),
        "transform": "n64_path_list_to_lp64",
    },
    "Cutscene": {
        "category": "scene_room",
        "c_type": "CutsceneData[]",
        "declaration_form": "incomplete-array",
        "wire_elem_bytes": 4,
        "native_elem_bytes": 4,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "endian_swap_u32_stream",
    },
    "MessageTableEntry": {
        "category": "message",
        "c_type": "MessageTableEntry[]",
        "declaration_form": "sized-array",
        "wire_elem_bytes": 8,
        "native_elem_bytes": 16,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": ("segment",),
        "transform": "n64_message_table_to_lp64",
    },
    "MessagePayload": {
        "category": "message",
        "c_type": "char[]",
        "declaration_form": "incomplete-array",
        "wire_bytes": None,
        "native_bytes": None,
        "wire_align": 1,
        "native_align": 4,
        "pointer_fields": (),
        "transform": "decode_family_nes_message_bytes",
    },
    "AudioTable": {
        "category": "audio",
        "c_type": "AudioTable",
        "declaration_form": "native-typed-object",
        "wire_elem_bytes": 16,
        "native_elem_bytes": 16,
        "wire_align": 4,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "n64_audio_table_to_native",
    },
    "SampleBank": {
        "category": "audio",
        "c_type": "SampleBankBlob",
        "declaration_form": "opaque-blob",
        "wire_bytes": None,
        "native_bytes": None,
        "wire_align": 16,
        "native_align": 16,
        "pointer_fields": (),
        "transform": "n64_samplebank_to_native",
    },
    "SoundFont": {
        "category": "audio",
        "c_type": "SoundFont",
        "declaration_form": "native-typed-object",
        "wire_bytes": None,
        "native_bytes": None,
        "wire_align": 16,
        "native_align": 16,
        "pointer_fields": ("instruments", "drums", "soundEffects"),
        "transform": "n64_soundfont_to_lp64",
    },
    "Sequence": {
        "category": "audio",
        "c_type": "u8[]",
        "declaration_form": "incomplete-array",
        "wire_bytes": None,
        "native_bytes": None,
        "wire_align": 16,
        "native_align": 16,
        "pointer_fields": (),
        "transform": "raw_n64_sequence_bytes",
    },
    "Blob": {
        "category": "scene_room",
        "c_type": "u8[]",
        "declaration_form": "sized-array",
        "wire_align": 8,
        "native_align": 8,
        "pointer_fields": (),
        "transform": "raw_bytes_copy",
    },
}


def need(ok, message):
    if not ok:
        raise ValueError(message)


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


def git_blob_sha1(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()


def _parse_offset(raw):
    need(HEX_OFFSET.fullmatch(raw), "invalid hex offset: " + repr(raw))
    return int(raw, 16)


def _parse_positive_int(raw, label):
    need(re.fullmatch(r"[1-9][0-9]{0,5}", raw), "invalid " + label + ": " + repr(raw))
    return int(raw)


def classify_missing_source(path):
    """Classify a missing-generated source path into canonical asset category."""
    p = PurePosixPath(path)
    parts = p.parts
    if path == "port/src_gen/sequence_font_table_data.c":
        return {"path": path, "category": "audio", "source_kind": "generated-sequence-font-source",
                "reconstructible_from_rom": True}
    if len(parts) >= 4 and parts[0] in ("extracted", "build") and parts[2] == "assets":
        sub = parts[3]
        if sub == "textures":
            cat = "texture_tlut"
        elif sub == "objects":
            cat = "skeleton_limb"  # object bundles mix Vtx/DList/Collision/Skeleton/Animation/Texture
        elif sub == "scenes":
            cat = "scene_room"
        elif sub == "text":
            cat = "message"
        elif sub == "audio":
            cat = "audio"
        elif sub == "misc":
            cat = "animation" if "animetion" in path else "scene_room"
        else:
            cat = "scene_room"
        return {"path": path, "category": cat, "source_kind": parts[0] + "-" + sub,
                "reconstructible_from_rom": True}
    return {"path": path, "category": "unknown", "source_kind": "unattributed-generation-source",
            "reconstructible_from_rom": False}


def classify_xml_element(elem, segment_name=None):
    """Classify a single public XML resource element with N64 vs ARM64 layout."""
    tag = elem.tag
    a = elem.attrib
    sym = a.get("Name", "")
    need(IDENT.fullmatch(sym), "invalid asset symbol: " + repr(sym))
    offset = _parse_offset(a["Offset"]) if "Offset" in a else None

    if tag == "Texture":
        fmt = a.get("Format", "").lower()
        need(fmt in TEXTURE_BPP, "unsupported texture format: " + fmt)
        w = _parse_positive_int(a.get("Width", ""), "texture width")
        h = _parse_positive_int(a.get("Height", ""), "texture height")
        bpp = TEXTURE_BPP[fmt]
        bits = w * h * bpp
        need(bits % 8 == 0 and bits > 0, "invalid texture bit span")
        nbytes = bits // 8
        align = 8 if (nbytes % 8 == 0 and (offset is None or offset % 8 == 0)) else 4
        deps = []
        if fmt in ("ci4", "ci8"):
            if "Tlut" in a:
                deps.append({"kind": "tlut-symbol", "target": a["Tlut"]})
            elif "TlutOffset" in a:
                deps.append({"kind": "tlut-offset", "target": _parse_offset(a["TlutOffset"])})
            elif "ExternalTlutOffset" in a:
                need("ExternalTlut" in a, "ExternalTlutOffset without ExternalTlut")
                deps.append({"kind": "external-tlut", "file": a["ExternalTlut"],
                             "offset": _parse_offset(a["ExternalTlutOffset"])})
            else:
                raise ValueError("CI texture missing TLUT reference: " + sym)
        contract = LAYOUT_CONTRACTS["Texture"]
        return _build_decl(sym, "Texture", contract, offset, nbytes, nbytes, align, align,
                           segment_name=segment_name, dependencies=deps,
                           extra={"format": fmt, "width": w, "height": h, "bpp": bpp})

    if tag == "Array":
        need(len(elem) == 1, "Array must have one child element")
        child = elem[0]
        count = _parse_positive_int(a.get("Count", ""), "array count")
        if child.tag == "Vtx":
            contract = LAYOUT_CONTRACTS["Vtx"]
            if offset is not None:
                need(offset % 8 == 0, "unaligned Vtx array: " + sym)
            nbytes = count * 16
            return _build_decl(sym, "Vtx", contract, offset, nbytes, nbytes, 8, 8,
                               segment_name=segment_name, extra={"count": count})
        if child.tag == "Vector" and child.attrib.get("Type") == "s16" and child.attrib.get("Dimensions") == "3":
            nbytes = count * 6
            return _build_decl(sym, "Vec3sArray",
                               {"category": "vertex", "c_type": "Vec3s[]", "declaration_form": "sized-array",
                                "wire_align": 2, "native_align": 4, "pointer_fields": (),
                                "transform": "endian_swap_s16_array"},
                               offset, nbytes, nbytes, 2, 4, segment_name=segment_name, extra={"count": count})
        if child.tag == "Scalar" and child.attrib.get("Type") == "s16":
            nbytes = count * 2
            return _build_decl(sym, "S16Array",
                               {"category": "animation", "c_type": "s16[]", "declaration_form": "sized-array",
                                "wire_align": 2, "native_align": 4, "pointer_fields": (),
                                "transform": "endian_swap_s16_array"},
                               offset, nbytes, nbytes, 2, 4, segment_name=segment_name, extra={"count": count})
        raise ValueError("unsupported Array child: " + child.tag)

    if tag == "DList":
        if offset is not None:
            need(offset % 8 == 0, "unaligned DList: " + sym)
        length = _parse_positive_int(a["Length"], "DList length") if "Length" in a else None
        wire_bytes = length * 8 if length is not None else None
        contract = LAYOUT_CONTRACTS["DList"]
        return _build_decl(sym, "DList", contract, offset, wire_bytes, wire_bytes, 8, 8,
                           segment_name=segment_name,
                           extra={"length": length, "ucode": a.get("Ucode", "F3DEX2"),
                                  "length_known_from_metadata": length is not None})

    if tag == "Mtx":
        if offset is not None:
            need(offset % 8 == 0, "unaligned Mtx: " + sym)
        c = LAYOUT_CONTRACTS["Mtx"]
        return _build_decl(sym, "Mtx", c, offset, c["wire_bytes"], c["native_bytes"],
                           c["wire_align"], c["native_align"], segment_name=segment_name)

    if tag == "Collision":
        if offset is not None:
            need(offset % 4 == 0, "unaligned Collision: " + sym)
        c = LAYOUT_CONTRACTS["Collision"]
        return _build_decl(sym, "Collision", c, offset, c["wire_bytes"], c["native_bytes"],
                           c["wire_align"], c["native_align"], segment_name=segment_name)

    if tag == "Skeleton":
        stype = a.get("Type", "").lower()
        need(stype in ("normal", "flex", "curve"), "unsupported Skeleton Type: " + stype)
        key = "Skeleton_Flex" if stype == "flex" else "Skeleton_Normal"
        c = LAYOUT_CONTRACTS[key]
        wire_b = c["wire_bytes"] if stype != "curve" else None
        nat_b = c["native_bytes"] if stype != "curve" else None
        return _build_decl(sym, key, c, offset, wire_b, nat_b,
                           c["wire_align"], c["native_align"], segment_name=segment_name,
                           extra={"skeleton_type": stype, "limb_type": a.get("LimbType", "Standard")})

    if tag == "Limb":
        ltype = a.get("LimbType", "Standard").lower()
        c = LAYOUT_CONTRACTS["Limb_Standard"]
        wire_b = c["wire_bytes"] if ltype == "standard" else None
        nat_b = c["native_bytes"] if ltype == "standard" else None
        return _build_decl(sym, "Limb", c, offset, wire_b, nat_b,
                           c["wire_align"], c["native_align"], segment_name=segment_name,
                           extra={"limb_type": ltype})

    if tag == "LimbTable":
        count = _parse_positive_int(a.get("Count", ""), "limb table count")
        c = LAYOUT_CONTRACTS["LimbTable"]
        return _build_decl(sym, "LimbTable", c, offset, count * 4, count * 8,
                           c["wire_align"], c["native_align"], segment_name=segment_name,
                           extra={"count": count})

    if tag in ("Animation", "PlayerAnimation", "LegacyAnimation", "CurveAnimation"):
        c = LAYOUT_CONTRACTS[tag]
        return _build_decl(sym, tag, c, offset, c.get("wire_bytes"), c.get("native_bytes"),
                           c["wire_align"], c["native_align"], segment_name=segment_name)

    if tag == "PlayerAnimationData":
        frames = _parse_positive_int(a.get("FrameCount", ""), "frame count")
        c = LAYOUT_CONTRACTS["PlayerAnimationData"]
        nbytes = frames * c["wire_elem_bytes"]
        return _build_decl(sym, "PlayerAnimationData", c, offset, nbytes, nbytes,
                           c["wire_align"], c["native_align"], segment_name=segment_name,
                           extra={"frame_count": frames})

    if tag in ("Scene", "Room", "Cutscene"):
        c = LAYOUT_CONTRACTS[tag]
        return _build_decl(sym, tag, c, offset, None, None,
                           c["wire_align"], c["native_align"], segment_name=segment_name)

    if tag == "Path":
        num_paths = _parse_positive_int(a.get("NumPaths", ""), "NumPaths")
        c = LAYOUT_CONTRACTS["Path"]
        return _build_decl(sym, "Path", c, offset, num_paths * 8, num_paths * 16,
                           c["wire_align"], c["native_align"], segment_name=segment_name,
                           extra={"num_paths": num_paths})

    if tag == "Blob":
        size = _parse_offset(a.get("Size", ""))
        need(size > 0, "Blob size must be positive")
        c = LAYOUT_CONTRACTS["Blob"]
        return _build_decl(sym, "Blob", c, offset, size, size,
                           c["wire_align"], c["native_align"], segment_name=segment_name)

    if tag in ("SampleBank", "SoundFont", "Sequence"):
        c = LAYOUT_CONTRACTS[tag]
        return _build_decl(sym, tag, c, offset, None, None,
                           c["wire_align"], c["native_align"], segment_name=segment_name,
                           extra={"index": int(a["Index"]) if "Index" in a and a["Index"].isdigit() else None})

    raise ValueError("unsupported asset XML element: " + tag)


def _build_decl(symbol, kind, contract, offset, wire_bytes, native_bytes,
                wire_align, native_align, segment_name=None, dependencies=(), extra=None):
    row = {
        "symbol": symbol,
        "kind": kind,
        "category": contract["category"],
        "c_type": contract["c_type"],
        "declaration_form": contract["declaration_form"],
        "offset": offset,
        "wire_bytes": wire_bytes,
        "native_bytes": native_bytes,
        "wire_align": wire_align,
        "native_align": native_align,
        "wire_endian": "big",
        "native_endian": "little",
        "pointer_fields": list(contract["pointer_fields"]),
        "transform": contract["transform"],
        "segment": segment_name,
        "dependencies": list(dependencies),
    }
    if extra:
        row.update(extra)
    return row


def parse_public_xml(data, expected_name=None):
    """Parse a public XML descriptor across texture, geometry, scene, or audio."""
    need(len(data) <= 2 * 1024 * 1024, "XML descriptor exceeds 2 MiB limit")
    need(b"<!DOCTYPE" not in data.upper() and b"<!ENTITY" not in data.upper(),
         "XML DOCTYPE/ENTITY declarations are not supported")
    try:
        root = ET.fromstring(data)
    except ET.ParseError as exc:
        raise ValueError("invalid XML descriptor") from exc

    rows = []
    if root.tag in ("SampleBank", "SoundFont", "Sequence"):
        row = classify_xml_element(root, segment_name=root.attrib.get("Name"))
        if expected_name is not None:
            need(row["symbol"] == expected_name, "audio descriptor name mismatch")
        rows.append(row)
        return rows

    need(root.tag == "Root" and not root.attrib and len(root) >= 1, "unsupported XML root")
    for file_el in root:
        if file_el.tag == "ExternalFile":
            continue
        need(file_el.tag == "File" and "Name" in file_el.attrib, "expected File element")
        fname = file_el.attrib["Name"]
        if expected_name is not None and len(root) == 1:
            need(fname == expected_name, "XML File Name mismatch")
        for elem in file_el:
            rows.append(classify_xml_element(elem, segment_name=fname))
    # Verify no duplicate symbols or conflicting overlapping known spans per segment.
    by_seg = {}
    all_syms = []
    for r in rows:
        all_syms.append(r["symbol"])
        by_seg.setdefault(r["segment"], []).append(r)
    need(len(all_syms) == len(set(all_syms)), "duplicate asset symbol in XML")
    for seg, items in by_seg.items():
        with_off = [x for x in items if x["offset"] is not None]
        with_off.sort(key=lambda x: x["offset"])
        need(len({x["offset"] for x in with_off}) == len(with_off),
             "duplicate offset in segment: " + str(seg))
        for a, b in zip(with_off, with_off[1:]):
            if a["wire_bytes"] is not None:
                need(a["offset"] + a["wire_bytes"] <= b["offset"],
                     f"overlapping asset spans in {seg}: {a['symbol']} and {b['symbol']}")
    return rows


def prepare_asset_entry(decl, *, storage_strategy="first-boot-reconstructed-file",
                        provenance=None, vrom_start=None, vrom_end=None,
                        compression="none", relocations=()):
    """Build a 4-stage preparation record separating declaration, storage,
    reconstructed content, and final validation.
    """
    need(decl["category"] in ASSET_CATEGORIES, "unknown asset category: " + str(decl["category"]))
    need(storage_strategy in STORAGE_STRATEGIES, "unknown storage strategy: " + storage_strategy)

    seg = decl.get("segment") or "unassigned"
    section_name = f".rgds.asset.{seg}" if storage_strategy == "vrom-section-reservation" else None
    if vrom_start is not None or vrom_end is not None:
        need(vrom_start is not None and vrom_end is not None and 0 <= vrom_start < vrom_end <= 0xffffffff,
             "invalid VROM interval")

    declaration = {
        "symbol": decl["symbol"],
        "kind": decl["kind"],
        "category": decl["category"],
        "c_type": decl["c_type"],
        "declaration_form": decl["declaration_form"],
        "offset": decl.get("offset"),
        "wire_bytes": decl.get("wire_bytes"),
        "native_bytes": decl.get("native_bytes"),
        "wire_align": decl["wire_align"],
        "native_align": decl["native_align"],
        "wire_endian": decl["wire_endian"],
        "native_endian": decl["native_endian"],
        "pointer_fields": list(decl.get("pointer_fields", ())),
        "dependencies": list(decl.get("dependencies", ())),
        "provenance": dict(provenance or {"source": "public-metadata", "rom_embedded": False}),
    }

    storage_reservation = {
        "storage_strategy": storage_strategy,
        "distributable_embeds_payload": False,
        "segment": seg,
        "section_name": section_name,
        "vrom_start": vrom_start,
        "vrom_end": vrom_end,
        "reserved_bytes": decl.get("native_bytes"),  # None for unknown-length DList/Scene/etc.
        "alignment": decl["native_align"],
        "relocations": list(relocations),
    }

    reconstructed_content = {
        "reconstructibility": "ROM_REQUIRED",
        "reconstruction_recipe": {
            "rom_source": "user-supplied-rom",
            "vrom_start": vrom_start,
            "vrom_end": vrom_end,
            "segment_offset": decl.get("offset"),
            "compression": compression,
            "transform_pipeline": (["yaz0_decode"] if compression == "yaz0" else []) + [decl["transform"]],
            "dependencies": list(decl.get("dependencies", ())),
        },
        "content_state": "NOT_RUN",
        "reconstructed_bytes": None,
        "reconstructed_sha256": None,
        "resolved_relocations": [],
    }

    entry = {
        "schema": 1,
        "declaration": declaration,
        "storage_reservation": storage_reservation,
        "reconstructed_content": reconstructed_content,
        "final_validation": {},
    }
    entry["final_validation"] = validate_prepared_asset(entry, require_reconstructed=False)
    return entry


def _decode_dlist_length_from_n64(segment_bytes, offset):
    """Derive exact DList command count by scanning 8-byte Gfx words to G_ENDDL (0xDF)."""
    need(offset is not None and offset % 8 == 0 and 0 <= offset < len(segment_bytes),
         "DList offset out of segment bounds")
    pos = offset
    cmds = 0
    while pos + 8 <= len(segment_bytes):
        w0, w1 = struct.unpack_from(">II", segment_bytes, pos)
        cmds += 1
        opcode = (w0 >> 24) & 0xff
        pos += 8
        if opcode == 0xDF:  # G_ENDDL
            return cmds, cmds * 8
    raise ValueError("DList missing G_ENDDL terminator within segment")


def _decode_scene_or_room_length(segment_bytes, offset):
    """Derive Scene/Room command stream byte length up to 0x14 end command."""
    need(offset is not None and offset % 8 == 0 and 0 <= offset < len(segment_bytes),
         "Scene/Room offset out of segment bounds")
    pos = offset
    cmds = 0
    while pos + 8 <= len(segment_bytes):
        w0, _ = struct.unpack_from(">II", segment_bytes, pos)
        cmds += 1
        opcode = (w0 >> 24) & 0xff
        pos += 8
        if opcode == 0x14:  # SCENE_CMD_END
            return cmds * 8
    raise ValueError("Scene/Room command list missing 0x14 end command")


# Regular NES/non-wide message profiles from the pinned donor format headers.
# A terminator in an argument or the MM 11-byte header is not a terminator.
_MESSAGE_PROFILES = {
    "oot": (0, 0x02, {0x05: 1, 0x06: 1, 0x07: 2, 0x0c: 1, 0x0e: 1,
                      0x11: 2, 0x12: 2, 0x13: 1, 0x14: 1, 0x15: 3, 0x1e: 1}),
    "mm": (11, 0xbf, {0x14: 1, 0x1b: 2, 0x1c: 2, 0x1d: 2, 0x1e: 2, 0x1f: 2}),
}


def _decode_message_length(segment_bytes, offset, family):
    need(family in _MESSAGE_PROFILES, "explicit NES message family required")
    need(offset is not None and 0 <= offset < len(segment_bytes), "Message offset out of bounds")
    header, end, args = _MESSAGE_PROFILES[family]
    pos = offset + header
    need(pos < len(segment_bytes), "truncated message header")
    while pos < len(segment_bytes):
        op = segment_bytes[pos]
        pos += 1
        if op == end:
            return pos - offset
        pos += args.get(op, 0)
        need(pos <= len(segment_bytes), "truncated message opcode argument")
    raise ValueError("Message payload missing END terminator")


class FirstBootReconstructor:
    """Deterministic first-boot asset reconstructor for user-supplied ROMs/segments.

    Never embeds ROM data. In tests, accepts synthetic segment byte buffers.
    """

    def __init__(self, segment_provider, *, family=None):
        """Big-endian segment provider. Path/messages require explicit title family."""
        need(family in (None, "oot", "mm"), "unsupported asset family")
        self.segment_provider = segment_provider
        self.family = family

    def reconstruct(self, entry, *, known_symbols=None):
        decl = entry["declaration"]
        recipe = entry["reconstructed_content"]["reconstruction_recipe"]
        seg = entry["storage_reservation"]["segment"]
        seg_bytes = self.segment_provider(seg)
        need(isinstance(seg_bytes, (bytes, bytearray)) and len(seg_bytes) > 0,
             "missing or empty segment stream for first-boot reconstruction: " + seg)
        seg_bytes = bytes(seg_bytes)
        offset = decl["offset"]
        kind = decl["kind"]
        known = set(known_symbols or ())

        # Verify dependencies (e.g. CI4/CI8 TLUT) before accepting content.
        for dep in decl["dependencies"]:
            if dep["kind"] == "tlut-symbol":
                need(dep["target"] in known, "missing TLUT dependency: " + dep["target"])

        relocs = []
        if kind == "Texture":
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                 "texture span outside segment")
            raw = seg_bytes[offset:offset + decl["wire_bytes"]]
            word_bytes = decl["native_align"]
            need(word_bytes in (4, 8) and offset % word_bytes == 0,
                 "invalid donor texture storage alignment")
            native = native_texture_words(raw, word_bytes)
        elif kind == "Vtx":
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                 "Vtx span outside segment")
            raw = seg_bytes[offset:offset + decl["wire_bytes"]]
            count = len(raw) // 16
            out = bytearray(len(raw))
            for i in range(count):
                x, y, z, flag, s, t, r, g, b, a = struct.unpack_from(">hhhHhhBBBB", raw, i * 16)
                struct.pack_into("<hhhHhhBBBB", out, i * 16, x, y, z, flag, s, t, r, g, b, a)
            native = bytes(out)
        elif kind == "DList":
            cmds, wire_len = _decode_dlist_length_from_n64(seg_bytes, offset)
            raw = seg_bytes[offset:offset + wire_len]
            out = bytearray(wire_len)
            for i in range(cmds):
                w0, w1 = struct.unpack_from(">II", raw, i * 8)
                struct.pack_into("<II", out, i * 8, w0, w1)
                op = (w0 >> 24) & 0xff
                # Flag segmented address commands (G_VTX=0x01, G_DL=0xDE, G_MTX=0xDA, G_SETTIMG=0xFD)
                if op in (0x01, 0xDE, 0xDA, 0xFD) and (w1 >> 24) in range(0x01, 0x10):
                    relocs.append({"cmd_index": i, "opcode": hex(op), "segmented_addr": hex(w1)})
            native = bytes(out)
        elif kind == "Mtx":
            need(offset is not None and offset + 64 <= len(seg_bytes), "Mtx outside segment")
            words = struct.unpack_from(">16I", seg_bytes, offset)
            native = struct.pack("<16I", *words)
        elif kind == "Collision":
            need(offset is not None and offset + 44 <= len(seg_bytes), "Collision outside segment")
            # N64 CollisionHeader (44B): 6x s16 bounds, u16 numVtx, 2B pad, u32 vtxList,
            # u16 numPolys, 2B pad, u32 polyList, u32 surfaceTypeList, u32 bgCamList,
            # u16 numWaterBoxes, 2B pad, u32 waterBoxes.
            # ARM64 LP64 CollisionHeader (72B): 8-byte aligned 64-bit pointers.
            vals = struct.unpack_from(">hhhhhhH2xIH2xIIIH2xI", seg_bytes, offset)
            minx, miny, minz, maxx, maxy, maxz, nv, vp, np, pp, sp, bp, nw, wp = vals
            native = struct.pack("<hhhhhhH2xQH6xQQQH6xQ",
                                 minx, miny, minz, maxx, maxy, maxz, nv,
                                 vp, np, pp, sp, bp, nw, wp)
            need(not ((nv and not vp) or (np and not pp) or (nw and not wp)),
                 "collision count without backing pointer")
            for fname, ptr in zip(decl["pointer_fields"], (vp, pp, sp, bp, wp)):
                if ptr:
                    relocs.append({"field": fname, "segmented_addr": hex(ptr)})
        elif kind in ("Skeleton_Normal", "Skeleton_Flex"):
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                 "Skeleton outside segment")
            if kind == "Skeleton_Normal":
                seg_ptr, limb_cnt = struct.unpack_from(">IB3x", seg_bytes, offset)
                native = struct.pack("<QB7x", seg_ptr, limb_cnt)
            else:
                seg_ptr, limb_cnt, dl_cnt = struct.unpack_from(">IB3xB3x", seg_bytes, offset)
                native = struct.pack("<QB7xB7x", seg_ptr, limb_cnt, dl_cnt)
            need(not limb_cnt or seg_ptr, "skeleton count without limb table")
            if seg_ptr:
                relocs.append({"field": "segment", "segmented_addr": hex(seg_ptr)})
        elif kind == "Limb":
            need(offset is not None and offset + 12 <= len(seg_bytes), "Limb outside segment")
            jx, jy, jz, child, sib, dl_ptr = struct.unpack_from(">hhhBBi", seg_bytes, offset)
            native = struct.pack("<hhhBBQ", jx, jy, jz, child, sib, dl_ptr & 0xffffffff)
            if dl_ptr:
                relocs.append({"field": "dList", "segmented_addr": hex(dl_ptr & 0xffffffff)})
        elif kind == "LimbTable":
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                 "LimbTable outside segment")
            cnt = decl["wire_bytes"] // 4
            ptrs = struct.unpack_from(f">{cnt}I", seg_bytes, offset)
            native = struct.pack(f"<{cnt}Q", *ptrs)
            for idx, p in enumerate(ptrs):
                if p:
                    relocs.append({"index": idx, "segmented_addr": hex(p)})
        elif kind in ("Animation", "PlayerAnimation", "PlayerAnimationData"):
            if kind == "Animation":
                need(offset is not None and offset + 16 <= len(seg_bytes), "Animation outside segment")
                fc, fd, ji, sim = struct.unpack_from(">h2xIIH2x", seg_bytes, offset)
                native = struct.pack("<h6xQQH6x", fc, fd, ji, sim)
                for fn, p in (("frameData", fd), ("jointIndices", ji)):
                    if p:
                        relocs.append({"field": fn, "segmented_addr": hex(p)})
            elif kind == "PlayerAnimation":
                need(offset is not None and offset + 8 <= len(seg_bytes), "PlayerAnimation outside segment")
                fc, seg_ptr = struct.unpack_from(">h2xI", seg_bytes, offset)
                native = struct.pack("<h6xQ", fc, seg_ptr)
                if seg_ptr:
                    relocs.append({"field": "segment", "segmented_addr": hex(seg_ptr)})
            else:
                need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                     "PlayerAnimationData outside segment")
                cnt = decl["wire_bytes"] // 2
                vals = struct.unpack_from(f">{cnt}h", seg_bytes, offset)
                native = struct.pack(f"<{cnt}h", *vals)
        elif kind in ("Scene", "Room"):
            wire_len = _decode_scene_or_room_length(seg_bytes, offset)
            cmds = wire_len // 8
            out = bytearray(wire_len)
            for i in range(cmds):
                w0, w1 = struct.unpack_from(">II", seg_bytes, offset + i * 8)
                struct.pack_into("<II", out, i * 8, w0, w1)
                if (w1 >> 24) in range(0x01, 0x10):
                    relocs.append({"cmd_index": i, "segmented_addr": hex(w1)})
            native = bytes(out)
        elif kind == "Path":
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes), "Path outside segment")
            need(self.family in ("oot", "mm"), "explicit Path family required")
            cnt = decl["wire_bytes"] // 8
            out = bytearray(cnt * 16)
            for i in range(cnt):
                pcnt, additional, custom, ptr = struct.unpack_from(">BBhI", seg_bytes, offset + i * 8)
                need(not pcnt or ptr, "path count without points")
                if self.family == "oot":
                    additional = custom = 0
                struct.pack_into("<BBh4xQ", out, i * 16, pcnt, additional, custom, ptr)
                if ptr:
                    relocs.append({"index": i, "segmented_addr": hex(ptr)})
            native = bytes(out)
        elif kind == "MessageTableEntry":
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                 "MessageTableEntry outside segment")
            cnt = decl["wire_bytes"] // 8
            out = bytearray(cnt * 16)
            for i in range(cnt):
                tid, tpos, ptr = struct.unpack_from(">HBxI", seg_bytes, offset + i * 8)
                struct.pack_into("<HB5xQ", out, i * 16, tid, tpos, ptr)
                if ptr:
                    relocs.append({"index": i, "segmented_addr": hex(ptr)})
            native = bytes(out)
        elif kind == "MessagePayload":
            mlen = _decode_message_length(seg_bytes, offset, self.family)
            native = seg_bytes[offset:offset + mlen]
        elif kind == "AudioTable":
            need(offset is not None and offset + decl["wire_bytes"] <= len(seg_bytes),
                 "AudioTable outside segment")
            native = seg_bytes[offset:offset + decl["wire_bytes"]]
        else:
            need(offset is not None and offset < len(seg_bytes), "asset offset outside segment")
            size = decl["wire_bytes"] if decl["wire_bytes"] is not None else len(seg_bytes) - offset
            native = seg_bytes[offset:offset + size]

        updated = json.loads(json.dumps(entry))
        updated["reconstructed_content"].update(
            content_state="RECONSTRUCTED",
            reconstructed_bytes=len(native),
            reconstructed_sha256=sha256_hex(native),
            resolved_relocations=relocs,
        )
        updated["final_validation"] = validate_prepared_asset(updated, require_reconstructed=True)
        return updated, native


def validate_prepared_asset(entry, *, require_reconstructed=False):
    """Stage 4 validation: enforce distributable cleanliness, layout, and content bounds."""
    decl = entry["declaration"]
    stor = entry["storage_reservation"]
    rec = entry["reconstructed_content"]

    need(stor["distributable_embeds_payload"] is False,
         "distributable build must NOT embed proprietary asset payload")
    need(decl["provenance"].get("rom_embedded") is False,
         "declaration provenance cannot mark ROM as embedded")
    need(decl["native_align"] >= decl["wire_align"] or decl["kind"] == "Texture",
         "native alignment regressed below wire alignment")

    if decl["native_bytes"] is not None and stor["reserved_bytes"] is not None:
        need(stor["reserved_bytes"] >= decl["native_bytes"],
             "reserved storage smaller than declared native bytes")

    content_state = rec["content_state"]
    if not require_reconstructed:
        need(content_state in ("NOT_RUN", "RECONSTRUCTED"), "invalid content state")
        return {
            "distributable_clean": True,
            "layout_valid": True,
            "storage_valid": True,
            "content_valid": content_state == "RECONSTRUCTED",
            "validation_status": "PASS" if content_state == "RECONSTRUCTED" else "PENDING_FIRST_BOOT",
            "release_allowed": False,
        }

    need(content_state == "RECONSTRUCTED", "first-boot reconstruction not completed")
    need(isinstance(rec["reconstructed_bytes"], int) and rec["reconstructed_bytes"] > 0,
         "reconstructed asset must have positive byte length")
    need(HEX64.fullmatch(rec["reconstructed_sha256"] or ""),
         "missing reconstructed SHA-256 digest")
    if decl["native_bytes"] is not None:
        need(rec["reconstructed_bytes"] == decl["native_bytes"],
             f"reconstructed size {rec['reconstructed_bytes']} != declared native_bytes {decl['native_bytes']}")
    return {
        "distributable_clean": True,
        "layout_valid": True,
        "storage_valid": True,
        "content_valid": True,
        "validation_status": "PASS",
        "release_allowed": False,
    }


def plan_from_header_receipts(header_receipts):
    """Lift source_asset_headers / source_geometry_headers receipts into 4-stage plans."""
    entries = []
    for header, receipt in sorted(header_receipts.items()):
        prov = {
            "source": "public-metadata",
            "header": header,
            "xml": receipt["xml"],
            "xml_blob": receipt["xml_blob"],
            "header_sha256": receipt["header_sha256"],
            "missing_source": receipt["missing_source"],
            "rom_embedded": False,
        }
        seg = PurePosixPath(header).stem
        for row in receipt["rows"]:
            kind = row.get("kind", "Texture")
            contract_key = "Texture" if kind == "Texture" else kind
            contract = LAYOUT_CONTRACTS[contract_key]
            wire_b = row.get("wire_bytes", row.get("bytes"))
            nat_b = row.get("native_bytes", row.get("bytes"))
            if kind == "Collision":
                nat_b = contract["native_bytes"]
                wire_b = contract["wire_bytes"]
            align = row.get("word_bytes", contract["native_align"])
            decl = _build_decl(
                row["symbol"],
                contract_key,
                contract,
                row.get("offset"),
                wire_b,
                nat_b,
                contract["wire_align"] if kind != "Texture" else align,
                contract["native_align"] if kind != "Texture" else align,
                segment_name=seg,
                extra={k: row[k] for k in ("format", "width", "height", "bpp", "count") if k in row},
            )
            entries.append(prepare_asset_entry(decl, storage_strategy="extern-declaration-only", provenance=prov))
    return entries


def plan_missing_inventory(missing_paths):
    """Classify all missing-generated source paths and summarize category counts."""
    items = [classify_missing_source(p) for p in sorted(missing_paths)]
    counts = {}
    for item in items:
        counts[item["category"]] = counts.get(item["category"], 0) + 1
    return {"total": len(items), "by_category": counts, "items": items}


def bind_vrom_storage(entries, vrom_rows):
    """Bind prepared asset entries to VROM map rows and validate segment bounds."""
    by_seg = {}
    for row in vrom_rows:
        seg = row["segment"]
        need(seg not in by_seg, "duplicate VROM segment: " + seg)
        need(0 <= row["start"] < row["end"] <= 0xffffffff, "invalid VROM interval: " + seg)
        by_seg[seg] = row

    bound = []
    for entry in entries:
        updated = json.loads(json.dumps(entry))
        decl = updated["declaration"]
        stor = updated["storage_reservation"]
        rec = updated["reconstructed_content"]["reconstruction_recipe"]
        seg = stor["segment"]
        need(seg in by_seg, "asset segment missing from VROM map: " + seg)
        vrow = by_seg[seg]
        span = vrow["end"] - vrow["start"]
        if decl["offset"] is not None and decl["wire_bytes"] is not None:
            need(decl["offset"] + decl["wire_bytes"] <= span,
                 f"asset {decl['symbol']} exceeds VROM segment {seg} span ({span} bytes)")
        stor.update(
            storage_strategy="vrom-section-reservation",
            distributable_embeds_payload=False,
            section_name=".rgds.asset." + seg,
            vrom_start=vrow["start"],
            vrom_end=vrow["end"],
            native_symbol=vrow["native_symbol"],
            base_subtract=vrow["base_subtract"],
        )
        rec["vrom_start"] = vrow["start"]
        rec["vrom_end"] = vrow["end"]
        updated["final_validation"] = validate_prepared_asset(
            updated, require_reconstructed=(updated["reconstructed_content"]["content_state"] == "RECONSTRUCTED")
        )
        bound.append(updated)
    return bound


def summarize_vrom_reservations(entries, vrom_rows):
    """Summarize VROM segment reservations without embedding proprietary data."""
    bound = bind_vrom_storage(entries, vrom_rows)
    segments = {}
    for row in vrom_rows:
        segments[row["segment"]] = {
            "section": ".rgds.asset." + row["segment"],
            "vrom_start": row["start"],
            "vrom_end": row["end"],
            "vrom_bytes": row["end"] - row["start"],
            "asset_count": 0,
            "known_native_bytes": 0,
            "unknown_length_assets": [],
        }
    for e in bound:
        need(e["storage_reservation"]["distributable_embeds_payload"] is False,
             "distributable reservation cannot embed payload")
        seg = e["storage_reservation"]["segment"]
        s = segments[seg]
        s["asset_count"] += 1
        nb = e["declaration"]["native_bytes"]
        if nb is None:
            s["unknown_length_assets"].append(e["declaration"]["symbol"])
        else:
            s["known_native_bytes"] += nb
    return {"schema": 1, "distributable_clean": True, "segments": segments, "entries": bound}


def audit_first_boot_elf(elf_bytes, vrom_rows, entries, expected_static_records=None, machine=183):
    """P1.7.4 combined ELF audit: VROM sections, static GBI relocations, alignment & symbols."""
    import source_static
    import source_vrom

    vrom_report = source_vrom.audit(elf_bytes, vrom_rows, machine=machine)
    image = source_vrom.LinkedMap(elf_bytes, machine)

    has_fixups = any(s[0] == source_static.SECTION for s in image.sections)
    static_report = None
    if expected_static_records is not None or has_fixups:
        static_report = source_static.verify_sealed(elf_bytes, machine=machine, expected=expected_static_records)

    checked_symbols = []
    for e in entries:
        decl = e["declaration"]
        stor = e["storage_reservation"]
        need(stor["distributable_embeds_payload"] is False,
             "distributable ELF audit rejected embedded payload: " + decl["symbol"])
        sym = decl["symbol"]
        if sym in image.symbols:
            idx, addr, sym_size, _kind = image.symbol(sym)
            sec = image.sections[idx]
            need(sec[1] in (1, 8) and sec[2] & 2 and not (sec[2] & 4),
                 "asset symbol not in non-executable allocated data/bss: " + sym)
            need(addr % decl["native_align"] == 0,
                 f"asset symbol {sym} misaligned (addr={hex(addr)}, align={decl['native_align']})")
            if decl["native_bytes"] is not None:
                need(sym_size >= decl["native_bytes"],
                     f"asset symbol {sym} size {sym_size} < declared native_bytes {decl['native_bytes']}")
            checked_symbols.append({"symbol": sym, "section": sec[0], "addr": hex(addr), "size": sym_size})

    return {
        "schema": 1,
        "elf_sha256": sha256_hex(elf_bytes),
        "vrom_audit": vrom_report,
        "static_gbi_audit": static_report,
        "checked_asset_symbols": checked_symbols,
        "distributable_clean": True,
        "release_allowed": False,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    inspect_p = sub.add_parser("inspect-xml")
    inspect_p.add_argument("xml", type=Path)
    args = parser.parse_args()
    try:
        rows = parse_public_xml(args.xml.read_bytes())
        entries = [prepare_asset_entry(r) for r in rows]
        summary = {
            "schema": 1,
            "count": len(entries),
            "categories": sorted({e["declaration"]["category"] for e in entries}),
            "distributable_clean": all(e["final_validation"]["distributable_clean"] for e in entries),
            "entries": entries,
        }
        print(json.dumps(summary, indent=2, sort_keys=True))
        return 0
    except (OSError, ValueError, struct.error) as exc:
        print("asset preparation rejected: " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
