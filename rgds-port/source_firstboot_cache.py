"""Versioned, bounded first-boot cache IO shared with the native C runtime."""
import hashlib
import os
from pathlib import Path
import stat
import struct
import tempfile

CACHE_MAGIC = b"RGDSFB1\x00"
CACHE_FORMAT_VERSION = 2
CACHE_MAX_BYTES = 128 * 1024 * 1024
CACHE_HEADER_STRUCT = struct.Struct("<8sII32s32s32s32sQ32s32s")


def need(ok, message):
    if not ok:
        raise ValueError(message)


def _pack_id32(text):
    raw = text.encode("utf-8")
    need(0 < len(raw) < 32 and b"\x00" not in raw, "invalid id")
    return raw.ljust(32, b"\x00")


def _identity(title_id, donor_id, version, rules_digest, rom_sha256):
    need(isinstance(version, int) and 0 < version <= 0xffffffff, "invalid reconstructor version")
    need(len(rules_digest) == 32, "invalid rules digest")
    need(rom_sha256 is not None and len(rom_sha256) == 32 and any(rom_sha256),
         "pinned ROM digest required")
    return _pack_id32(title_id), _pack_id32(donor_id)


def publish_cache(cache_path, title_id, donor_id, reconstructor_version, rules_digest, rom_sha256, payload):
    title, donor = _identity(title_id, donor_id, reconstructor_version, rules_digest, rom_sha256)
    need(0 < len(payload) <= CACHE_MAX_BYTES, "invalid cache payload size")
    cache_path = Path(cache_path)
    cache_path.parent.mkdir(parents=True, exist_ok=True)
    hdr = struct.pack("<8sII32s32s32s32sQ32s", CACHE_MAGIC, CACHE_FORMAT_VERSION,
                      reconstructor_version, title, donor, rom_sha256, rules_digest,
                      len(payload), hashlib.sha256(payload).digest())
    header = hdr + hashlib.sha256(hdr).digest()
    tmp_path = None
    dir_fd = os.open(cache_path.parent, os.O_RDONLY | os.O_DIRECTORY | os.O_CLOEXEC)
    try:
        with tempfile.NamedTemporaryFile(mode="wb", dir=cache_path.parent,
                                         prefix=cache_path.name + ".tmp.", delete=False) as tf:
            tmp_path = Path(tf.name)
            tf.write(header)
            tf.write(payload)
            tf.flush()
            os.fsync(tf.fileno())
        os.replace(tmp_path, cache_path)
        tmp_path = None
        # If this fails, the new complete generation may already be visible.
        os.fsync(dir_fd)
    finally:
        os.close(dir_fd)
        if tmp_path is not None:
            tmp_path.unlink(missing_ok=True)


def load_cache(cache_path, title_id, donor_id, reconstructor_version, rules_digest, expected_rom_sha256=None):
    title, donor = _identity(title_id, donor_id, reconstructor_version, rules_digest, expected_rom_sha256)
    fd = os.open(cache_path, os.O_RDONLY | os.O_CLOEXEC | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as f:
        sb = os.fstat(f.fileno())
        hs = CACHE_HEADER_STRUCT.size
        need(stat.S_ISREG(sb.st_mode) and hs < sb.st_size <= hs + CACHE_MAX_BYTES,
             "invalid cache file type or size")
        header = f.read(hs)
        need(len(header) == hs, "truncated cache header")
        magic, fmt, ver, tid, did, rom, rules, plen, psha, hsha = CACHE_HEADER_STRUCT.unpack(header)
        need(hashlib.sha256(header[:184]).digest() == hsha, "corrupt cache header digest")
        need(magic == CACHE_MAGIC and fmt == CACHE_FORMAT_VERSION, "invalid cache magic/version")
        need(ver == reconstructor_version, "cache invalidated: reconstructor_version mismatch")
        need((tid, did, rules) == (title, donor, rules_digest), "cache invalidated: rules/manifest mismatch")
        need(rom == expected_rom_sha256, "cache invalidated: ROM digest mismatch")
        need(0 < plen <= CACHE_MAX_BYTES and plen == sb.st_size - hs, "invalid cache payload extent")
        payload = f.read(plen)
        need(len(payload) == plen and not f.read(1) and hashlib.sha256(payload).digest() == psha,
             "corrupt cache payload")
        return payload
