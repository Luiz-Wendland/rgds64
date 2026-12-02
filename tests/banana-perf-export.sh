#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/run.log" <<'LOG'
[bananapanels] EGL on GBM: 0 (ok)
[bananapanels] gbm surface 1024x1536 0x123
[rgds-perf] session schema=2 firmware=0.5.3.6 board=rgds-plus trace=full gpu_profile=enabled binary_sha256=abc temp_start_mc=47000
[rgds-perf] level=16 area=1 schema=2 epoch=4 window=1 elapsed_s=1.000000 swaps=60 ticks=30 swap_target=60 tick_target=30 flags=33 interval_p95_ms=16.71 interval_max_ms=17 intervals=60 late_intervals=0 cpu_pct_one_core=24 rss_mib=46 temp_mc=48000 gpu_fragment_pct=20 gpu_vertex_tiler_pct=2 gpu_sample_s=1 host_work_ms=3 fast3d_host_ms=1 render_calls=60 draw_batches=120 triangles=600 vertex_bytes=48000 texture_hits=50 texture_misses=2 texture_evictions=0 pace_ms=0 present_setup_ms=1 swap_ms=12 trace=full cpu_governor=performance gpu_governor=performance
[rgds-perf] level=16 area=1 schema=2 epoch=4 window=2 elapsed_s=1.000000 swaps=60 ticks=30 swap_target=60 tick_target=30 flags=33 interval_p95_ms=16.71 interval_max_ms=33 intervals=60 late_intervals=1 cpu_pct_one_core=26 rss_mib=46 temp_mc=49000 gpu=N/D gpu_status=missing_engine_fields host_work_ms=3 fast3d_host_ms=1 render_calls=60 draw_batches=120 triangles=600 vertex_bytes=48000 texture_hits=50 texture_misses=2 texture_evictions=0 pace_ms=0 present_setup_ms=1 swap_ms=12 trace=full cpu_governor=performance gpu_governor=performance
[rgds-audio] close failures=0 stalls=0 dropped=0
[rgds-throughput] result status=complete seconds=30.01 poses=3000 poses_per_second=99.966 level=16 area=1
LOG
sh "$repo/ports/common/rgds-perf-export.sh" "$tmp/run.log" "$tmp"
out="$tmp/$(cat "$tmp/performance.latest")"
python3 - "$out" <<'PY'
import csv,json,sys
from pathlib import Path
d=Path(sys.argv[1]);r=json.loads((d/"performance.json").read_text())
assert r["swap_fps"]==60 and r["cpu_pct_one_core"]==25 and r["gpu_valid_windows"]==1
assert r["gpu_fragment_pct_valid_windows"]==20 and r["status"]=="diagnostic_only"
assert r["throughput_poses"]==3000 and r["audio_failures"]==0 and r["batches_per_render"]==2
assert len(list(csv.DictReader((d/"performance.csv").open())))==2
assert "missing_engine_fields: 1" in (d/"performance.md").read_text()
PY
