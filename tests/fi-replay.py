#!/usr/bin/env python3
"""Synthetic true intermediate vertex override; no game assets."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
exe = sys.argv[1]
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    cap, base, fi, alt = (d / n for n in ("base.cap", "base.ppm", "step.fi", "step.ppm"))
    subprocess.run([exe, "--fixture", str(cap)], check=True)
    subprocess.run([exe, str(cap), str(base)], check=True)
    blob = cap.read_bytes()
    dl, end = struct.unpack_from("<II", blob, 8)
    packet = bytearray(1135656)
    struct.pack_into("<10I", packet, 0, 0x31494652, 1, dl, end, 1, 0, 1, 0, 0, 48)
    skin_off = 40 + 12288 * 68
    vertices_off = skin_off + 256 * 12 + 2048 * 12 + 512 * 20
    struct.pack_into("<III", packet, skin_off, dl + 0x1000, 48, 0)
    for i, pos in enumerate(((-1, -1, 0), (1, -1, 0), (0, 1, 0))):
        off = vertices_off + i * 16
        struct.pack_into("<hhh", packet, off, *pos)
        packet[off + 14] = packet[off + 15] = 255
    fi.write_bytes(packet)
    subprocess.run([exe, "--interpolation", str(fi), str(cap), str(alt)], check=True)
    assert base.read_bytes() != alt.read_bytes(), "intermediate must change the rendered image"
    # PPM has a 3-line header; count a genuine blue primitive in the result.
    pixels = alt.read_bytes().split(b"\n", 3)[3]
    assert any(pixels[i:i+3] == bytes((0, 0, 255)) for i in range(0, len(pixels), 3))
    packet[4:8] = struct.pack("<I", 99)
    fi.write_bytes(packet)
    assert subprocess.run([exe, "--interpolation", str(fi), str(cap), str(alt)]).returncode != 0
