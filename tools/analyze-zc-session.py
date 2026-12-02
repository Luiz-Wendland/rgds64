#!/usr/bin/env python3
"""Local RGDS64 session analysis. No network, no raw guest memory output."""
import argparse
import csv
import json
import re
import statistics
from pathlib import Path

TAG = re.compile(r"\[(zc(?:-[a-z]+)*)\]\s*(.*)")
RESOURCE_TAG = re.compile(r"\[(rg64-(?:renderer-metrics|resource-metrics|memory-blend|rdp-raster|gpu-timer)|oot-(?:memory-blend|depth-queries|texture-storage|texture-mask|blend-selectors|color-quantize|tmem-feedback|depth-tmem|rdp-raster|color-export|fog-summary|fog-mode))\]\s*(.*)")
KV = re.compile(r"([a-zA-Z_][a-zA-Z_0-9]*)=([^\s]+)")
COUNTERS = ("tasks", "presents", "depth_queries", "readbacks", "static_copied",
            "static_copied_kib", "static_scanned_kib", "depth_batches", "diagnostic_reads")


def val(x):
    try:
        return int(x, 10)
    except ValueError:
        try:
            return float(x)
        except ValueError:
            return x


def integer(d, key):
    v = d.get(key)
    return v if isinstance(v, int) else None


def parse(path):
    events, seen, samples, scenes, timings, captures, summary = [], set(), [], [], [], [], {}
    resource_records = {}
    with path.open(errors="replace") as f:
        for line in f:
            resource = RESOURCE_TAG.search(line)
            if resource:
                tag, body = resource.groups()
                resource_records.setdefault(tag, []).append({k: val(v) for k, v in KV.findall(body)})
                continue
            m = TAG.search(line)
            if not m:
                if "zero-copy summary:" in line:
                    summary.update({k: val(v) for k, v in KV.findall(line)})
                continue
            tag, rest = m.groups()
            d = {k: val(v) for k, v in KV.findall(rest)}
            ns = integer(d, "ns")
            if tag in ("zc-vi", "zc-history") and ns is not None and "event" in d:
                # History tail duplicates live events. Exact record identity.
                key = (ns, d.get("event"), d.get("vi_seq"), d.get("tasks"),
                       d.get("addr"), d.get("gen"), d.get("presents"))
                if key not in seen:
                    seen.add(key)
                    events.append(d)
            elif tag == "zc-scene" and ns is not None:
                scenes.append(d)
            elif tag == "zc-hud" and ns is not None:
                samples.append(d)
            elif tag == "zc" and integer(d, "tasks") is not None and "presents" in d:
                samples.append(d)
            elif tag == "zc-timing":
                timings.append(d)
            elif tag == "zc-capture" and "ok" in d:
                captures.append(d)
            elif tag in ("zc-resident", "zc-preview", "zc-depth", "zc-static", "zc-capture-summary"):
                summary.update(d)
    events.sort(key=lambda d: d["ns"])
    scenes.sort(key=lambda d: d["ns"])
    return events, samples, scenes, timings, captures, summary, resource_records


def correlate(events, scenes):
    requests, findings, swaps = {}, [], []
    last_gen = {}
    last_swap = None
    scene_i = 0
    scene = {}
    for event in events:
        ns, kind = event["ns"], event["event"]
        while scene_i < len(scenes) and scenes[scene_i]["ns"] <= ns:
            scene = scenes[scene_i]
            scene_i += 1
        seq = event.get("vi_seq")
        if kind == "request":
            requests[seq] = event
        if kind == "defer":
            findings.append({"ns": ns, "tasks": event.get("tasks"), "kind": "deferred",
                             "detail": "target not ready", "scene": scene.get("scene")})
        if kind != "swap":
            continue
        row = {k: event.get(k) for k in ("ns", "tasks", "presents", "vi_seq", "requested_task",
                                         "ready_task", "gen")}
        row.update(scene=scene.get("scene"), room=scene.get("room"), pause=scene.get("pause"))
        request = requests.get(seq)
        row["request_to_swap_ms"] = (ns - request["ns"]) / 1e6 if request and ns >= request["ns"] else None
        # Trace is bounded. Never bridge an unobserved gap to estimate pace.
        contiguous = last_swap and event.get("presents") == last_swap.get("presents", -2) + 1
        row["swap_interval_ms"] = (ns - last_swap["ns"]) / 1e6 if contiguous else None
        last_swap = event
        wanted, ready = integer(event, "requested_task"), integer(event, "ready_task")
        addr, gen = event.get("addr"), integer(event, "gen")
        suspects = []
        if ready is not None and wanted is not None and ready > wanted:
            suspects.append("newer generation than requested (latest-value policy)")
        if gen and addr in last_gen and gen < last_gen[addr]:
            suspects.append("generation regression on same address")
        if gen:
            last_gen[addr] = gen
        if row["swap_interval_ms"] is not None and row["swap_interval_ms"] > 100:
            suspects.append("host swap gap >100 ms")
        for reason in suspects:
            findings.append({"ns": ns, "tasks": row["tasks"], "kind": "ordering_or_pacing",
                             "detail": reason, "scene": row["scene"]})
        swaps.append(row)
    return swaps, findings


