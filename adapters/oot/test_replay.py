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
    repeated = Path(directory) / "repeated.ppm"
    proc = subprocess.run([sys.argv[1], "--repeat", "4", str(cap), str(repeated)],
                          check=True, capture_output=True, text=True)
    assert repeated.read_bytes() == data, "repeated replay changed output"
    samples = [dict(field.split("=") for field in line.split(": ", 1)[1].split())
               for line in proc.stdout.splitlines() if line.startswith("Repeat wall ms:")]
    assert len(samples) == 4, proc.stdout
    assert int(samples[0]["shader_misses"]) > 0, samples
    for i, sample in enumerate(samples):
        assert sample["iteration"] == str(i + 1), sample
        assert sample["phase"] == ("warm" if i else "cold"), sample
        assert sample["rgba_match"] == "1" and sample["readbacks"] == "1", sample
        assert sample["draws"] == samples[0]["draws"], sample
        assert sample["upload_bytes"] == samples[0]["upload_bytes"], sample
        if i:
            assert sample["shader_misses"] == "0" and int(sample["shader_hits"]) > 0, sample
        assert all(float(sample[key]) >= 0 for key in
                   ("reset", "interpret_submit", "flush_target", "gpu_wait", "readback")), sample
    for count in ("0", "1", "101", "2x"):
        assert subprocess.run([sys.argv[1], "--repeat", count, str(cap), str(repeated)],
                              capture_output=True).returncode == 2, count
    print("synthetic OOTCAP1 replay, pixel probe, cold timing and warm shader replay passed")
