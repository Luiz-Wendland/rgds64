#!/usr/bin/env python3
import runpy
import tempfile
from pathlib import Path
tool = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/analyze-zc-session.py"))
with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp) / "test.log"
    p.write_text("""
[zc-scene] ns=1 scene=7 room=0 pause=0 game_frame=10 tasks=4
[zc-vi] ns=10 event=request vi_seq=2 requested_task=4 tasks=4 addr=80001000 gen=0 ready_task=0 presents=1
[zc-vi] ns=20 event=swap vi_seq=2 requested_task=4 tasks=5 addr=80001000 gen=12 ready_task=5 presents=2
[zc-history] ns=20 event=swap vi_seq=2 requested_task=4 tasks=5 addr=80001000 gen=12 ready_task=5 presents=2
[zc-history] ns=100000020 event=swap vi_seq=20 requested_task=20 tasks=20 addr=80001000 gen=50 ready_task=20 presents=20
[zc] tasks=5 presents=2 readbacks=4 depth_queries=10 static_copied=100
[zc] tasks=20 presents=20 readbacks=10 depth_queries=21 static_copied=150
[zc-hud] ns=1000000000 tasks=20 presents=20 readbacks=10 depth_queries=21 static_copied_kib=1
[zc-hud] ns=2000000000 tasks=40 presents=39 readbacks=15 depth_queries=40 static_copied_kib=3
[zc-static] copied_bytes=3072 scanned_bytes=10000 shared_static_bytes=4096
zero-copy summary: tasks=40 presents=39 readbacks=15 depth_queries=40
""")
    a = tool["analyze"](p)
    assert a["trace_events"] == 3 and a["observed_swaps"] == 2
    assert a["contiguous_swap_intervals"] == 0
    assert len(a["findings"]) == 1 and a["findings"][0]["scene"] == 7
    assert a["counts"]["copied_bytes"] == 3072
    assert a["intervals"][0]["presents_per_s"] == 19
    assert a["intervals"][1]["delta_static_copied"] == 50
    assert "physical panel flips" in tool["report"](a, a)
print("bounded trace, duplicate tail, scene correlation and cumulative counters passed")
