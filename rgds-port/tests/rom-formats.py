#!/usr/bin/env python3
"""Public synthetic fixtures, including the pinned donor's YAR framing."""
from pathlib import Path
import struct
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_rom_formats as f


def reject(fn, *args, **kwargs):
    try:
        fn(*args, **kwargs)
    except ValueError:
        return
    raise AssertionError("malformed input accepted: " + fn.__name__)


def literal(data):
    return b"Yaz0" + struct.pack(">I", len(data)) + bytes(8) + b"".join(
        b"\xff" + data[i:i + 8] for i in range(0, len(data), 8))


# The original MM extractor computes firstEntryOffset + firstEntrySize,
# then base + each consecutive pair of relative offsets. The final offset
# ends the last block; trailing archive padding is not a block.
parts = [b"first", bytes(range(20)), b"third"]
packed = [literal(x) for x in parts]
ends = [sum(map(len, packed[:i + 1])) for i in range(len(parts))]
base = 4 * (len(parts) + 1)
yar = struct.pack(">IIII", base, *ends) + b"".join(packed) + bytes(16)
assert f.unpack_yar(yar) == parts
assert f.unpack_yar(bytes(4)) == []
assert f.unpack_yar(struct.pack(">II", 8, len(packed[0])) + packed[0]) == parts[:1]
reject(f.unpack_yar, struct.pack(">II", 8, 8 + len(packed[0])) + packed[0])
reject(f.unpack_yar, struct.pack(">III", 12, ends[0], ends[0]) + b"".join(packed))
reject(f.unpack_yar, struct.pack(">II", 8, 3) + b"abc")
reject(f.unpack_yar, yar, max_output=sum(map(len, parts)) - 1)

# Literal A followed by a distance-one run of four A's. Reject the same
# command if it would exceed the declared output instead of truncating it.
backref = b"Yaz0" + struct.pack(">I", 5) + bytes(8) + b"\x80A\x20\x00"
assert f.decompress_yaz0(backref) == b"AAAAA"
reject(f.decompress_yaz0, backref[:4] + struct.pack(">I", 4) + backref[8:])
reject(f.decompress_yaz0, backref, expected_size=6)
reject(f.decompress_yaz0, backref, max_output=4)
reject(f.decompress_yaz0, backref[:-1])

rom = bytearray(4096)
rom[:4] = b"\x80\x37\x12\x40"
rom[512:512 + len(packed[0])] = packed[0]
struct.pack_into(">IIII", rom, 64, 0, len(parts[0]), 512, 512 + len(packed[0]))
struct.pack_into(">IIII", rom, 80, 0x100, 0x104, 0xFFFFFFFF, 0xFFFFFFFF)
entries = f.parse_dmadata(rom, 64, max_entries=2)
assert len(entries) == 2 and entries[1]["deleted"]
assert f.reconstruct_dmadata_segment(rom, entries[0]) == parts[0]
reject(f.reconstruct_dmadata_segment, rom, entries[1])
reject(f.parse_dmadata, rom[:96], 64)
reject(f.parse_dmadata, rom, 64, max_entries=1)
invalid = bytearray(rom)
struct.pack_into(">I", invalid, 92, 0)
reject(f.parse_dmadata, invalid, 64)
invalid = bytearray(rom)
struct.pack_into(">I", invalid, 76, len(rom) + 1)
reject(f.parse_dmadata, invalid, 64)
for width, fmt in [(2, "v64"), (4, "n64")]:
    swapped = b"".join(rom[i:i + width][::-1] for i in range(0, len(rom), width))
    assert f.normalize_rom(swapped) == (bytes(rom), fmt)
assert f.normalize_rom(rom) == (bytes(rom), "z64")
print("PASS: donor-relative YAR, bounded Yaz0, DMA terminator/SYMS, ROM byte order")
