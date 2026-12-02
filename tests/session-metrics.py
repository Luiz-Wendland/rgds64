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
        "[oot-depth-queries] duplicates=5 probe_calls=3\n")
    a = mod.analyze(log)
    assert a["contiguous_swap_intervals"] == 2
    assert a["host_swap_interval_p99_ms"] == 60
    assert a["host_swap_interval_max_ms"] == 60
    assert a["host_swap_intervals_over_50ms"] == 1
    assert [x["depth_blits"] for x in a["resource_records"]["rg64-renderer-metrics"]] == [8, 2]
    assert [x["depth_readbacks"] for x in a["resource_records"]["rg64-renderer-metrics"]] == [3, 1]
    assert a["resource_records"]["oot-depth-queries"][0]["duplicates"] == 5
    assert "not CPU readbacks" in mod.report(a)
print("Foundation session counters and bounded host swap intervals passed")
