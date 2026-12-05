"""P2.3 First-Boot ROM identification, byte-order normalization, Yaz0/.yar,
atomic cache, and OoT/MM family profiles (without invoking ZAPD.out).
"""
import hashlib
import os
from pathlib import Path
import struct
import tempfile

from source_rom_formats import (detect_rom_format, normalize_rom, decompress_yaz0,
                                parse_dmadata, reconstruct_dmadata_segment, unpack_yar)

CACHE_MAGIC = b"RGDSFB1\x00"
CACHE_FORMAT_VERSION = 1
CACHE_HEADER_STRUCT = struct.Struct("<8sII32s32s32s32sQ32s32s")  # 216 bytes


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


def _pack_id32(text):
    raw = text.encode("utf-8")
    need(0 < len(raw) < 32, "invalid id length: " + text)
    return raw.ljust(32, b"\x00")


def publish_cache(cache_path, title_id, donor_id, reconstructor_version, rules_digest, rom_sha256, payload):
    cache_path = Path(cache_path)
    cache_path.parent.mkdir(parents=True, exist_ok=True)
    need(len(rules_digest) == 32 and len(rom_sha256) == 32 and len(payload) > 0, "invalid cache inputs")
    payload_sha = hashlib.sha256(payload).digest()
    hdr_wo_sha = struct.pack(
        "<8sII32s32s32s32sQ32s",
        CACHE_MAGIC,
        CACHE_FORMAT_VERSION,
        reconstructor_version,
        _pack_id32(title_id),
        _pack_id32(donor_id),
        rom_sha256,
        rules_digest,
        len(payload),
        payload_sha,
    )
    hdr_sha = hashlib.sha256(hdr_wo_sha).digest()
    header = hdr_wo_sha + hdr_sha
    need(len(header) == CACHE_HEADER_STRUCT.size, "internal header size mismatch")

    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="wb",
            dir=str(cache_path.parent),
            prefix=cache_path.name + ".tmp.",
            delete=False,
        ) as tf:
            tmp_path = Path(tf.name)
            tf.write(header)
            tf.write(payload)
            tf.flush()
            os.fsync(tf.fileno())
        os.replace(tmp_path, cache_path)
        tmp_path = None
        dir_fd = os.open(str(cache_path.parent), os.O_RDONLY)
        try:
            os.fsync(dir_fd)
        finally:
            os.close(dir_fd)
    finally:
        if tmp_path is not None and tmp_path.exists():
            tmp_path.unlink(missing_ok=True)


def load_cache(cache_path, title_id, donor_id, reconstructor_version, rules_digest, expected_rom_sha256=None):
    cache_path = Path(cache_path)
    raw = cache_path.read_bytes()
    need(len(raw) > CACHE_HEADER_STRUCT.size, "corrupt/truncated cache")
    hdr_bytes = raw[: CACHE_HEADER_STRUCT.size]
    magic, fmt_ver, recon_ver, tid_b, did_b, rom_sha, r_dig, plen, p_sha, h_sha = (
        CACHE_HEADER_STRUCT.unpack(hdr_bytes)
    )
    need(hashlib.sha256(hdr_bytes[:184]).digest() == h_sha, "corrupt cache header digest")
    need(magic == CACHE_MAGIC and fmt_ver == CACHE_FORMAT_VERSION, "invalid cache magic/version")
    payload = raw[CACHE_HEADER_STRUCT.size :]
    need(plen == len(payload) and hashlib.sha256(payload).digest() == p_sha, "corrupt cache payload")
    need(recon_ver == reconstructor_version, "cache invalidated: reconstructor_version mismatch")
    need(tid_b == _pack_id32(title_id) and did_b == _pack_id32(donor_id) and r_dig == rules_digest,
         "cache invalidated: rules/manifest mismatch")
    if expected_rom_sha256 is not None:
        need(rom_sha == expected_rom_sha256, "cache invalidated: ROM digest mismatch")
    return payload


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
