#!/usr/bin/env python3
"""Read-only sampler summary; independent of renderer and FPS instrumentation."""
import argparse
import json
import math
import re
import statistics
import runpy
from pathlib import Path
write_report = runpy.run_path(str(Path(__file__).with_name('banana-comparison-output.py')))['write_report']

def read(path):
    session, rows, done = None, [], False
    for line in path.read_text().splitlines():
        if line.startswith("[rgds-external] session "):
            if session is not None:
                raise ValueError("multiple sessions")
            session = dict(item.split("=",1) for item in line.split()[2:])
        elif line.startswith("[rgds-external] sample="):
            rows.append(dict(item.split("=",1) for item in line.split()[1:]))
        elif line == "[rgds-external] complete":
            done = True
        elif line.startswith("[rgds-external] stop"):
            raise ValueError(line)
    if not done or not session or len(rows)<2:
        raise ValueError("incomplete sample")
    if any(int(r["sample"])!=i for i,r in enumerate(rows)):
        raise ValueError("missing sample")
    def n(r,k):
        v=float(r[k])
        if not math.isfinite(v): raise ValueError(k)
        return v
    t=[n(r,"uptime_s") for r in rows]
    c=[n(r,"cpu_ticks") for r in rows]
    if any(b<=a for a,b in zip(t,t[1:])) or any(b<a for a,b in zip(c,c[1:])):
        raise ValueError("nonmonotonic samples")
    hz=int(session["clk_tck"])
    if hz<=0: raise ValueError("invalid CLK_TCK")
    dt=t[-1]-t[0]
    result=dict(session=session,seconds=dt,cpu_pct_one_core=100*(c[-1]-c[0])/hz/dt)
    for key in ("cpu_khz","gpu_hz","rss_kib"):
        if all(n(r,key)>=0 for r in rows):
            # Point samples, not hardware residence/energy counters.
            result[key+"_mean_sample"]=sum(n(r,key) for r in rows)/len(rows)
    if all(n(r,"temp_mc")>=0 for r in rows):
        result.update(start_temp_c=n(rows[0],"temp_mc")/1000,
                      end_temp_c=n(rows[-1],"temp_mc")/1000,
                      peak_temp_c=max(n(r,"temp_mc") for r in rows)/1000)
    result["conditions"]={k:sorted({r[k] for r in rows}) for k in
        ("cpu_governor","gpu_governor","cpu_min_khz","cpu_max_khz")}
    return result

def compare(a,b):
    for key in ("firmware","board","thermal_zone","clk_tck","hz_source"):
        if a["session"].get(key) in (None,"N/D") or a["session"][key]!=b["session"].get(key):
            raise ValueError(f"mismatched/unknown external condition {key}")
    for r in (a,b):
        if not re.fullmatch(r"[0-9a-f]{64}",r["session"].get("binary_sha256","")):
            raise ValueError("missing executable identity")
        if not 60<=r["seconds"]<=65:
            raise ValueError("external sample must span 60-65 seconds")
        if not 0<=r.get("start_temp_c",99)<50:
            raise ValueError("external sample not cool")
        if any(len(v)!=1 or v[0] in ("N/D","-1") for v in r["conditions"].values()):
            raise ValueError("unknown/changed governor or clock bound")
    if a["conditions"]!=b["conditions"] or abs(a["start_temp_c"]-b["start_temp_c"])>3:
        raise ValueError("external clock policy or start temperature mismatch")
    metrics=("cpu_pct_one_core","cpu_khz_mean_sample","gpu_hz_mean_sample","rss_kib_mean_sample")
    delta={k:b[k]-a[k] for k in metrics if k in a and k in b}
    relative={k:100*v/a[k] for k,v in delta.items() if a[k]}
    return dict(baseline=a,candidate=b,delta=delta,relative_change_pct=relative)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("logs",nargs="+",type=Path)
    p.add_argument("--compare",action="store_true",help="logs are A1 B1 A2 B2 pairs")
    p.add_argument("--route",help="same game route and settings, manually verified")
    p.add_argument("--output-dir",type=Path)
    a=p.parse_args()
    try:
        captures=[read(path) for path in a.logs]
        if a.compare:
            if not a.route or len(captures)%2:raise ValueError("route and complete pairs required")
            pairs=[compare(x,y) for x,y in zip(captures[::2],captures[1::2])]
            for pair in pairs[1:]:
                for role in ("baseline","candidate"):
                    if pair[role]["session"]["binary_sha256"]!=pairs[0][role]["session"]["binary_sha256"] or pair[role]["conditions"]!=pairs[0][role]["conditions"]:
                        raise ValueError("repeated pairs differ")
            keys=set.intersection(*(set(p["relative_change_pct"]) for p in pairs))
            write_report(dict(method="external sampler (legacy binaries)",route=a.route,pairs=pairs,
                median_relative_change_pct={k:statistics.median(p["relative_change_pct"][k] for p in pairs) for k in sorted(keys)},
                limits="Process CPU and clock/temperature/RSS only. No FPS or GPU utilization inferred. Same scene, route, power, display and normal speed manually verified."),a.output_dir)
            return
        if a.output_dir:raise ValueError("--output-dir requires --compare")
        print(json.dumps(dict(captures=captures,
            limits="External process CPU and point samples only. No FPS, GPU utilization, "
                   "energy or physical flip measurement. Match build, scene, duration and settings manually."),
            indent=2,allow_nan=False))
    except (OSError,ValueError,KeyError) as e:
        p.exit(2,f"external capture: {e}\n")
if __name__=="__main__":main()
