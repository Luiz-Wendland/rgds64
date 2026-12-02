#!/usr/bin/env python3
"""Read-only sampler summary; independent of renderer and FPS instrumentation."""
import argparse
import json
import math
from pathlib import Path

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

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("logs",nargs="+",type=Path)
    a=p.parse_args()
    try:
        print(json.dumps(dict(captures=[read(path) for path in a.logs],
            limits="External process CPU and point samples only. No FPS, GPU utilization, "
                   "energy or physical flip measurement. Match build, scene, duration and settings manually."),
            indent=2,allow_nan=False))
    except (OSError,ValueError,KeyError) as e:
        p.exit(2,f"external capture: {e}\n")
if __name__=="__main__":main()
