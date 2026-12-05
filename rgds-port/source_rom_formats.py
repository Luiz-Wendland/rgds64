"""Checked N64 ROM container decoding; no title payloads or fake providers.

YAR framing follows MM donor tools/extract_yars.py at f0b6e138
(blob 7f6b3363a5499a51eedc67566c179641031d660f); DMA SYMS semantics
follow tools/buildtools/dmadata.py (06b9ae7557d510430d28a8f0cda5b20398479fe9).
"""
from array import array
import struct

MAX_BYTES = 128 * 1024 * 1024


def need(ok, message):
    if not ok:
        raise ValueError(message)


def detect_rom_format(data):
    need(0x1000 <= len(data) <= MAX_BYTES and len(data) % 4 == 0,
         "invalid ROM size")
    sig = bytes(data[:4])
    formats = {b"\x80\x37\x12\x40": "z64", b"\x40\x12\x37\x80": "n64",
               b"\x37\x80\x40\x12": "v64"}
    need(sig in formats, "unrecognized N64 ROM magic")
    return formats[sig]


def normalize_rom(data):
    fmt = detect_rom_format(data)
    if fmt == "z64":
        return bytes(data), fmt
    # byteswap reverses the groups regardless of host endian. Avoid millions
    # of boxed Python ints when normalizing a 32/64 MiB cartridge.
    words = array("I" if fmt == "n64" else "H")
    need(words.itemsize == (4 if fmt == "n64" else 2), "unsupported host word size")
    words.frombytes(data)
    words.byteswap()
    return words.tobytes(), fmt


def decompress_yaz0(data, *, expected_size=None, max_output=MAX_BYTES):
    need(len(data) >= 16 and data[:4] == b"Yaz0", "invalid Yaz0 header")
    size = struct.unpack_from(">I", data, 4)[0]
    need(0 <= max_output <= MAX_BYTES and size <= max_output, "Yaz0 output limit")
    need(expected_size is None or size == expected_size, "Yaz0 size mismatch")
    out = bytearray()
    src, code, bits = 16, 0, 0
    while len(out) < size:
        if bits == 0:
            need(src < len(data), "truncated Yaz0 stream")
            code, src, bits = data[src], src + 1, 8
        if code & 0x80:
            need(src < len(data), "truncated Yaz0 literal")
            out.append(data[src])
            src += 1
        else:
            need(src + 1 < len(data), "truncated Yaz0 backreference")
            b1, b2 = data[src], data[src + 1]
            src += 2
            dist = (((b1 & 15) << 8) | b2) + 1
            count = b1 >> 4
            if count == 0:
                need(src < len(data), "truncated Yaz0 extended length")
                count = data[src] + 0x12
                src += 1
            else:
                count += 2
            need(dist <= len(out), "Yaz0 backreference before start")
            need(count <= size - len(out), "Yaz0 backreference exceeds declared output")
            for _ in range(count):
                out.append(out[-dist])
        code = (code << 1) & 0xFF
        bits -= 1
    return bytes(out)


def parse_dmadata(rom_bytes, dmadata_start, max_entries=4096):
    need(0 <= dmadata_start <= len(rom_bytes) - 16 and dmadata_start % 4 == 0,
         "dmadata_start out of ROM bounds or unaligned")
    need(0 < max_entries <= 65536, "invalid dmadata entry limit")
    entries = []
    for idx in range(max_entries + 1):
        off = dmadata_start + idx * 16
        need(off + 16 <= len(rom_bytes), "truncated dmadata table")
        v_start, v_end, p_start, p_end = struct.unpack_from(">IIII", rom_bytes, off)
        if (v_start, v_end, p_start, p_end) == (0, 0, 0, 0):
            need(entries, "empty dmadata table")
            return entries
        need(idx < max_entries, "dmadata terminator missing within limit")
        need(v_end >= v_start, f"invalid dmadata entry {idx}: v_end < v_start")
        size = v_end - v_start
        syms = p_start == p_end == 0xFFFFFFFF
        need(syms or (p_start != 0xFFFFFFFF and p_end != 0xFFFFFFFF),
             "invalid partial SYMS sentinel")
        compressed = p_end != 0 and not syms
        if compressed:
            need(p_start < p_end <= len(rom_bytes), "compressed dmadata span out of ROM bounds")
        elif not syms:
            need(p_start + size <= len(rom_bytes), "uncompressed dmadata span out of ROM bounds")
        entries.append({"index": idx, "vrom_start": v_start, "vrom_end": v_end,
                        "prom_start": p_start, "prom_end": p_end, "compressed": compressed,
                        "deleted": syms, "uncompressed_size": size})
    raise ValueError("dmadata terminator missing")


def reconstruct_dmadata_segment(rom_bytes, entry):
    need(not entry["deleted"], "SYMS entry has no directly readable ROM payload")
    size, start = entry["uncompressed_size"], entry["prom_start"]
    need(0 <= size <= MAX_BYTES and 0 <= start <= len(rom_bytes), "invalid dmadata span")
    if entry["compressed"]:
        end = entry["prom_end"]
        need(start < end <= len(rom_bytes), "compressed dmadata span out of ROM bounds")
        return decompress_yaz0(rom_bytes[start:end], expected_size=size)
    need(start + size <= len(rom_bytes), "uncompressed dmadata span out of ROM bounds")
    return rom_bytes[start:start + size]


def unpack_yar(data, *, max_output=MAX_BYTES):
    """MM YAR: header length, then relative END offsets of Yaz0 blocks."""
    need(len(data) >= 4, "truncated .yar archive")
    need(0 <= max_output <= MAX_BYTES, "invalid YAR output limit")
    base = struct.unpack_from(">I", data, 0)[0]
    if base == 0:
        return []  # donor explicitly ignores empty archives
    need(8 <= base <= len(data) and base % 4 == 0, "invalid .yar header")
    blocks, previous, total = [], 0, 0
    for header_off in range(4, base, 4):
        end = struct.unpack_from(">I", data, header_off)[0]
        need(previous < end <= len(data) - base, "invalid .yar relative block span")
        block = decompress_yaz0(memoryview(data)[base + previous:base + end],
                                max_output=max_output - total)
        total += len(block)
        blocks.append(block)
        previous = end
    return blocks
