"""Native Xvfb window smoke and capture swap tests for both GPU paths."""
import pathlib
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as tmp:
    capture = pathlib.Path(tmp) / "fixture.cap"
    subprocess.run([sys.argv[1], "--fixture", str(capture)], check=True)
    for mode in ("blit", "texture"):
        common = [sys.argv[2], "--frames", "8", "--hz", "0", "--size", "320", "240",
                  "--region", "0", "0", "320", "240", "--present", mode]
        smoke = subprocess.run(common + ["--smoke"], check=True, text=True, capture_output=True)
        counts = "present_blits=8 present_draws=0" if mode == "blit" else "present_blits=0 present_draws=8"
        assert "Window smoke passed: frames=8 readbacks=0 " + counts in smoke.stdout, smoke.stdout
        for extra in ([], ["--finish"]):
            moving = subprocess.run(common + ["--motion", "--trace-swaps", "--interval", "0", "--smoke"] + extra,
                                    check=True, text=True, capture_output=True)
            assert "GLES caps: version=" in moving.stdout, moving.stdout
            assert "GLES cap GL_EXT_shader_framebuffer_fetch=" in moving.stdout, moving.stdout
            assert "Window smoke passed: frames=8 readbacks=0 " + counts in moving.stdout, moving.stdout
            assert "Motion pattern completed: frames=8" in moving.stdout, moving.stdout
            assert moving.stdout.count("[pattern-swap] phase=") == 8, moving.stdout
        run = subprocess.run(common + [str(capture)], check=True, text=True, capture_output=True)
        assert "Window: SDL=" in run.stdout, run.stdout
        assert "frames=8 " in run.stdout and "readbacks=0 " + counts in run.stdout, run.stdout
        assert "Sequence validation: cases=1 before_after_rgba_match=1 gameplay=0" in run.stdout, run.stdout
        assert "Window workload result: 0 (before SDL teardown)" in run.stdout, run.stdout
    # The first error is emitted before SDL cleanup; reject invalid regions.
    bad = subprocess.run([sys.argv[2], "--frames", "1", "--hz", "0", "--size", "320", "240",
                          "--region", "320", "0", "1", "1", str(capture)],
                         text=True, capture_output=True)
    assert bad.returncode == 1, bad.stdout + bad.stderr
    assert "Sequence first failure: stage=fit presentation region" in bad.stderr, bad.stderr
