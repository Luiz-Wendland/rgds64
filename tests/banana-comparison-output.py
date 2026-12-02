import json
from pathlib import Path
import subprocess
import sys
import tempfile
tools=Path(__file__).resolve().parents[1]/"tools"
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp);a=d/"a";b=d/"b"
    def run(tool,extras,error=None):
        p=subprocess.run([sys.executable,str(tools/tool),*extras,str(a),str(b)],capture_output=True,text=True)
        if error:assert p.returncode==2 and error in p.stderr,p.stderr
        else:assert p.returncode==0,p.stderr
        return p
    def tp(h,poses,ref="0123456789abcdef"):
        return f"[rgds-perf] session schema=2 firmware=0.5.3.6 board=rgds-plus thermal_zone=soc trace=summary gpu_profile=unchanged binary_sha256={h*64} internal=320x240 vertex_stream=0 keep_depth=0 readback_requested=0\n[rgds-throughput] result status=complete level=16 area=1 seconds=30.000000 poses={poses} poses_per_second={poses/30:.3f} batch=8 warmup_poses=32 reference_batches=100 reference_triangles=500 reference_vertex_bytes=10000 reference_hash={ref} final_hash={ref} start_temp_mc=47000 peak_temp_mc=55000 cpu_governor=performance gpu_governor=performance cpu_min_khz=408000 cpu_max_khz=1992000\n"
    a.write_text(tp("a",2400));b.write_text(tp("b",4800))
    out=d/"out"
    run("banana-throughput-report.py",["--output-dir",str(out)])
    assert json.loads((out/"comparison.json").read_text())["median_relative_change_pct"]["poses_per_second"]==100
    assert "poses_per_second" in (out/"comparison.md").read_text()
    b.write_text(tp("b",4800,"1111111111111111"))
    run("banana-throughput-report.py",[],"reference_hash")
    def ex(h,cpu):
        return f"[rgds-external] session schema=1 pid=1 start_ticks=2 clk_tck=100 hz_source=getconf firmware=0.5.3.6 board=rgds-plus thermal_zone=soc binary_sha256={h*64}\n"+ "".join(f"[rgds-external] sample={i} uptime_s={i}.00 cpu_ticks={i*cpu} cpu_khz=1992000 cpu_min_khz=408000 cpu_max_khz=1992000 cpu_governor=performance gpu_hz=800000000 gpu_governor=performance temp_mc=47000 rss_kib=48000\n" for i in range(61))+"[rgds-external] complete\n"
    a.write_text(ex("a",30));b.write_text(ex("b",24))
    out=d/"external"
    run("banana-external-report.py",["--compare","--route","courtyard","--output-dir",str(out)])
    assert abs(json.loads((out/"comparison.json").read_text())["median_relative_change_pct"]["cpu_pct_one_core"]+20)<.001
    b.write_text(ex("b",24).replace("gpu_governor=performance","gpu_governor=ondemand"))
    run("banana-external-report.py",["--compare","--route","courtyard"],"policy")
print("Paired external and frozen-renderer comparison, Markdown output and mismatch gates passed")
