#!/usr/bin/env python3
import json
from pathlib import Path
import subprocess
import sys
import tempfile

tool = Path(__file__).resolve().parents[1] / "tools/compare-port-perf.py"
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    scene = "[rgds-perf] scene level=6 area=1\n"
    metrics = ("[rgds-perf] level=6 area=1 swaps=60 swap_fps=59.95 interval_p95_ms=16.74 "
               "interval_max_ms=21.00 fast3d_submit_ms=1.20 pace_ms=3.00 present_setup_ms=0.60 "
               "swap_ms=2.00 cpu_pct_one_core=40.1 pcm_frames=512 ")
    def write(name, lines, **override):
        (path / f"{name}.log").write_text(lines)
        m = dict(port="sm64", level=6, area=1, firmware="fixture", resolution="320x240",
                 present_fps=60, sequence="fixture", profile="classic", build=name,
                 log=name + ".log", first_line=2, last_line=6)
        m.update(override)
        (path / f"{name}.json").write_text(json.dumps(m))

    def test(expected=None):
        r = subprocess.run([sys.executable, tool, path / "old.json", path / "new.json"],
                           text=True, capture_output=True)
        if expected:
            assert r.returncode == 2 and expected in r.stderr, r
            return
        assert r.returncode == 0, r.stderr
        return json.loads(r.stdout)

    good = scene + (metrics + "gpu_fragment_pct=16.00 gpu_vertex_tiler_pct=2.00\n") * 5
    missing = scene + (metrics.replace("40.1", "30.1") + "gpu=N/D\n") * 5
    write("old", good)
    write("new", missing)
    r = test()
    assert r["baseline"]["window_medians"]["gpu_fragment_pct"] == 16
    assert abs(r["candidate_minus_baseline"]["cpu_pct_one_core"] + 10) < 1e-9
    assert "gpu_fragment_pct" not in r["candidate_minus_baseline"]
    detailed = missing.replace("gpu=N/D", "tick_hz=30.0 render_calls=60 draw_batches=120 triangles=600 vertex_bytes=48000 texture_hits=60 texture_misses=6 texture_reuses=30 texture_evictions=0 gpu=N/D")
    write("new", detailed)
    r = test()
    assert r["candidate"]["window_medians"]["draw_batches_per_render"] == 2
    assert r["candidate"]["window_medians"]["vertex_bytes_per_render"] == 800
    assert "draw_batches_per_render" not in r["candidate_minus_baseline"]
    write("new", missing, resolution="640x480")
    test("mismatched condition")
    write("new", scene + missing)
    test("marker inside selected range")
    write("new", missing.replace("interval_p95_ms=16.74", "interval_p95_ms=22.1"))
    test("inconsistent interval")
    write("new", "")
    test("beyond capture end")
print("RGDS64 matched swap report: metric pairing and invalid capture gates passed.")
