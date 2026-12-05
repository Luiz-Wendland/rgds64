"""P2.3 First-Boot ROM identification, byte-order normalization, Yaz0/.yar,
atomic cache, and OoT/MM family profiles (without invoking ZAPD.out).
"""
import hashlib
from pathlib import Path
import struct

from source_rom_formats import (detect_rom_format, normalize_rom, decompress_yaz0,
                                parse_dmadata, reconstruct_dmadata_segment, unpack_yar)

from source_firstboot_cache import (CACHE_MAGIC, CACHE_FORMAT_VERSION, CACHE_HEADER_STRUCT,
                                    CACHE_MAX_BYTES, publish_cache, load_cache)


def need(ok, message):
    if not ok:
        raise ValueError(message)


FAMILY_PROFILES = {
    "oot": {
        "family": "oot",
        "uses_yar": False,
        "uses_zapd": False,
        "message_end_byte": 0x02,
        "versions": {
            "ntsc-1.0": {
                "title_id": "oot",
                "donor_id": "oot-ntsc-1.0",
                "dmadata_start": 0x7430,
                "region": "E",
                "revision": 0,
                "compressed_md5": "5bd1fe107bf8106b2ab6650abecd54d6",
                "decompressed_md5": "6829a16db1a34e8ce989847cd8da8d9a",
            },
            "ntsc-1.0-jp": {
                "title_id": "oot",
                "donor_id": "oot-ntsc-1.0-jp",
                "dmadata_start": 0x7430,
                "region": "J",
                "revision": 0,
                "compressed_md5": "9f04c8e68534b870f707c247fa4b50fc",
                "decompressed_md5": "963d8ee3bd921f4d3c833b82004a76d2",
            },
        },
    },
    "mm": {
        "family": "mm",
        "uses_yar": True,
        "uses_zapd": False,
        "message_end_byte": 0x02,
        "versions": {
            "n64-us": {
                "title_id": "mm",
                "donor_id": "mm-n64-us",
                "dmadata_start": 0x1A500,
                "region": "E",
                "revision": 0,
                "compressed_md5": "2a0a8acb61538235bc1094d297fb6556",
                "decompressed_md5": "f46493eaa0628827dbd6ad3ecd8d65d6",
            },
            "n64-jp-1.1": {
                "title_id": "mm",
                "donor_id": "mm-n64-jp-1.1",
                "dmadata_start": 0x1C050,
                "region": "J",
                "revision": 1,
                "compressed_md5": "c38a7f6f6b61862ea383a75cdf888279",
                "decompressed_md5": "2052c9070d3101fc0a73daf48c834d16",
            },
        },
    },
}


def inspect_rom(raw_data):
    norm, orig_fmt = normalize_rom(raw_data)
    crc1, crc2 = struct.unpack_from(">II", norm, 0x10)
    internal_name = norm[0x20:0x34].decode("ascii", errors="replace").rstrip("\x00 ")
    cart_id = norm[0x3B:0x3F].decode("ascii", errors="replace")
    region = chr(norm[0x3E])
    revision = norm[0x3F]
    md5_hex = hashlib.md5(norm).hexdigest()
    sha256_hex = hashlib.sha256(norm).hexdigest()

    matched_profile = None
    for fam, fdata in FAMILY_PROFILES.items():
        for ver, vdata in fdata["versions"].items():
            if md5_hex in (vdata["compressed_md5"], vdata["decompressed_md5"]):
                matched_profile = {
                    "family": fam,
                    "version": ver,
                    "donor_id": vdata["donor_id"],
                    "dmadata_start": vdata["dmadata_start"],
                    "compressed": (md5_hex == vdata["compressed_md5"]),
                }
                break
        if matched_profile:
            break

    return {
        "orig_format": orig_fmt,
        "size": len(norm),
        "crc1": crc1,
        "crc2": crc2,
        "internal_name": internal_name,
        "cart_id": cart_id,
        "region": region,
        "revision": revision,
        "md5": md5_hex,
        "sha256": sha256_hex,
        "matched_profile": matched_profile,
        "normalized_bytes": norm,
    }


def encode_yaz0_literal(payload):
    """Minimal deterministic Yaz0 encoder (literal blocks) for synthetic tests."""
    out = bytearray(b"Yaz0")
    out.extend(struct.pack(">I", len(payload)))
    out.extend(b"\x00" * 8)
    for i in range(0, len(payload), 8):
        chunk = payload[i : i + 8]
        out.append(0xFF)
        out.extend(chunk)
    return bytes(out)


def diagnose_donors(mm_root, oot_root):
    """Collect read-only P2.3 header/source/symbol/storage diagnostics from local donor trees."""
    mm_root = Path(mm_root)
    oot_root = Path(oot_root)
    report = {}
    for name, root in (("mm", mm_root), ("oot", oot_root)):
        need(root.is_dir(), f"missing donor tree: {root}")
        src_c = list((root / "src").rglob("*.c")) if (root / "src").is_dir() else []
        inc_h = list((root / "include").rglob("*.h")) if (root / "include").is_dir() else []
        assets_h = list((root / "assets").rglob("*.h")) if (root / "assets").is_dir() else []
        baseroms = sorted(p.name for p in (root / "baseroms").iterdir() if p.is_dir()) if (root / "baseroms").is_dir() else []
        yar_tools = (root / "tools" / "extract_yars.py").is_file()
        xml_tools = (root / "tools" / "assets" / "extract" / "extract_xml_z64.py").is_file()
        report[name] = {
            "root": str(root),
            "src_c_count": len(src_c),
            "include_h_count": len(inc_h),
            "assets_h_count": len(assets_h),
            "baseroms": baseroms,
            "has_extract_yars": yar_tools,
            "has_extract_xml_z64": xml_tools,
            "dmadata_start": hex(
                FAMILY_PROFILES[name]["versions"][
                    "n64-us" if name == "mm" else "ntsc-1.0"
                ]["dmadata_start"]
            ),
        }
    return report
