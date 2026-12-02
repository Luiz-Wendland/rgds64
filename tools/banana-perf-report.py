#!/usr/bin/env python3
"""Matched, contiguous BananaOS native-port schema-2 performance captures."""
import argparse
import json
import math
import re
import statistics
from pathlib import Path
import runpy
write_report = runpy.run_path(str(Path(__file__).with_name('banana-comparison-output.py')))['write_report']

SESSION = ("firmware", "board", "thermal_zone", "trace", "gpu_profile", "internal",
           "vertex_stream", "keep_depth", "readback_requested")
MODE = ("swap_target", "tick_target", "drawable", "flags", "filter", "strength",
        "cpu_governor", "gpu_governor", "cpu_min_khz", "cpu_max_khz")
COUNTS = ("draw_batches", "triangles", "vertex_bytes", "texture_hits", "texture_misses",
          "texture_reuses", "texture_evictions")

def parse(line):
    parts = [p.split("=", 1) for p in line.split()]
    if any(len(p) != 2 for p in parts) or len(dict(parts)) != len(parts):
        raise ValueError("malformed telemetry")
    return dict(parts)

def num(row, k):
    v = float(row[k])
    if not math.isfinite(v):
        raise ValueError(f"nonfinite {k}")
    return v

def read(path, args):
    session, groups, last = None, {}, (-1, 0)
    egl, gbm = False, False
    for line in path.read_text(errors="replace").splitlines():
        if line.startswith("[bananapanels]"):
            egl |= bool(re.search(r"EGL on GBM: 0\b", line))
            gbm |= bool(re.search(r"gbm surface \d+x\d+ 0x[0-9a-fA-F]+\b", line))
            if re.search(r"failed|zero-copy given up", line, re.I):
                raise ValueError(f"{path}: panel failure: {line}")
        if line.startswith("[rgds-perf] session "):
            if session is not None:
                raise ValueError(f"{path}: multiple sessions")
            session = parse(line.split(" session ", 1)[1])
        if not line.startswith("[rgds-perf] level="):
            continue
        row = parse(line[len("[rgds-perf] "):])
        if session is None or row.get("schema") != "2":
            raise ValueError(f"{path}: no schema-2 session")
        ep, win = int(row["epoch"]), int(row["window"])
        if ep < last[0] or win != (last[1]+1 if ep == last[0] else 1):
            raise ValueError(f"{path}: non-contiguous windows")
        last = ep, win
        dt = num(row, "elapsed_s")
        if not 1 <= dt <= 2:
            raise ValueError(f"{path}: abnormal window duration {dt}")
        if int(row["swaps"]) < 2 or abs(int(row["swaps"])/dt-num(row,"swap_fps")) > .02:
            raise ValueError(f"{path}: inconsistent swaps")
        if not 0 < num(row,"interval_p95_ms") <= num(row,"interval_max_ms"):
            raise ValueError(f"{path}: invalid intervals")
        if not 0 <= int(row["late_intervals"]) <= int(row["intervals"]):
            raise ValueError(f"{path}: invalid late intervals")
        groups.setdefault(ep, []).append(row)
    if not session or session.get("schema") != "2":
        raise ValueError(f"{path}: no schema-2 session")
    if not re.fullmatch(r"[0-9a-f]{64}", session.get("binary_sha256","")):
        raise ValueError(f"{path}: missing executable hash")
    if any(session.get(k) in (None,"","N/D") for k in SESSION):
        raise ValueError(f"{path}: unknown session condition")
    if not 0 <= int(session["temp_start_mc"]) < 50000:
        raise ValueError(f"{path}: initial temperature unknown or >=50 C")
    if not (egl and gbm) or session["readback_requested"] != "0":
        raise ValueError(f"{path}: GBM startup not established")
    for ep, rows in groups.items():
        if any((int(r["level"]),int(r["area"])) != (args.level,args.area) for r in rows):
            continue
        mode = {k: rows[0][k] for k in MODE}
        if any(any(r[k]!=v for k,v in mode.items()) for r in rows):
            continue
        if any(mode[k] in ("N/D","-1") for k in MODE):
            continue
        if int(mode["flags"]) & 64 or int(mode["tick_target"]) != 30:
            continue
        skipped, duration, selected = 0., 0., []
        for row in rows:
            dt = num(row,"elapsed_s")
            if skipped < args.warmup:
                skipped += dt
                continue
            selected.append(row)
            duration += dt
            if duration >= args.seconds:
                if any(num(r,"temp_mc") < 0 for r in selected):
                    raise ValueError(f"{path}: unknown temperature samples")
                return session,mode,selected,ep
    raise ValueError(f"{path}: no continuous matching gameplay segment")

