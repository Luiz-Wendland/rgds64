"""Exercise the whole collection and reporting path with ROM-free data."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
gpu = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    cap = work / "fixture.cap"
    subprocess.run([str(gpu), "--fixture", str(cap)], check=True)
    probes = work / "points.txt"
    probes.write_text("case-0001 160,120\ncase-0001 5,5\n")
    out = work / "corpus"
    env = dict(os.environ, RGDS64_ALLOW_SOFTWARE="1", RGDS64_REPEAT="2",
               RGDS64_PROFILE_REPEAT="2", RGDS64_PROBE_FILE=str(probes))
    cmd = ["sh", str(root / "tools/diagnose-corpus.sh"), str(out), str(gpu), str(cap)]
    subprocess.run(cmd, env=env, check=True)
    case = out / "case-0001"
    assert (case / "capture.sha256").read_text().split()[0] == hashlib.sha256(cap.read_bytes()).hexdigest()
    report = out / "diagnostics-summary.json"
    previous = work / "previous" / "case-0001"
    previous.mkdir(parents=True)
    (previous / "capture.sha256").write_bytes((case / "capture.sha256").read_bytes())
    (previous / "gpu.ppm").write_bytes((case / "normal.ppm").read_bytes())
    summarize = [sys.executable, str(root / "tools/summarize-diagnostics.py"),
                 str(out), "--previous", str(previous.parent)]
    subprocess.run(summarize, check=True)
    summary = json.loads(report.read_text())
    data = summary["cases"][0]
    assert data["errors"] == [], data
    assert data["previous_byte_identical"]
    assert len(data["modes"]) == 12, data["modes"].keys()
    assert data["probes"]["probe-160,120"]["normal_rgb"] == [0,255,0]
    assert data["probes"]["probe-5,5"]["normal_rgb"] == [255,0,0]
    assert data["modes"]["repeat"]["repeat_wall"]["warm_count"] == 1
    assert data["modes"]["profile"]["host_profile"]["warm_median"]["shader_builds"] == 0
    resident = data["modes"]["resident-profile"]["host_profile"]["warm_median"]
    assert resident["texture_creates"] == 0 and resident["target_allocs"] == 0, resident
    assert data["modes"]["resident"]["repeat_wall"]["warm_median"]["cpu_texture_decodes"] == 0
    assert all(v["exit"] == 0 for v in data["modes"].values())
    assert all(v["byte_identical_rgb"] for v in data["modes"].values())
    # Refuse a stale output directory or out-of-bounds probe manifest.
    assert subprocess.run(cmd, env=env, capture_output=True).returncode != 0
    probes.write_text("case-0001 320,0\n")
    bad_out = work / "bad-corpus"
    assert subprocess.run([cmd[0], cmd[1], str(bad_out), *cmd[3:]],
                          env=env, capture_output=True).returncode == 2
    assert not bad_out.exists()
    # Failure/changed diagnostic images must not be silently accepted.
    (case / "timing.ppm").write_bytes(b"bad")
    assert subprocess.run(summarize, capture_output=True).returncode == 1
    data = json.loads(report.read_text())["cases"][0]
    assert "error" in data["modes"]["timing"], data
    print("full diagnostic suite and private report passed")
