"""Exercise mixed-scene resident rendering without readbacks in the timed loop."""
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

exe = sys.argv[1]
with tempfile.TemporaryDirectory() as tmp:
    work = pathlib.Path(tmp)
    a, b = work / "a.cap", work / "b.cap"
    subprocess.run([exe, "--fixture", str(a)], check=True)
    data = bytearray(a.read_bytes())
    state_size = struct.unpack_from("<I", data, 16)[0]
    # Change the synthetic DL's fill color and a vertex page's shade.
    dl = 24 + state_size + 4
    struct.pack_into("<I", data, dl + 4, 0x003f003f)
    second = dl + 4096 + 4
    for i in range(3):
        data[second + i * 16 + 12] = 255
        data[second + i * 16 + 13] = 0
    b.write_bytes(data)
    first, second_ppm = work / "a.ppm", work / "b.ppm"
    subprocess.run([exe, str(a), str(first)], check=True)
    subprocess.run([exe, str(b), str(second_ppm)], check=True)
    assert first.read_bytes() != second_ppm.read_bytes()
    p = subprocess.run([exe, "--sequence", "24", str(a), str(b)], check=True,
                       capture_output=True, text=True)
    line = next(line for line in p.stdout.splitlines() if line.startswith("Sequence measured:"))
    report = dict(re.findall(r"(\w+)=([^\s]+)", line))
    assert report["frames"] == "24" and report["cases"] == "2", report
    assert report["readbacks"] == "0" and report["present_blits"] == "24", report
    assert report["shader_misses"] == "0" and report["cpu_texture_decodes"] == "0", report
    assert "Sequence validation: cases=2 before_after_rgba_match=1 gameplay=0" in p.stdout
    assert len([line for line in p.stdout.splitlines() if line.startswith("Sequence host ms:")]) == 5
    bad = work / "bad.cap"
    bad.write_bytes(data[:-1])
    assert subprocess.run([exe, "--sequence", "2", str(a), str(bad)],
                          capture_output=True).returncode != 0
    assert subprocess.run([exe, "--sequence", "0", str(a)],
                          capture_output=True).returncode == 2
