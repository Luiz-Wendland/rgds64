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
    traced = Path(directory) / "traced.ppm"
    proc = subprocess.run([sys.argv[1], "--probe", "160,120", str(cap), str(traced)],
                          check=True, capture_output=True, text=True)
    assert traced.read_bytes() == data, "probe changed output"
    assert "Output color target: 80010000" in proc.stdout, proc.stdout
    lines = proc.stderr.splitlines()
    assert any("kind=color-clear" in line and "after=255,0,0," in line for line in lines), lines
    assert any("kind=triangle" in line and "before=255,0,0," in line
               and "after=0,255,0," in line and "changed=1" in line for line in lines), lines
    assert "truncated=0" in proc.stderr
    for coord in ("-1,0", "320,0", "0,240", "1,2,3", "x,y"):
        assert subprocess.run([sys.argv[1], "--probe", coord, str(cap), str(traced)],
                              capture_output=True).returncode == 2, coord
    timed = Path(directory) / "timed.ppm"
    proc = subprocess.run([sys.argv[1], "--timing", str(cap), str(timed)],
                          check=True, capture_output=True, text=True)
    assert timed.read_bytes() == data, "timing changed output"
    assert "Probe:" not in proc.stderr
    line = next(line for line in proc.stdout.splitlines() if line.startswith("Cold replay wall ms:"))
    fields = dict(field.split("=") for field in line.split(": ", 1)[1].split())
    assert set(fields) == {"capture_load", "egl_create", "setup", "interpret_submit",
                           "flush_target", "gpu_wait", "readback", "ppm_write"}, fields
    assert all(float(value) >= 0 for value in fields.values()), fields
    print("synthetic OOTCAP1 display-list replay, pixel probe and cold timing passed")