def deltas(samples):
    rows = []
    # Separate timed HUD records and old periodic client counters; mixing
    # their cadences creates spurious counter regressions.
    for source, group in (("hud", [d for d in samples if "ns" in d]),
                          ("client", [d for d in samples if "ns" not in d])):
        for a, b in zip(group, group[1:]):
            if not isinstance(a.get("tasks"), int) or not isinstance(b.get("tasks"), int):
                continue
            row = {"source": source, "from_task": a["tasks"], "to_task": b["tasks"],
                   "ns": b.get("ns")}
            elapsed = (b["ns"] - a["ns"]) / 1e9 if source == "hud" else None
            row["seconds"] = elapsed if elapsed and elapsed > 0 else None
            for k in COUNTERS:
                x, y = a.get(k), b.get(k)
                row["delta_" + k] = y - x if isinstance(x, int) and isinstance(y, int) and y >= x else None
            if row["seconds"]:
                for k in ("presents", "readbacks", "depth_queries"):
                    n = row["delta_" + k]
                    row[k + "_per_s"] = n / row["seconds"] if n is not None else None
            rows.append(row)
    return rows


def percentile(xs, p):
    xs = sorted(x for x in xs if x is not None)
    return xs[max(0, (len(xs) * p + 99) // 100 - 1)] if xs else None


def analyze(path):
    events, samples, scenes, timings, captures, summary, resource_records = parse(path)
    swaps, findings = correlate(events, scenes)
    intervals = [s["swap_interval_ms"] for s in swaps if s["swap_interval_ms"] is not None]
    counts = {k: summary.get(k) for k in ("tasks", "presents", "readbacks", "depth_queries",
              "depth_cache_hits", "depth_known_far_hits", "batch_requests", "vi_coalesced",
              "vi_unchanged", "vi_deferred_attempts", "vi_newer_than_request",
              "copied_bytes", "scanned_bytes", "shared_static_bytes", "diagnostic_reads")}
    for key in ("tasks", "presents", "readbacks", "depth_queries"):
        if counts[key] is None:
            counts[key] = next((s[key] for s in reversed(samples) if key in s), None)
    if counts["copied_bytes"] is None:
        counts["copied_bytes"] = next((s["static_copied"] for s in reversed(samples) if "static_copied" in s), None)
    return {"file": path.name, "trace_events": len(events), "observed_swaps": len(swaps),
            "contiguous_swap_intervals": len(intervals), "host_swap_interval_p50_ms": percentile(intervals, 50),
            "host_swap_interval_p95_ms": percentile(intervals, 95),
            "host_swap_interval_p99_ms": percentile(intervals, 99),
            "host_swap_interval_max_ms": max(intervals) if intervals else None,
            "host_swap_intervals_over_50ms": sum(x > 50 for x in intervals),
            "resource_records": resource_records,
            "counts": counts, "timings": timings, "scenes": scenes,
            "captures": [{k: v for k, v in c.items() if k not in ("source", "top")} for c in captures],
            "findings": findings, "swaps": swaps, "intervals": deltas(samples)}


def show(x):
    return "N/A" if x is None else f"{x:.3f}" if isinstance(x, float) else str(x)


def report(a, baseline=None):
    out = ["# RGDS64 session analysis", "",
           "Host swaps are not physical panel flips or simulation FPS. Bounded trace gaps are unknown.",
           "Capture artifacts may race scanout; ordering findings are candidates, not a visual diagnosis.",
           "", f"Trace events: {a['trace_events']}; observed swaps: {a['observed_swaps']}; "
           f"contiguous intervals: {a['contiguous_swap_intervals']}.",
           f"Host swap interval p50/p95/p99/max: {show(a['host_swap_interval_p50_ms'])} / "
           f"{show(a['host_swap_interval_p95_ms'])} / {show(a['host_swap_interval_p99_ms'])} / "
           f"{show(a['host_swap_interval_max_ms'])} ms; observed intervals >50 ms: "
           f"{a['host_swap_intervals_over_50ms']}.", "", "## Counters", "",
           "| Metric | Current |" + (" Baseline | Delta |" if baseline else ""),
           "|---|---:|" + ("---:|---:|" if baseline else "")]
    for k, v in a["counts"].items():
        line = f"| {k} | {show(v)} |"
        if baseline:
            prev = baseline["counts"].get(k)
            diff = v - prev if isinstance(v, int) and isinstance(prev, int) else None
            line += f" {show(prev)} | {show(diff)} |"
        out.append(line)
    out.extend(["", "Raw cumulative counters must be normalized to equal-length, scene-matched sessions.",
                "", "## Foundation resource metrics", "",
                "One row per emitted record. Separate contexts are not summed. Depth blits are not CPU readbacks; *_ns is CPU/driver wall time, not GPU time.", "",
                "| Tag | Record | Metric | Value |", "|---|---:|---|---:|"])
    for tag, records in a["resource_records"].items():
        for i, record in enumerate(records):
            for k, v in record.items():
                out.append(f"| {tag} | {i+1} | {k} | {show(v)} |")
    out.extend(["", "## Stage timings (host wall time)", "",
                "| Side/stage | Samples | Mean ms | p95 bucket upper ms |", "|---|---:|---:|---:|"])
    # Client stats print cumulative histograms repeatedly. Keep the last
    # sample for each side/stage, not the sum of cumulative snapshots.
    for t in {(d.get("side"), d.get("stage")): d for d in a["timings"]}.values():
        out.append(f"| {t.get('side')}/{t.get('stage')} | {show(t.get('n'))} | "
                   f"{show(t.get('mean_ms'))} | {show(t.get('p95_upper_ms'))} |")
    out.extend(["", "## Ordering and pacing candidates", "",
                f"Total: {len(a['findings'])}. Full event list is in JSON; first 30 below.", ""])
    for d in a["findings"][:30]:
        out.append(f"- task {show(d['tasks'])}, scene {show(d['scene'])}: {d['detail']}")
    out.extend(["", "## Capture/scene evidence", "",
                f"Capture markers: {len(a['captures'])}; scene markers: {len(a['scenes'])}.",
                "Compare matching GPU and pre-swap images, then a physical panel recording. "
                "Do not infer tearing from asynchronous DRM buffer reads alone.", ""])
    return "\n".join(out)


def write_csv(path, rows):
    keys = list(dict.fromkeys(k for row in rows for k in row))
    with path.open("x", newline="") as f:
        if keys:
            w = csv.DictWriter(f, fieldnames=keys)
            w.writeheader()
            w.writerows(rows)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("--baseline", type=Path)
    p.add_argument("--out", type=Path, required=True, help="new private output directory")
    args = p.parse_args()
    a = analyze(args.log)
    b = analyze(args.baseline) if args.baseline else None
    args.out.mkdir(mode=0o700, parents=True, exist_ok=False)
    (args.out / "report.md").write_text(report(a, b))
    (args.out / "report.json").write_text(json.dumps(a, indent=2) + "\n")
    write_csv(args.out / "swaps.csv", a["swaps"])
    write_csv(args.out / "intervals.csv", a["intervals"])
    if b:
        (args.out / "baseline.json").write_text(json.dumps(b, indent=2) + "\n")
    print(args.out / "report.md")


if __name__ == "__main__":
    main()
