#!/usr/bin/env python3
"""Compare frozen Fast3D replay, not gameplay FPS."""
import argparse
import math
import re
import runpy
import statistics
from pathlib import Path
write_report=runpy.run_path(str(Path(__file__).with_name("banana-comparison-output.py")))["write_report"]
SESSION=("firmware","board","internal","trace","gpu_profile","vertex_stream","keep_depth","readback_requested","thermal_zone")
MATCH=("level","area","batch","warmup_poses","reference_triangles","reference_hash",
       "cpu_governor","gpu_governor","cpu_min_khz","cpu_max_khz")

def read(path):
    session=result=None
    for line in path.read_text().splitlines():
        if line.startswith("[rgds-perf] session "):
            if session is not None:raise ValueError("multiple sessions")
            session=dict(x.split("=",1) for x in line.split()[2:])
        elif line.startswith("[rgds-throughput] result "):
            if result is not None:raise ValueError("multiple throughput results")
            result=dict(x.split("=",1) for x in line.split()[2:])
    if not session or not result or result.get("status")!="complete":raise ValueError("no complete throughput result")
    if not re.fullmatch(r"[0-9a-f]{64}",session.get("binary_sha256","")):raise ValueError("missing executable identity")
    if any(session.get(k) in (None,"","N/D") for k in SESSION):raise ValueError("unknown session condition")
    if any(result.get(k) in (None,"","N/D","-1") for k in MATCH):raise ValueError("unknown throughput condition")
    if not re.fullmatch(r"[0-9a-f]{16}",result["reference_hash"]) or int(result["reference_hash"],16)==0:
        raise ValueError("missing reference pixels")
    seconds=float(result["seconds"]);poses=int(result["poses"]);rate=float(result["poses_per_second"])
    if not math.isfinite(seconds) or not math.isfinite(rate) or not 30<=seconds<=32 or poses<=0 or poses%8 or abs(poses/seconds-rate)>.002:
        raise ValueError("invalid elapsed/pose count")
    if not 0<=int(result["start_temp_mc"])<50000 or not int(result["start_temp_mc"])<=int(result["peak_temp_mc"])<75000:
        raise ValueError("thermal gate failed")
    return session,result,dict(binary_sha256=session["binary_sha256"],poses_per_second=poses/seconds,
        mean_pose_ms=1000*seconds/poses,reference_batches=int(result["reference_batches"]),
        reference_vertex_bytes=int(result["reference_vertex_bytes"]),reference_triangles=int(result["reference_triangles"]),
        start_temp_c=int(result["start_temp_mc"])/1000,peak_temp_c=int(result["peak_temp_mc"])/1000)

def compare(a,b,args):
    sa,ra,ad=read(a);sb,rb,bd=read(b)
    for k in SESSION:
        if k!=args.vary and sa[k]!=sb[k]:raise ValueError(f"mismatched {k}")
    for k in MATCH:
        if ra[k]!=rb[k]:raise ValueError(f"mismatched reference/condition {k}")
    if abs(ad["start_temp_c"]-bd["start_temp_c"])>3:raise ValueError("start temperatures differ")
    metrics=("poses_per_second","mean_pose_ms","reference_batches","reference_vertex_bytes")
    return dict(baseline=ad,candidate=bd,reference={k:ra[k] for k in MATCH},
        relative_change_pct={k:100*(bd[k]-ad[k])/ad[k] for k in metrics if ad[k]},
        baseline_conditions={k:sa[k] for k in SESSION},candidate_conditions={k:sb[k] for k in SESSION})

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--vary",choices=("vertex_stream","keep_depth"))
    p.add_argument("--output-dir",type=Path)
    p.add_argument("logs",nargs="+",type=Path,help="A1 B1 A2 B2 pairs")
    a=p.parse_args()
    if len(a.logs)%2:p.error("complete pairs required")
    try:
        pairs=[compare(x,y,a) for x,y in zip(a.logs[::2],a.logs[1::2])]
        for pair in pairs[1:]:
            for role in ("baseline","candidate"):
                if pair[role]["binary_sha256"]!=pairs[0][role]["binary_sha256"] or pair[role+"_conditions"]!=pairs[0][role+"_conditions"] or pair["reference"]!=pairs[0]["reference"]:
                    raise ValueError("repetitions differ")
        keys=set.intersection(*(set(pair["relative_change_pct"]) for pair in pairs))
        write_report(dict(method="frozen-scene renderer throughput",pairs=pairs,
            median_relative_change_pct={k:statistics.median(p["relative_change_pct"][k] for p in pairs) for k in sorted(keys)},
            limits="Completed offscreen poses, no panel swaps or gameplay simulation. Same reference pixels/triangle count required; matching power state and scene operator verified. No physical FPS or energy claims."),a.output_dir)
    except (OSError,ValueError,KeyError) as e:p.exit(2,f"throughput capture: {e}\n")
if __name__=="__main__":main()