def describe(session, rows, ep):
    secs = sum(num(r,"elapsed_s") for r in rows)
    swaps = sum(int(r["swaps"]) for r in rows)
    intervals = sum(int(r["intervals"]) for r in rows)
    late = sum(int(r["late_intervals"]) for r in rows)
    result = dict(binary_sha256=session["binary_sha256"], epoch=ep, seconds=secs,
                  windows=len(rows), swap_fps=swaps/secs,
                  tick_hz=sum(int(r["ticks"]) for r in rows)/secs,
                  late_pct=100*late/intervals if intervals else None,
                  late_intervals=late, intervals=intervals,
                  median_window_p95_ms=statistics.median(num(r,"interval_p95_ms") for r in rows),
                  worst_interval_ms=max(num(r,"interval_max_ms") for r in rows),
                  start_temp_c=int(session["temp_start_mc"])/1000,
                  end_temp_c=num(rows[-1],"temp_mc")/1000,
                  peak_temp_c=max(num(r,"temp_mc") for r in rows)/1000)
    for k in ("cpu_pct_one_core","rss_mib","cpu_khz","gpu_hz","gpu_fragment_pct","gpu_vertex_tiler_pct"):
        if all(k in r and num(r,k)>=0 for r in rows):
            result[k]=sum(num(r,k)*num(r,"elapsed_s") for r in rows)/secs
    for k in ("host_work_ms","pace_ms","present_setup_ms","swap_ms","between_ms"):
        if all(num(r,k)>=0 for r in rows):
            result[k]=sum(num(r,k)*int(r["swaps"]) for r in rows)/swaps
    renders=sum(int(r["render_calls"]) for r in rows)
    if session["trace"]=="full" and renders:
        for k in COUNTS:
            result[k+"_per_render"]=sum(int(r[k]) for r in rows)/renders
        if all(num(r,"fast3d_host_ms")>=0 for r in rows):
            result["fast3d_host_ms"]=sum(num(r,"fast3d_host_ms")*int(r["render_calls"]) for r in rows)/renders
    return result

def compare(a,b,args):
    sa,ma,ra,ea=read(a,args)
    sb,mb,rb,eb=read(b,args)
    for k in SESSION:
        if k!=args.vary and sa[k]!=sb[k]:
            raise ValueError(f"mismatched session: {k}")
    for k in MODE:
        if k=="flags" and args.vary=="skip_clear":
            if (int(ma[k])^int(mb[k])) not in (0,128):
                raise ValueError("only skip-clear flag may differ")
        elif ma[k]!=mb[k]:
            raise ValueError(f"mismatched effective condition: {k}")
    if abs(int(sa["temp_start_mc"])-int(sb["temp_start_mc"]))>3000:
        raise ValueError("initial temperatures differ by more than 3 C")
    ad,bd=describe(sa,ra,ea),describe(sb,rb,eb)
    exclude={"epoch","windows","seconds","late_intervals","intervals","start_temp_c","binary_sha256"}
    delta={k:bd[k]-v for k,v in ad.items() if k not in exclude and v is not None and bd.get(k) is not None}
    relative={k:100*v/ad[k] for k,v in delta.items() if ad[k]!=0 and k not in ("end_temp_c","peak_temp_c","late_pct")}
    return dict(baseline=ad,candidate=bd,baseline_conditions={**{k:sa[k] for k in SESSION},**ma},
                candidate_conditions={**{k:sb[k] for k in SESSION},**mb},delta=delta,relative_change_pct=relative)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--level",type=int,required=True)
    p.add_argument("--area",type=int,required=True)
    p.add_argument("--route",required=True)
    p.add_argument("--seconds",type=int,default=60)
    p.add_argument("--warmup",type=int,default=5)
    p.add_argument("--vary",choices=("vertex_stream","keep_depth","skip_clear"))
    p.add_argument("--output-dir",type=Path,help="new directory for comparison.json and comparison.md")
    p.add_argument("logs",nargs="+",type=Path,help="baseline candidate pairs A1 B1 A2 B2 ...")
    a=p.parse_args()
    if a.level<1 or a.area<1 or a.seconds<5 or a.warmup<0 or len(a.logs)%2:
        p.error("positive scene, >=5 seconds, and complete pairs required")
    try:
        pairs=[compare(x,y,a) for x,y in zip(a.logs[::2],a.logs[1::2])]
        for pair in pairs[1:]:
            for role in ("baseline","candidate"):
                if pair[role]["binary_sha256"]!=pairs[0][role]["binary_sha256"] or pair[role+"_conditions"]!=pairs[0][role+"_conditions"]:
                    raise ValueError("repeated pairs have different executable or conditions")
        common=set.intersection(*(set(pair["relative_change_pct"]) for pair in pairs))
        medians={k:statistics.median(pair["relative_change_pct"][k] for pair in pairs) for k in sorted(common)}
        write_report(dict(route=a.route,scene=[a.level,a.area],pairs=pairs,median_relative_change_pct=medians,
            method="normal-speed efficiency",
            limits="GBM startup only, not physical flips. Window p95 median, not global p95. "
                   "Clocks and temperature are point samples. Same route, power, brightness and panel output "
                   "are operator-verified. Use at least three alternating pairs."),a.output_dir)
    except (ValueError,KeyError,OSError) as exc:
        p.exit(2,f"BananaOS capture: {exc}\n")
if __name__=="__main__":
    main()
