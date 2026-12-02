#!/usr/bin/env python3
"""Compare matched captures from the RGDS64 native SDL swap telemetry."""
import argparse
import json
import math
from pathlib import Path
import statistics
import sys

MATCH = ("port", "level", "area", "firmware", "resolution", "present_fps", "sequence", "profile")
TIMES = ("interval_p95_ms", "interval_max_ms", "fast3d_submit_ms", "pace_ms",
         "present_setup_ms", "swap_ms")
GPU = ("gpu_fragment_pct", "gpu_vertex_tiler_pct")
FAST3D = ("draw_batches", "triangles", "vertex_bytes", "texture_hits", "texture_misses",
          "texture_reuses", "texture_evictions")

def load(path):
    m = json.loads(path.read_text())
    if not isinstance(m, dict):
        raise ValueError("manifest must be an object")
    for k in ("port", "firmware", "resolution", "sequence", "profile", "build", "log"):
        if not isinstance(m.get(k), str) or not m[k].strip():
            raise ValueError(f"missing nonempty {k}")
    for k in ("level", "area", "present_fps", "first_line", "last_line"):
        if type(m.get(k)) is not int or m[k] < 1:
            raise ValueError(f"expected positive integer {k}")
    if m["first_line"] >= m["last_line"]:
        raise ValueError("invalid line range")
    rows = []
    number = 0
    with (path.parent / m["log"]).open() as stream:
        for number, line in enumerate(stream, 1):
            if number < m["first_line"]:
                continue
            if number > m["last_line"]:
                break
            if not line.startswith("[rgds-perf] "):
                continue
            tokens = line.split()[1:]
            if not tokens or not tokens[0].startswith("level="):
                raise ValueError(f"session/scene marker inside selected range at line {number}")
            pairs = [p.split("=", 1) for p in tokens]
            if any(len(p) != 2 for p in pairs) or len(dict(pairs)) != len(pairs):
                raise ValueError(f"malformed metrics at line {number}")
            v = dict(pairs)
            try:
                if (int(v["level"]), int(v["area"])) != (m["level"], m["area"]):
                    raise ValueError(f"unexpected scene at line {number}")
                swaps, fps = int(v["swaps"]), float(v["swap_fps"])
                if swaps < 2 or not math.isfinite(fps) or fps <= 0:
                    raise ValueError(f"invalid swap counts at line {number}")
                row = {"swaps": swaps, "swap_fps": fps}
                for k in (*TIMES, "cpu_pct_one_core"):
                    row[k] = float(v[k])
                    if not math.isfinite(row[k]) or (row[k] < 0 and not (k == "cpu_pct_one_core" and row[k] == -1)):
                        raise ValueError(f"invalid {k} at line {number}")
                if not 0 < row["interval_p95_ms"] <= row["interval_max_ms"]:
                    raise ValueError(f"empty or inconsistent interval data at line {number}")
                if v.get("gpu") != "N/D":
                    for k in GPU:
                        row[k] = float(v[k])
                        if not 0 <= row[k] <= 100:
                            raise ValueError(f"invalid {k} at line {number}")
                elif any(k in v for k in GPU):
                    raise ValueError(f"ambiguous GPU data at line {number}")
                if "tick_hz" in v:
                    row["tick_hz"] = float(v["tick_hz"])
                    if not math.isfinite(row["tick_hz"]) or row["tick_hz"] < 0:
                        raise ValueError(f"invalid tick_hz at line {number}")
                if "render_calls" in v:
                    render_calls = int(v["render_calls"])
                    if render_calls < 0:
                        raise ValueError(f"invalid render_calls at line {number}")
                    for k in FAST3D:
                        count = int(v[k])
                        if count < 0:
                            raise ValueError(f"invalid {k} at line {number}")
                        if render_calls:
                            row[k + "_per_render"] = count / render_calls
                rows.append(row)
            except KeyError as e:
                raise ValueError(f"missing {e.args[0]} at line {number}") from e
    if number < m["last_line"]:
        raise ValueError("last_line beyond capture end")
    if len(rows) < 5:
        raise ValueError("need at least five complete measurement windows per run")
    return m, rows

def describe(m, rows):
    # Report median window percentiles, never a percentile across individual frames.
    medians = {k: statistics.median(r[k] for r in rows) for k in ("swap_fps", *TIMES)}
    if all(r["cpu_pct_one_core"] >= 0 for r in rows):
        medians["cpu_pct_one_core"] = statistics.median(r["cpu_pct_one_core"] for r in rows)
    if all(all(k in r for k in GPU) for r in rows):
        for k in GPU:
            medians[k] = statistics.median(r[k] for r in rows)
    for k in ("tick_hz", *(k + "_per_render" for k in FAST3D)):
        if all(k in r for r in rows):
            medians[k] = statistics.median(r[k] for r in rows)
    return {"build": m["build"], "windows": len(rows), "window_medians": medians,
            "worst_completed_swap_interval_ms": max(r["interval_max_ms"] for r in rows)}

def compare(left, right):
    a, ar = load(left)
    b, br = load(right)
    for k in MATCH:
        if a[k] != b[k]:
            raise ValueError(f"mismatched condition: {k}")
    if len(ar) != len(br):
        raise ValueError("use equal numbers of complete windows")
    ad, bd = describe(a, ar), describe(b, br)
    av, bv = ad["window_medians"], bd["window_medians"]
    return {"conditions": {k: a[k] for k in MATCH}, "baseline": ad, "candidate": bd,
            "candidate_minus_baseline": {k: bv[k] - v for k, v in av.items() if k in bv},
            "limits": "Completed SDL swaps, not panel flips or unique frames. Host Fast3D submission "
                      "is not GPU time. GPU client counter medians require valid samples in all windows; "
                      "omitted is unknown, not zero. Matching gameplay is operator verified."}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(compare(args.baseline, args.candidate), indent=2, allow_nan=False))
    except (ValueError, OSError) as exc:
        parser.exit(2, f"port comparison: {exc}\n")

if __name__ == "__main__":
    main()
