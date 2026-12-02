#!/usr/bin/env python3
"""ROM-free regression: multiple contexts, bounded gaps, independent metrics."""
import importlib.util
from pathlib import Path
import tempfile
p = Path(__file__).resolve().parents[1] / "tools/analyze-zc-session.py"
spec = importlib.util.spec_from_file_location("session_metrics", p)
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
with tempfile.TemporaryDirectory() as tmp:
    log = Path(tmp) / "session.log"
    log.write_text(
        "[zc-vi] ns=1000000 event=swap presents=1 vi_seq=1 tasks=1\n"
        "[zc-vi] ns=21000000 event=swap presents=2 vi_seq=2 tasks=2\n"
        "[zc-vi] ns=1000000000 event=swap presents=4 vi_seq=4 tasks=4\n"
        "[zc-vi] ns=1060000000 event=swap presents=5 vi_seq=5 tasks=5\n"
        "[rg64-renderer-metrics] depth_blits=8 depth_readbacks=3 vertex_compiles=1\n"
        "[rg64-renderer-metrics] depth_blits=2 depth_readbacks=1 vertex_compiles=1\n"
        "[rg64-resource-metrics] texture_flush_avoided=9\n"
        "[oot-depth-queries] duplicates=5 probe_calls=3\n"
        "[oot-color-export] count=3 direct=0 bytes=460800 timed=3 wall_ns=1500000\n"
        "[oot-color-export] count=3 direct=3 bytes=460800 timed=3 wall_ns=1200000\n"
        "[oot-tmem-feedback] color_exports=3 generation_hits=8 depth_rejects=0\n"
        "[rg64-memory-blend] copies=4 logical_rgba_bytes=1228800 copy_wall_ns=90000\n")
    a = mod.analyze(log)
    assert a["contiguous_swap_intervals"] == 2
    assert a["host_swap_interval_p99_ms"] == 60
    assert a["host_swap_interval_max_ms"] == 60
    assert a["host_swap_intervals_over_50ms"] == 1
    assert [x["depth_blits"] for x in a["resource_records"]["rg64-renderer-metrics"]] == [8, 2]
    assert [x["depth_readbacks"] for x in a["resource_records"]["rg64-renderer-metrics"]] == [3, 1]
    assert a["resource_records"]["oot-depth-queries"][0]["duplicates"] == 5
    exports = a["resource_records"]["oot-color-export"]
    assert [x["timed"] for x in exports] == [3, 3]
    assert [x["direct"] for x in exports] == [0, 3]
    assert [x["wall_ns"] for x in exports] == [1500000, 1200000]
    assert a["resource_records"]["oot-tmem-feedback"][0]["generation_hits"] == 8
    assert a["resource_records"]["rg64-memory-blend"][0]["copies"] == 4
    assert "not CPU readbacks" in mod.report(a)
print("Foundation session counters and bounded host swap intervals passed")
