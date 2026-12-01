import os
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as directory:
    cap = Path(directory) / "synthetic.cap"
    ppm = Path(directory) / "synthetic.ppm"
    subprocess.run([sys.argv[1], "--fixture", str(cap)], check=True)
    subprocess.run([sys.argv[1], str(cap), str(ppm)], check=True)
    header = b"P6\n320 240\n255\n"
    data = ppm.read_bytes()
    assert data.startswith(header) and len(data) == len(header) + 320 * 240 * 3
    def pixel(x, y):
        n = len(header) + (y * 320 + x) * 3
        return tuple(data[n:n+3])
    assert pixel(5, 5) == (255, 0, 0), pixel(5, 5)
    assert pixel(160, 120) == (0, 255, 0), pixel(160, 120)
    print("synthetic OOTCAP1 display-list replay passed")
