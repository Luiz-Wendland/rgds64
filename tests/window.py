"""Native Xvfb window smoke: borrowed EGL, swapped capture frames, clean exit."""
import pathlib
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as tmp:
    capture = pathlib.Path(tmp) / "fixture.cap"
    subprocess.run([sys.argv[1], "--fixture", str(capture)], check=True)
    run = subprocess.run([sys.argv[2], "--frames", "8", "--hz", "0", "--size", "320", "240",
                          "--region", "0", "0", "320", "240", str(capture)],
                         check=True, text=True, capture_output=True)
    assert "Window: SDL=" in run.stdout, run.stdout
    assert "frames=8 " in run.stdout and "readbacks=0 present_blits=8" in run.stdout, run.stdout
    assert "Sequence validation: cases=1 before_after_rgba_match=1 gameplay=0" in run.stdout, run.stdout
