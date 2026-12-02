import json
from pathlib import Path
import subprocess
import sys
import tempfile
tool=Path(__file__).resolve().parents[1]/"tools/banana-perf-report.py"
with tempfile.TemporaryDirectory() as tmp:
    a,b=Path(tmp)/"a.log",Path(tmp)/"b.log"
    def fixture(digest,cpu):
        return ("[bananapanels] EGL on GBM: 0 (ok)\n[bananapanels] gbm surface 1024x1536 0x123\n"
                "[rgds-perf] session schema=2 firmware=0.5.3.6 board=rgds-plus thermal_zone=soc-thermal "
                f"trace=full gpu_profile=enabled binary_sha256={digest*64} internal=320x240 "
                "vertex_stream=0 keep_depth=0 readback_requested=0 temp_start_mc=48000\n"+
                "".join("[rgds-perf] level=16 area=1 swaps=60 swap_fps=60.00 ticks=30 "
                        "interval_p95_ms=16.7 interval_max_ms=33.4 host_work_ms=2 pace_ms=0 "
                        f"present_setup_ms=0.5 swap_ms=13 between_ms=1 cpu_pct_one_core={cpu} "
                        f"rss_mib=46 gpu=N/D schema=2 epoch=3 window={i} elapsed_s=1.000000 "
                        "swap_target=60 tick_target=30 drawable=1024x1536 flags=33 filter=0 strength=1 "
                        "intervals=60 late_intervals=1 cpu_khz=1992000 cpu_min_khz=408000 "
                        "cpu_max_khz=1992000 cpu_governor=performance gpu_hz=800000000 "
                        "gpu_governor=performance temp_mc=49000 render_calls=60 draw_batches=120 "
                        "triangles=600 vertex_bytes=48000 texture_hits=60 texture_misses=6 "
                        "texture_reuses=20 texture_evictions=0 fast3d_host_ms=1.5\n" for i in range(1,8)))
    a.write_text(fixture("a",30))
    good=fixture("b",24)
    def run(content,error=None,extra=()):
        b.write_text(content)
        p=subprocess.run([sys.executable,str(tool),"--level","16","--area","1","--route","courtyard",
            "--seconds","5","--warmup","1",*extra,str(a),str(b)],capture_output=True,text=True)
        if error:
            assert p.returncode==2 and error in p.stderr,p
            return
        assert p.returncode==0,p.stderr
        return json.loads(p.stdout)
    result=run(good)
    assert result["median_relative_change_pct"]["cpu_pct_one_core"]==-20
    assert result["pairs"][0]["candidate"]["draw_batches_per_render"]==2
    assert "gpu_fragment_pct" not in result["median_relative_change_pct"]
    run(good.replace("window=4 ","window=9 "),"non-contiguous")
    run(good.replace("flags=33","flags=49"),"mismatched effective")
    run(good.replace("flags=33","flags=161"),extra=("--vary","skip_clear"))
    run(good.replace("temp_start_mc=48000","temp_start_mc=51000"),"initial temperature")
    run(good+"[bananapanels] flip 1 failed: busy\n","panel failure")
    run(good.replace("gbm surface","unavailable surface"),"GBM startup")
    run(good.replace("elapsed_s=1.000000","elapsed_s=3.000000"),"abnormal window")
print("BananaOS capture weighted metrics and matching gates passed")
